/* Live PDM -> Opus 1.6.1 fixed-point encode diagnostic for our owned app.
 *
 * Opus uses substantial variable-length stack scratch, so encoding runs on a
 * dedicated 64 KiB worker thread, never the 2 KiB shell/main stack. State comes
 * from opus_encoder_get_size() in a static buffer; no heap allocation is used
 * by the codec path. Packets are validated with Opus framing APIs and can be
 * dumped after capture/cleanup (never while the PDM clock is running).
 */
#include <errno.h>
#include <limits.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/sys/time_units.h>
#include <zephyr/sys/util.h>

#include "micaudio.h"
#include "micaudio_opus.h"
#include "opus.h"

#define OPUS_STATE_CAPACITY 32768U
#define OPUS_PACKET_BYTES   60U
#define OPUS_PACKET_MAX     1275U
#define OPUS_MAX_FRAMES     100U
#define OPUS_WORKER_STACK   65536U
#define OPUS_WORKER_PRIO    14
#define OPUS_BITRATE        24000
#define OPUS_COMPLEXITY     3

#define OPUS_PROFILE_VOIP   1U
#define OPUS_PROFILE_CELT   2U

struct opus_request {
	uint32_t duration_ms;
	uint32_t profile;
	bool dump;
	bool segment;
	uint8_t *segment_payload;
	size_t segment_capacity;
	struct micaudio_opus_segment_info *segment_info;
	bool stream;
	struct k_msgq *stream_queue;
};

struct opus_result {
	uint32_t duration_ms;
	uint32_t profile;
	uint32_t lookahead;
	uint32_t frames;
	uint32_t samples;
	uint32_t nonzero;
	uint32_t saturated;
	int16_t vmin;
	int16_t vmax;
	uint32_t packet_min;
	uint32_t packet_max;
	uint32_t packet_total;
	uint32_t hash;
	uint64_t enc_cycles_total;
	uint64_t enc_cycles_min;
	uint64_t enc_cycles_max;
	int err;
	int cleanup_err;
	int codec_rc;
	bool power_off;
	bool faulted;
	bool dump;
	bool flush_valid;
	uint8_t flush_packet[OPUS_PACKET_BYTES];
	uint8_t packets[OPUS_MAX_FRAMES][OPUS_PACKET_BYTES];
};

struct opus_encode_ctx {
	OpusEncoder *encoder;
	uint32_t profile;
	struct opus_result *out;
	struct k_msgq *stream_queue;
};

static union {
	uint64_t align;
	uint8_t bytes[OPUS_STATE_CAPACITY];
} encoder_state;
static uint8_t packet_scratch[OPUS_PACKET_MAX];

static K_THREAD_STACK_DEFINE(opus_worker_stack, OPUS_WORKER_STACK);
static struct k_thread opus_worker_thread;
static K_SEM_DEFINE(opus_req_sem, 0, 1);
static K_SEM_DEFINE(opus_done_sem, 0, 1);
static struct opus_request opus_req;
static struct opus_result opus_res;
static bool opus_worker_ready;
static atomic_t opus_done_flag;

static void wipe_volatile(void *ptr, size_t len)
{
	volatile uint8_t *p = (volatile uint8_t *)ptr;

	while (len-- != 0U) {
		*p++ = 0;
	}
}

static int encode_frame_cb(const int16_t *pcm, uint32_t samples, void *user)
{
	struct opus_encode_ctx *ctx = (struct opus_encode_ctx *)user;
	struct opus_result *out = ctx->out;
	opus_int16 sizes[48];
	uint32_t c0, c1, cycles;
	int len;

	if (samples != MICAUDIO_FRAME_SAMPLES ||
	    out->frames >= OPUS_MAX_FRAMES) {
		out->codec_rc = -EIO;
		return -EIO;
	}
	c0 = k_cycle_get_32();
	len = opus_encode(ctx->encoder, pcm, (int)samples,
			  packet_scratch, (opus_int32)sizeof(packet_scratch));
	c1 = k_cycle_get_32();
	cycles = c1 - c0;
	out->codec_rc = len < 0 ? len : 0;
	if (len != (int)OPUS_PACKET_BYTES) {
		out->codec_rc = len < 0 ? len : -EIO;
		return -EIO;
	}
	if (opus_packet_get_nb_samples(packet_scratch, len, MICAUDIO_RATE_HZ) !=
		    (int)MICAUDIO_FRAME_SAMPLES ||
	    opus_packet_get_nb_channels(packet_scratch) != 1 ||
	    opus_packet_parse(packet_scratch, len, NULL, NULL, sizes, NULL) <= 0 ||
	    (ctx->profile == OPUS_PROFILE_CELT &&
	     (packet_scratch[0] & 0x80U) == 0U)) {
		out->codec_rc = -EBADMSG;
		return -EBADMSG;
	}

	uint32_t h = out->hash;

	for (uint32_t i = 0; i < (uint32_t)len; ++i) {
		h ^= packet_scratch[i];
		h *= 16777619U;
	}
	out->hash = h;
	memcpy(out->packets[out->frames], packet_scratch, OPUS_PACKET_BYTES);
	if (out->frames == 0U || (uint32_t)len < out->packet_min) {
		out->packet_min = (uint32_t)len;
	}
	if ((uint32_t)len > out->packet_max) {
		out->packet_max = (uint32_t)len;
	}
	out->packet_total += (uint32_t)len;
	if (out->frames == 0U || (uint64_t)cycles < out->enc_cycles_min) {
		out->enc_cycles_min = cycles;
	}
	if ((uint64_t)cycles > out->enc_cycles_max) {
		out->enc_cycles_max = cycles;
	}
	out->enc_cycles_total += cycles;
	++out->frames;
	return 0;
}

static int encode_stream_cb(const int16_t *pcm, uint32_t samples, void *user)
{
	struct opus_encode_ctx *ctx = (struct opus_encode_ctx *)user;
	struct opus_result *out = ctx->out;
	opus_int16 sizes[48];
	uint32_t c0, c1;
	int len;

	if (samples != MICAUDIO_FRAME_SAMPLES ||
	    out->frames >= OPUS_MAX_FRAMES) {
		out->codec_rc = -EIO;
		return -EIO;
	}
	c0 = k_cycle_get_32();
	len = opus_encode(ctx->encoder, pcm, (int)samples,
			  packet_scratch, (opus_int32)sizeof(packet_scratch));
	c1 = k_cycle_get_32();
	uint32_t cycles = c1 - c0;

	out->codec_rc = len < 0 ? len : 0;
	if (len != (int)OPUS_PACKET_BYTES) {
		out->codec_rc = len < 0 ? len : -EIO;
		return -EIO;
	}
	if (opus_packet_get_nb_samples(packet_scratch, len, MICAUDIO_RATE_HZ) !=
		    (int)MICAUDIO_FRAME_SAMPLES ||
	    opus_packet_get_nb_channels(packet_scratch) != 1 ||
	    opus_packet_parse(packet_scratch, len, NULL, NULL, sizes, NULL) <= 0 ||
	    (ctx->profile == OPUS_PROFILE_CELT &&
	     (packet_scratch[0] & 0x80U) == 0U)) {
		out->codec_rc = -EBADMSG;
		return -EBADMSG;
	}
	if (ctx->stream_queue == NULL) {
		out->codec_rc = -EINVAL;
		return -EINVAL;
	}
	struct micaudio_opus_stream_packet pkt = {
		.index = out->frames,
		.ts_ms = (uint64_t)k_uptime_get(),
	};

	memcpy(pkt.packet, packet_scratch, OPUS_PACKET_BYTES);
	if (k_msgq_put(ctx->stream_queue, &pkt, K_NO_WAIT) != 0) {
		out->codec_rc = -ENOMEM;
		return -ENOMEM;
	}
	if (out->frames == 0U || (uint64_t)cycles < out->enc_cycles_min) {
		out->enc_cycles_min = cycles;
	}
	if ((uint64_t)cycles > out->enc_cycles_max) {
		out->enc_cycles_max = cycles;
	}
	out->enc_cycles_total += cycles;
	++out->frames;
	return 0;
}

#define OPUS_CTL(expr)                                                         \
	do {                                                                   \
		int rc_ = (expr);                                              \
		if (rc_ != OPUS_OK) {                                          \
			out->codec_rc = rc_;                                   \
			return rc_;                                            \
		}                                                              \
	} while (0)

static int opus_open_encoder(struct opus_result *out, uint32_t profile)
{
	const char *version = opus_get_version_string();
	int bytes;
	OpusEncoder *enc;
	int application;

	if (version == NULL || strcmp(version, "libopus 1.6.1-fixed") != 0) {
		out->codec_rc = -ENOENT;
		return -ENOENT;
	}
	bytes = opus_encoder_get_size(1);
	if (bytes <= 0 || (uint32_t)bytes > sizeof(encoder_state.bytes)) {
		out->codec_rc = -ENOMEM;
		return -ENOMEM;
	}
	enc = (OpusEncoder *)(void *)encoder_state.bytes;
	application = profile == OPUS_PROFILE_CELT ?
			      OPUS_APPLICATION_RESTRICTED_LOWDELAY :
			      OPUS_APPLICATION_VOIP;
	OPUS_CTL(opus_encoder_init(enc, (opus_int32)MICAUDIO_RATE_HZ, 1,
				   application));
	OPUS_CTL(opus_encoder_ctl(enc, OPUS_SET_BITRATE(OPUS_BITRATE)));
	OPUS_CTL(opus_encoder_ctl(enc, OPUS_SET_COMPLEXITY(OPUS_COMPLEXITY)));
	OPUS_CTL(opus_encoder_ctl(enc, OPUS_SET_VBR(0)));
	OPUS_CTL(opus_encoder_ctl(enc, OPUS_SET_DTX(0)));
	OPUS_CTL(opus_encoder_ctl(enc, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE)));
	OPUS_CTL(opus_encoder_ctl(enc, OPUS_SET_INBAND_FEC(0)));
	OPUS_CTL(opus_encoder_ctl(enc, OPUS_SET_PACKET_LOSS_PERC(0)));
	opus_int32 lookahead = -1;

	OPUS_CTL(opus_encoder_ctl(enc, OPUS_GET_LOOKAHEAD(&lookahead)));
	uint32_t expected = profile == OPUS_PROFILE_CELT ? 40U : 104U;

	if (lookahead < 0 || (uint32_t)lookahead != expected) {
		out->codec_rc = -EPROTO;
		return -EPROTO;
	}
	out->lookahead = (uint32_t)lookahead;
	/* Return the encoder through the caller-provided out->codec_rc only. */
	return 0;
#undef OPUS_CTL
}

static int encode_flush_packet(OpusEncoder *enc, uint32_t profile,
			       struct opus_result *out)
{
	static const int16_t silence[MICAUDIO_FRAME_SAMPLES];
	opus_int16 sizes[48];
	int len = opus_encode(enc, silence, (int)MICAUDIO_FRAME_SAMPLES,
			      packet_scratch, (opus_int32)sizeof(packet_scratch));

	out->codec_rc = len < 0 ? len : 0;
	if (len != (int)OPUS_PACKET_BYTES) {
		out->codec_rc = len < 0 ? len : -EIO;
		return -EIO;
	}
	if (opus_packet_get_nb_samples(packet_scratch, len, MICAUDIO_RATE_HZ) !=
		    (int)MICAUDIO_FRAME_SAMPLES ||
	    opus_packet_get_nb_channels(packet_scratch) != 1 ||
	    opus_packet_parse(packet_scratch, len, NULL, NULL, sizes, NULL) <= 0 ||
	    (profile == OPUS_PROFILE_CELT &&
	     (packet_scratch[0] & 0x80U) == 0U)) {
		out->codec_rc = -EBADMSG;
		return -EBADMSG;
	}
	memcpy(out->flush_packet, packet_scratch, OPUS_PACKET_BYTES);
	out->flush_valid = true;
	return 0;
}

static void put16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static void put64(uint8_t *p, uint64_t v)
{
	put32(p, (uint32_t)v);
	put32(p + 4, (uint32_t)(v >> 32));
}

/* Serialize the RePendant-compatible OPNDOP1 plaintext segment format v1:
 * 80-byte little-endian header + (captured_frames + 1) x 68-byte records
 * (u16 packet_bytes=60, u16 flush_flag, u32 packet_index, 60-byte packet).
 * CELT low-delay has lookahead=40, so one zero-PCM flush packet is appended,
 * preskip=40, end_trim=280, valid_samples=captured_frames*320. */
static int build_segment_payload(uint8_t *dst, size_t cap,
				 const struct opus_result *out,
				 uint32_t *len_out, uint32_t *crc_out)
{
	uint32_t frames = out->frames;
	uint32_t packets = frames + 1U;
	uint32_t payload_bytes = packets * 68U;
	size_t total = 80U + payload_bytes;

	if (!out->flush_valid || frames == 0U || total > cap ||
	    total > 0xFFFFU) {
		return -EINVAL;
	}
	memset(dst, 0, total);
	memcpy(dst, "OPNDOP1\0", 8);
	put16(dst + 8, 1U);
	put16(dst + 10, 80U);
	put32(dst + 12, MICAUDIO_RATE_HZ);
	put16(dst + 16, 1U);
	put16(dst + 18, MICAUDIO_FRAME_SAMPLES);
	put32(dst + 20, (uint32_t)OPUS_BITRATE);
	put32(dst + 24, (uint32_t)OPUS_COMPLEXITY);
	put32(dst + 28, 1U); /* RESET */
	put64(dst + 32, 0U);
	put64(dst + 40, (uint64_t)frames * MICAUDIO_FRAME_SAMPLES);
	put32(dst + 48, frames);
	put32(dst + 52, packets);
	put32(dst + 56, out->lookahead);
	put32(dst + 60, MICAUDIO_FRAME_SAMPLES - out->lookahead);
	put32(dst + 64, payload_bytes);
	put32(dst + 68, frames * MICAUDIO_FRAME_SAMPLES);
	put32(dst + 72, out->profile);
	put32(dst + 76, 0U);
	for (uint32_t i = 0; i < frames; ++i) {
		uint8_t *rec = dst + 80U + i * 68U;

		put16(rec, OPUS_PACKET_BYTES);
		put16(rec + 2, 0U);
		put32(rec + 4, i);
		memcpy(rec + 8, out->packets[i], OPUS_PACKET_BYTES);
	}
	uint8_t *flush = dst + 80U + frames * 68U;

	put16(flush, OPUS_PACKET_BYTES);
	put16(flush + 2, 1U);
	put32(flush + 4, frames);
	memcpy(flush + 8, out->flush_packet, OPUS_PACKET_BYTES);
	*len_out = (uint32_t)total;
	*crc_out = crc32_ieee(dst, total);
	return 0;
}

static void fill_segment_info(struct micaudio_opus_segment_info *si,
			      const struct opus_result *out,
			      uint32_t payload_len, uint32_t payload_crc)
{
	if (si == NULL) {
		return;
	}
	memset(si, 0, sizeof(*si));
	si->frames = out->frames;
	si->packets = out->frames + (out->flush_valid ? 1U : 0U);
	si->samples = out->samples;
	si->payload_len = payload_len;
	si->payload_crc32 = payload_crc;
	si->lookahead = out->lookahead;
	si->codec_profile = out->profile;
	si->nonzero = out->nonzero;
	si->saturated = out->saturated;
	si->vmin = out->vmin;
	si->vmax = out->vmax;
	si->hash = out->hash;
	si->enc_cycles_total = out->enc_cycles_total;
	si->enc_cycles_max = out->enc_cycles_max;
	si->created_uptime_ms = (uint64_t)k_uptime_get();
	si->err = out->err;
	si->cleanup_err = out->cleanup_err;
	si->codec_rc = out->codec_rc;
	si->power_off = out->power_off;
	si->faulted = out->faulted;
}

static void opus_run_job(const struct opus_request *req,
			 struct opus_result *out)
{
	struct micaudio_stats st;
	struct opus_encode_ctx ctx;
	OpusEncoder *enc = (OpusEncoder *)(void *)encoder_state.bytes;
	uint32_t seg_len = 0U;
	uint32_t seg_crc = 0U;
	int rc;

	memset(out, 0, offsetof(struct opus_result, packets));
	wipe_volatile(out->packets, sizeof(out->packets));
	wipe_volatile(encoder_state.bytes, sizeof(encoder_state.bytes));
	wipe_volatile(packet_scratch, sizeof(packet_scratch));

	out->duration_ms = req->duration_ms;
	out->profile = req->profile;
	out->dump = req->dump;
	out->hash = 2166136261U;
	out->packet_min = UINT32_MAX;
	out->enc_cycles_min = UINT64_MAX;

	rc = opus_open_encoder(out, req->profile);
	if (rc != 0) {
		out->err = rc;
		goto done;
	}
	ctx.encoder = enc;
	ctx.profile = req->profile;
	ctx.out = out;
	ctx.stream_queue = req->stream_queue;
	rc = micaudio_capture(req->duration_ms,
			      req->stream ? encode_stream_cb : encode_frame_cb,
			      &ctx, &st);
	out->err = rc;
	out->samples = st.samples;
	out->nonzero = st.nonzero;
	out->saturated = st.saturated;
	out->vmin = st.vmin;
	out->vmax = st.vmax;
	out->cleanup_err = st.cleanup_err;
	out->power_off = st.power_off;
	out->faulted = st.faulted;
	if (out->frames == 0U) {
		out->packet_min = 0U;
		out->enc_cycles_min = 0U;
	}

	if (req->stream) {
		wipe_volatile(out->packets, sizeof(out->packets));
		wipe_volatile(out->flush_packet, sizeof(out->flush_packet));
	}
	if (req->segment) {
		if (out->err == 0 && !out->faulted && out->cleanup_err == 0 &&
		    out->frames == req->duration_ms / 20U) {
			rc = encode_flush_packet(enc, req->profile, out);
			if (rc == 0) {
				rc = build_segment_payload(req->segment_payload,
							   req->segment_capacity,
							   out, &seg_len, &seg_crc);
			}
			if (rc != 0) {
				out->err = rc;
				seg_len = 0U;
				seg_crc = 0U;
			}
		} else if (out->err == 0) {
			out->err = -EIO;
		}
		fill_segment_info(req->segment_info, out, seg_len, seg_crc);
		wipe_volatile(out->packets, sizeof(out->packets));
		wipe_volatile(out->flush_packet, sizeof(out->flush_packet));
	}

done:
	wipe_volatile(encoder_state.bytes, sizeof(encoder_state.bytes));
	wipe_volatile(packet_scratch, sizeof(packet_scratch));
}

static void opus_worker_entry(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	for (;;) {
		k_sem_take(&opus_req_sem, K_FOREVER);
		opus_run_job(&opus_req, &opus_res);
		atomic_set(&opus_done_flag, 1);
		k_sem_give(&opus_done_sem);
	}
}

static void opus_worker_start(void)
{
	if (opus_worker_ready) {
		return;
	}
	k_thread_create(&opus_worker_thread, opus_worker_stack,
			K_THREAD_STACK_SIZEOF(opus_worker_stack),
			opus_worker_entry, NULL, NULL, NULL,
			OPUS_WORKER_PRIO, 0, K_NO_WAIT);
	k_thread_name_set(&opus_worker_thread, "opus_worker");
	opus_worker_ready = true;
}

int micaudio_opus_capture_segment(
	uint32_t duration_ms, uint8_t *payload, size_t capacity,
	struct micaudio_opus_segment_info *info)
{
	if (payload == NULL || info == NULL || capacity == 0U ||
	    duration_ms < 20U || duration_ms > 2000U ||
	    (duration_ms % 20U) != 0U) {
		return -EINVAL;
	}
	if (micaudio_is_faulted()) {
		return -EIO;
	}
	opus_worker_start();
	opus_req = (struct opus_request) {
		.duration_ms = duration_ms,
		.profile = OPUS_PROFILE_CELT,
		.dump = false,
		.segment = true,
		.segment_payload = payload,
		.segment_capacity = capacity,
		.segment_info = info,
	};
	k_sem_give(&opus_req_sem);
	if (k_sem_take(&opus_done_sem, K_SECONDS(10)) != 0) {
		return -ETIMEDOUT;
	}
	return info->err;
}

int micaudio_opus_stream_start(uint32_t duration_ms, struct k_msgq *queue)
{
	if (queue == NULL || duration_ms < 20U || duration_ms > 2000U ||
	    (duration_ms % 20U) != 0U) {
		return -EINVAL;
	}
	if (micaudio_is_faulted()) {
		return -EIO;
	}
	opus_worker_start();
	atomic_set(&opus_done_flag, 0);
	opus_req = (struct opus_request) {
		.duration_ms = duration_ms,
		.profile = OPUS_PROFILE_CELT,
		.dump = false,
		.segment = false,
		.stream = true,
		.stream_queue = queue,
	};
	k_sem_give(&opus_req_sem);
	return 0;
}

bool micaudio_opus_stream_done(void)
{
	return atomic_get(&opus_done_flag) != 0;
}

int micaudio_opus_stream_finish(struct micaudio_opus_stream_info *info)
{
	if (info == NULL) {
		return -EINVAL;
	}
	if (k_sem_take(&opus_done_sem, K_SECONDS(10)) != 0) {
		return -ETIMEDOUT;
	}
	struct opus_result *r = &opus_res;

	memset(info, 0, sizeof(*info));
	info->frames = r->frames;
	info->samples = r->samples;
	info->lookahead = r->lookahead;
	info->codec_profile = r->profile;
	info->enc_cycles_total = r->enc_cycles_total;
	info->enc_cycles_max = r->enc_cycles_max;
	info->err = r->err;
	info->cleanup_err = r->cleanup_err;
	info->codec_rc = r->codec_rc;
	info->power_off = r->power_off;
	info->faulted = r->faulted;
	wipe_volatile(r->packets, sizeof(r->packets));
	return info->err;
}

static int cmd_micaudio_opus(const struct shell *sh, size_t argc, char **argv)
{
	struct opus_request req = {
		.duration_ms = 200U,
		.profile = OPUS_PROFILE_CELT,
		.dump = false,
	};
	uint32_t hz = sys_clock_hw_cycles_per_sec();
	bool have_duration = false;

	for (size_t i = 1; i < argc; ++i) {
		if (strcmp(argv[i], "dump") == 0) {
			req.dump = true;
		} else if (strcmp(argv[i], "voip") == 0) {
			req.profile = OPUS_PROFILE_VOIP;
		} else if (strcmp(argv[i], "celt") == 0) {
			req.profile = OPUS_PROFILE_CELT;
		} else if (!have_duration) {
			char *end = NULL;
			unsigned long v = strtoul(argv[i], &end, 10);

			if (end == argv[i] || *end != '\0' || v < 20 ||
			    v > 2000 || (v % 20) != 0U) {
				shell_error(sh,
					    "usage: micaudio_opus [ms 20..2000 step 20] [voip|celt] [dump]");
				return -EINVAL;
			}
			req.duration_ms = (uint32_t)v;
			have_duration = true;
		} else {
			shell_error(sh,
				    "usage: micaudio_opus [ms 20..2000 step 20] [voip|celt] [dump]");
			return -EINVAL;
		}
	}
	if (micaudio_is_faulted()) {
		shell_error(sh, "mic not initialized or fault latched");
		return -EIO;
	}
	opus_worker_start();
	opus_req = req;
	k_sem_give(&opus_req_sem);
	if (k_sem_take(&opus_done_sem, K_SECONDS(10)) != 0) {
		shell_error(sh, "opus worker timeout");
		return -ETIMEDOUT;
	}

	struct opus_result *r = &opus_res;
	uint64_t avg_cyc = r->frames ? (r->enc_cycles_total / r->frames) : 0U;
	uint64_t avg_us = hz ? (avg_cyc * 1000000ULL) / hz : 0U;
	uint64_t max_us = (hz && r->enc_cycles_max) ?
				  (r->enc_cycles_max * 1000000ULL) / hz : 0U;

	shell_print(sh,
		    "MICAUDIO_OPUS profile=%u lookahead=%u frames=%u samples=%u nonzero=%u sat=%u min=%d max=%d pkt_min=%u pkt_max=%u pkt_total=%u hash=0x%08x cleanup=%d power_off=%d enc_avg_us=%llu enc_max_us=%llu rc=%d codec_rc=%d",
		    r->profile, r->lookahead, r->frames, r->samples,
		    r->nonzero, r->saturated, r->vmin, r->vmax,
		    r->packet_min, r->packet_max, r->packet_total,
		    r->hash, r->cleanup_err, r->power_off,
		    (unsigned long long)avg_us, (unsigned long long)max_us,
		    r->err, r->codec_rc);
	if (r->dump && r->frames > 0U) {
		char hex[OPUS_PACKET_BYTES * 2 + 1];

		for (uint32_t p = 0; p < r->frames; ++p) {
			char *dst = hex;

			for (uint32_t b = 0; b < OPUS_PACKET_BYTES; ++b) {
				static const char digits[] = "0123456789abcdef";
				uint8_t v = r->packets[p][b];

				*dst++ = digits[v >> 4];
				*dst++ = digits[v & 0x0FU];
			}
			*dst = '\0';
			shell_print(sh, "MICAUDIO_OPUS_PKT %u %s", p, hex);
		}
	}
	wipe_volatile(r->packets, sizeof(r->packets));

	if (micaudio_is_faulted()) {
		shell_error(sh, "mic cleanup fault; rebooting normally");
		k_sleep(K_MSEC(50));
		sys_reboot(SYS_REBOOT_COLD);
	}
	return r->err;
}

SHELL_CMD_REGISTER(micaudio_opus, NULL,
		   "Capture local PDM audio and encode Opus 1.6.1 fixed-point packets (default: CELT low-delay)",
		   cmd_micaudio_opus);
