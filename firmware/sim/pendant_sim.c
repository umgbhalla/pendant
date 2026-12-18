/* SPDX-License-Identifier: Apache-2.0
 * Host behavioral digital-twin simulator for the clean moment profile.
 *
 * Links the real tracked C modules:
 *   firmware/common/state/{capture,storage,power,ux}_fsm.c
 *   firmware/common/storage/nand_ring.c
 * and models hardware/time around them: button gestures, 2 s PDM→Opus capture
 * segments (timing/fault injection), HPKE seal-before-commit, durable star
 * marker journal, simulated 4 KiB×64-page SPI NAND with power-cut injection,
 * BQ27427 power samples, LED pattern output and accelerated 60-minute time.
 *
 * No device/hardware access; build/run via firmware/tests/run_sim_tests.sh.
 */
#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pendant/capture_fsm.h"
#include "pendant/features.h"
#include "pendant/power_fsm.h"
#include "pendant/storage_fsm.h"
#include "pendant/ux_fsm.h"
#include "nand_ring.h"

#define SIM_PAGE_SIZE 4096U
#define SIM_PAGES_PER_BLOCK 64U
#define SIM_BLOCK_SIZE (SIM_PAGE_SIZE * SIM_PAGES_PER_BLOCK)
#define SIM_BLOCK_COUNT 8U
#define SIM_PAYLOAD_LEN 7160U /* 2 s sealed container stored payload */
#define SIM_SEGMENT_MS 2000U
#define SIM_STAR_FLASH_MS 120U
#define SIM_MARK_SLOTS 128U
#define SIM_TWO_PAGE_BYTES (SIM_PAGE_SIZE - NAND_RING_PAGE_HEADER_BYTES) * 2U

#if SIM_PAYLOAD_LEN > SIM_TWO_PAGE_BYTES
#error "sim payload expects two NAND data pages"
#endif

struct sim_nand {
	uint8_t *mem;
	bool bad[SIM_BLOCK_COUNT];
	uint32_t mut_ops;
	int cut_at;
	uint32_t cut_prefix;
	bool cut_triggered;
	uint32_t bad_ops;
};

struct sim_mark {
	bool valid;
	uint64_t marker_seq;
	uint64_t uptime_ms;
	uint32_t session_id;
	uint32_t star_index;
	uint32_t frame_index;
	uint32_t nearest_seq;
};

struct sim_device {
	uint64_t now_ms;
	struct pendant_capture cap;
	struct pendant_storage storage;
	struct pendant_power power;
	struct sim_nand nand;
	struct nand_ring ring;
	struct nand_ring_cfg ring_cfg;
	_Alignas(4) uint8_t scratch[SIM_PAGE_SIZE * 2U];
	bool audio_busy;
	bool audio_stop;
	bool segment_active;
	uint64_t segment_start_ms;
	uint64_t segment_finish_ms;
	uint64_t session_start_ms;
	uint32_t session_segments;
	uint32_t committed_records;
	uint64_t last_record_seq;
	enum pendant_led_pattern led;
	bool star_flash;
	uint64_t star_flash_until_ms;
	struct sim_mark marks[SIM_MARK_SLOTS];
	uint32_t mark_count;
	uint64_t mark_next_seq;
	int inject_capture_fail_after;
	int inject_seal_fail_after;
	int inject_commit_fail_after;
	uint32_t led_transitions;
	uint32_t fault_count;
};

static struct sim_device sim;
static int failures;
static bool verbose;

#define CHECK(cond) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
		failures++; \
	} \
} while (0)

static void logv(const char *fmt, ...)
{
	if (!verbose) {
		return;
	}
	va_list ap;

	va_start(ap, fmt);
	printf("SIM ");
	vprintf(fmt, ap);
	printf("\n");
	va_end(ap);
}

static void put32(uint8_t *p, uint32_t v)
{
	for (uint32_t i = 0; i < 4U; i++) {
		p[i] = (uint8_t)(v >> (i * 8U));
	}
}

/* ---- simulated NAND backend (4 KiB × 64 pages × 8 blocks) ---- */
static size_t sim_page_off(uint32_t block, uint32_t page)
{
	return (size_t)block * SIM_BLOCK_SIZE + (size_t)page * SIM_PAGE_SIZE;
}

static bool sim_cut_now(struct sim_nand *s)
{
	if (s->cut_at >= 0 && !s->cut_triggered &&
	    s->mut_ops == (uint32_t)s->cut_at) {
		s->mut_ops++;
		s->cut_triggered = true;
		return true;
	}
	return false;
}

static int sim_read_page(void *io, uint32_t block, uint32_t page, uint8_t *buf)
{
	struct sim_nand *s = (struct sim_nand *)io;

	if (block >= SIM_BLOCK_COUNT || page >= SIM_PAGES_PER_BLOCK ||
	    buf == NULL) {
		return -EINVAL;
	}
	if (s->bad[block]) {
		return -EIO;
	}
	memcpy(buf, s->mem + sim_page_off(block, page), SIM_PAGE_SIZE);
	return 0;
}

static int sim_program_page(void *io, uint32_t block, uint32_t page,
			    const uint8_t *buf)
{
	struct sim_nand *s = (struct sim_nand *)io;

	if (block >= SIM_BLOCK_COUNT || page >= SIM_PAGES_PER_BLOCK ||
	    buf == NULL) {
		return -EINVAL;
	}
	if (s->bad[block]) {
		s->bad_ops++;
		return -EIO;
	}
	if (sim_cut_now(s)) {
		uint32_t n = s->cut_prefix > SIM_PAGE_SIZE ?
			SIM_PAGE_SIZE : s->cut_prefix;

		memcpy(s->mem + sim_page_off(block, page), buf, n);
		return -EIO;
	}
	memcpy(s->mem + sim_page_off(block, page), buf, SIM_PAGE_SIZE);
	s->mut_ops++;
	return 0;
}

static int sim_erase_block(void *io, uint32_t block)
{
	struct sim_nand *s = (struct sim_nand *)io;

	if (block >= SIM_BLOCK_COUNT) {
		return -EINVAL;
	}
	if (s->bad[block]) {
		s->bad_ops++;
		return -EIO;
	}
	if (sim_cut_now(s)) {
		uint32_t n = s->cut_prefix > SIM_BLOCK_SIZE ?
			SIM_BLOCK_SIZE : s->cut_prefix;

		memset(s->mem + (size_t)block * SIM_BLOCK_SIZE, 0xFF, n);
		return -EIO;
	}
	memset(s->mem + (size_t)block * SIM_BLOCK_SIZE, 0xFF, SIM_BLOCK_SIZE);
	s->mut_ops++;
	return 0;
}

static int sim_is_bad(void *io, uint32_t block)
{
	struct sim_nand *s = (struct sim_nand *)io;

	return (block >= SIM_BLOCK_COUNT || s->bad[block]) ? 1 : 0;
}

static void sim_nand_alloc(void)
{
	sim.nand.mem = malloc((size_t)SIM_BLOCK_SIZE * SIM_BLOCK_COUNT);
	if (sim.nand.mem == NULL) {
		fprintf(stderr, "sim: malloc NAND failed\n");
		exit(2);
	}
	memset(sim.nand.mem, 0xFF, (size_t)SIM_BLOCK_SIZE * SIM_BLOCK_COUNT);
	memset(sim.nand.bad, 0, sizeof(sim.nand.bad));
	sim.nand.mut_ops = 0;
	sim.nand.cut_at = -1;
	sim.nand.cut_prefix = 0;
	sim.nand.cut_triggered = false;
	sim.nand.bad_ops = 0;
}

static void sim_ring_cfg_init(void)
{
	memset(&sim.ring_cfg, 0, sizeof(sim.ring_cfg));
	sim.ring_cfg.page_size = SIM_PAGE_SIZE;
	sim.ring_cfg.pages_per_block = SIM_PAGES_PER_BLOCK;
	sim.ring_cfg.block_count = SIM_BLOCK_COUNT;
	sim.ring_cfg.io = &sim.nand;
	sim.ring_cfg.read_page = sim_read_page;
	sim.ring_cfg.program_page = sim_program_page;
	sim.ring_cfg.erase_block = sim_erase_block;
	sim.ring_cfg.is_bad = sim_is_bad;
	sim.ring_cfg.scratch = sim.scratch;
	sim.ring_cfg.scratch_len = sizeof(sim.scratch);
}

/* ---- LED / marks / power / capture / storage helpers ---- */
static void sim_led_update(void)
{
	struct pendant_ux_input in = {
		.capture = &sim.cap,
		.power = sim.power.state,
		.storage_full = false,
		.storage_fault = (sim.storage.state == PENDANT_STORAGE_FAULT),
		.syncing = false,
		.star_flash = sim.star_flash,
		.recovery_requested = false,
	};
	enum pendant_led_pattern pat = pendant_ux_led(&in);

	if (pat != sim.led) {
		sim.led = pat;
		sim.led_transitions++;
		logv("UX pattern=%s rgb? input power=%s capture=%s storage=%s",
		     pendant_ux_led_name(pat),
		     pendant_power_state_name(sim.power.state),
		     pendant_capture_state_name(sim.cap.state),
		     pendant_storage_state_name(sim.storage.state));
	}
}

static enum pendant_storage_action
sim_storage_event(enum pendant_storage_event ev)
{
	enum pendant_storage_action act = pendant_storage_event(&sim.storage, ev);

	logv("storage ev=%d act=%d state=%s committed=%u dropped=%u fault=%u plaintext=%d sealed=%d inv=%d",
	     (int)ev, (int)act, pendant_storage_state_name(sim.storage.state),
	     sim.storage.committed_segments, sim.storage.dropped_segments,
	     sim.storage.fault_count, sim.storage.plaintext_present ? 1 : 0,
	     sim.storage.sealed_present ? 1 : 0,
	     pendant_storage_seal_before_commit_ok(&sim.storage) ? 1 : 0);
	CHECK(pendant_storage_seal_before_commit_ok(&sim.storage));
	if (sim.storage.state == PENDANT_STORAGE_FAULT) {
		sim.fault_count++;
	}
	sim_led_update();
	return act;
}

static uint64_t sim_add_mark(uint32_t session_id, uint32_t star_index,
			     uint32_t frame_index, uint32_t nearest_seq)
{
	if (sim.mark_count >= SIM_MARK_SLOTS) {
		/* Mirrors star_marks.c: full journal erases only marks partition;
		 * marker_seq continues monotonically from previous max. */
		for (uint32_t i = 0; i < SIM_MARK_SLOTS; i++) {
			sim.marks[i].valid = false;
		}
		sim.mark_count = 0;
	}
	uint32_t slot = sim.mark_count;

	memset(&sim.marks[slot], 0, sizeof(sim.marks[slot]));
	sim.marks[slot].valid = true;
	sim.marks[slot].marker_seq = sim.mark_next_seq++;
	sim.marks[slot].uptime_ms = sim.now_ms;
	sim.marks[slot].session_id = session_id;
	sim.marks[slot].star_index = star_index;
	sim.marks[slot].frame_index = frame_index;
	sim.marks[slot].nearest_seq = nearest_seq;
	sim.mark_count++;
	logv("MARK seq=%llu slot=%u frame=%u nearest=%u session=%u",
	     (unsigned long long)sim.marks[slot].marker_seq, slot,
	     frame_index, nearest_seq, session_id);
	return sim.marks[slot].marker_seq;
}

static void sim_begin_segment(void)
{
	if (!sim.audio_busy || sim.audio_stop) {
		return;
	}
	if (sim.storage.state == PENDANT_STORAGE_IDLE) {
		(void)sim_storage_event(PENDANT_STORAGE_EV_BEGIN_SEGMENT);
	}
	sim.segment_active = true;
	sim.segment_start_ms = sim.now_ms;
	sim.segment_finish_ms = sim.now_ms + SIM_SEGMENT_MS;
	logv("segment start t=%llu session=%u next=%u",
	     (unsigned long long)sim.now_ms, sim.cap.session_id,
	     sim.session_segments + 1U);
}

static void sim_make_payload(uint32_t session_id, uint32_t seg_index,
			     uint8_t out[SIM_PAYLOAD_LEN])
{
	memcpy(out, "SIMSEAL1", 8);
	put32(out + 8, session_id);
	put32(out + 12, seg_index);
	for (size_t i = 16; i < SIM_PAYLOAD_LEN; i++) {
		out[i] = (uint8_t)((i * 13U + seg_index * 7U + session_id * 3U) & 0xFFU);
	}
}

static bool sim_payload_matches(const uint8_t *payload, size_t len,
				uint32_t session_id, uint32_t seg_index)
{
	if (len != SIM_PAYLOAD_LEN || memcmp(payload, "SIMSEAL1", 8) != 0) {
		return false;
	}
	uint8_t expect[SIM_PAYLOAD_LEN];

	sim_make_payload(session_id, seg_index, expect);
	return memcmp(payload, expect, len) == 0;
}

static void sim_complete_segment(void)
{
	static uint8_t payload[SIM_PAYLOAD_LEN];
	sim.segment_active = false;
	if (sim.storage.state != PENDANT_STORAGE_ACQUIRING) {
		logv("segment complete t=%llu but storage=%s -> drop",
		     (unsigned long long)sim.now_ms,
		     pendant_storage_state_name(sim.storage.state));
		sim.audio_busy = false;
		sim.audio_stop = false;
		return;
	}
	if (sim.inject_capture_fail_after >= 0) {
		if (sim.inject_capture_fail_after == 0) {
			sim.inject_capture_fail_after = -1;
			logv("injected capture failure t=%llu", (unsigned long long)sim.now_ms);
			/* Mirror fixed main.c: latch capture + storage fault. */
			(void)pendant_capture_event(&sim.cap, PENDANT_CAP_EV_FAULT);
			(void)sim_storage_event(PENDANT_STORAGE_EV_FAULT);
			sim.audio_busy = false;
			sim.audio_stop = false;
			sim_led_update();
			return;
		}
		sim.inject_capture_fail_after--;
	}
	(void)sim_storage_event(PENDANT_STORAGE_EV_SEGMENT_READY);
	if (sim.inject_seal_fail_after >= 0) {
		if (sim.inject_seal_fail_after == 0) {
			sim.inject_seal_fail_after = -1;
			logv("injected seal failure t=%llu", (unsigned long long)sim.now_ms);
			(void)sim_storage_event(PENDANT_STORAGE_EV_SEAL_FAIL);
			(void)pendant_capture_event(&sim.cap, PENDANT_CAP_EV_FAULT);
			sim.audio_busy = false;
			sim.audio_stop = false;
			sim_led_update();
			return;
		}
		sim.inject_seal_fail_after--;
	}
	(void)sim_storage_event(PENDANT_STORAGE_EV_SEAL_OK);
	if (sim.inject_commit_fail_after >= 0) {
		if (sim.inject_commit_fail_after == 0) {
			sim.inject_commit_fail_after = -1;
			logv("injected commit failure t=%llu", (unsigned long long)sim.now_ms);
			(void)sim_storage_event(PENDANT_STORAGE_EV_COMMIT_FAIL);
			(void)pendant_capture_event(&sim.cap, PENDANT_CAP_EV_FAULT);
			sim.audio_busy = false;
			sim.audio_stop = false;
			sim_led_update();
			return;
		}
		sim.inject_commit_fail_after--;
	}
	uint32_t seg_index = sim.session_segments + 1U;

	sim_make_payload(sim.cap.session_id, seg_index, payload);
	struct nand_ring_record rec;
	int rc = nand_ring_append(&sim.ring, payload, sizeof(payload),
				  sim.cap.session_id, NAND_RING_FLAG_SEALED, &rec);

	if (rc != 0) {
		logv("NAND append failed rc=%d cut=%d t=%llu", rc,
		     sim.nand.cut_triggered ? 1 : 0, (unsigned long long)sim.now_ms);
		(void)sim_storage_event(PENDANT_STORAGE_EV_COMMIT_FAIL);
		(void)pendant_capture_event(&sim.cap, PENDANT_CAP_EV_FAULT);
		sim.audio_busy = false;
		sim.audio_stop = false;
		sim_led_update();
		return;
	}
	(void)sim_storage_event(PENDANT_STORAGE_EV_COMMIT_OK);
	sim.committed_records++;
	sim.session_segments++;
	sim.last_record_seq = rec.record_seq;
	logv("sealed seq=%llu session=%u seg=%u len=%u t=%llu",
	     (unsigned long long)rec.record_seq, sim.cap.session_id,
	     seg_index, (unsigned)sizeof(payload), (unsigned long long)sim.now_ms);
	if (sim.audio_stop) {
		sim.audio_busy = false;
		sim.audio_stop = false;
		logv("session stopped t=%llu segments=%u",
		     (unsigned long long)sim.now_ms, sim.session_segments);
		return;
	}
	sim_begin_segment();
}

static enum pendant_capture_action
sim_capture_event(enum pendant_capture_event ev)
{
	if (ev == PENDANT_CAP_EV_TAP && sim.audio_busy &&
	    sim.cap.state == PENDANT_CAPTURE_IDLE) {
		logv("audio busy finalizing; tap ignored");
		return PENDANT_CAP_ACT_NONE;
	}
	enum pendant_capture_action act = pendant_capture_event(&sim.cap, ev);

	logv("capture ev=%d act=%d state=%s stars=%u session=%u",
	     (int)ev, (int)act, pendant_capture_state_name(sim.cap.state),
	     sim.cap.star_count, sim.cap.session_id);
	switch (act) {
	case PENDANT_CAP_ACT_START_MOMENT:
		if (!sim.audio_busy) {
			sim.audio_busy = true;
			sim.audio_stop = false;
			sim.session_start_ms = sim.now_ms;
			sim.session_segments = 0;
			sim_begin_segment();
		}
		break;
	case PENDANT_CAP_ACT_START_AMBIENT:
		/* Ambient feature scenario tests FSM/UX only; no audio worker. */
		sim.audio_busy = false;
		break;
	case PENDANT_CAP_ACT_SAVE_MOMENT:
	case PENDANT_CAP_ACT_STOP_AMBIENT:
	case PENDANT_CAP_ACT_PAUSE_AMBIENT:
		if (sim.audio_busy) {
			sim.audio_stop = true;
			logv("stop requested; finalizing segment");
		}
		break;
	case PENDANT_CAP_ACT_WRITE_STAR: {
		int64_t elapsed = (int64_t)sim.now_ms - (int64_t)sim.session_start_ms;

		if (elapsed < 0) {
			elapsed = 0;
		}
		(void)sim_add_mark(sim.cap.session_id, sim.cap.star_count,
				   (uint32_t)(elapsed / 20), sim.storage.committed_segments);
		sim.star_flash = true;
		sim.star_flash_until_ms = sim.now_ms + SIM_STAR_FLASH_MS;
		break;
	}
	case PENDANT_CAP_ACT_FAULT_LATCH:
		if (sim.audio_busy) {
			sim.audio_stop = true;
		}
		(void)sim_storage_event(PENDANT_STORAGE_EV_FAULT);
		sim.audio_busy = false;
		sim.audio_stop = false;
		sim.segment_active = false;
		break;
	case PENDANT_CAP_ACT_RECOVER:
		(void)sim_storage_event(PENDANT_STORAGE_EV_RECOVER_OK);
		break;
	default:
		break;
	}
	sim_led_update();
	return act;
}

static void sim_run_ms(uint64_t ms)
{
	uint64_t end = sim.now_ms + ms;

	while (sim.now_ms < end) {
		uint64_t next = end;

		if (sim.segment_active && sim.segment_finish_ms < next) {
			next = sim.segment_finish_ms;
		}
		if (sim.star_flash && sim.star_flash_until_ms < next) {
			next = sim.star_flash_until_ms;
		}
		sim.now_ms = next;
		bool did = false;

		if (sim.star_flash && sim.now_ms >= sim.star_flash_until_ms) {
			sim.star_flash = false;
			sim_led_update();
			did = true;
		}
		if (sim.segment_active && sim.now_ms >= sim.segment_finish_ms) {
			sim_complete_segment();
			sim_led_update();
			did = true;
		}
		if (sim.now_ms >= end) {
			break;
		}
		if (!did) {
			break;
		}
	}
}

static enum pendant_power_action sim_power_sample(bool valid, bool vbus,
						  bool charging, int16_t current,
						  uint8_t soc, int16_t temp_c)
{
	struct pendant_power_sample s = {
		.valid = valid, .vbus = vbus, .charging = charging,
		.current_ma = current, .soc = soc, .temp_c = temp_c,
	};
	enum pendant_power_action act = pendant_power_sample(&sim.power, &s);

	logv("power state=%s act=%d soc=%u temp=%d charging=%d capture_allowed=%d auto_save=%d",
	     pendant_power_state_name(sim.power.state), (int)act, soc, temp_c,
	     charging ? 1 : 0,
	     pendant_power_capture_allowed(&sim.power) ? 1 : 0,
	     pendant_power_auto_save_required(&sim.power) ? 1 : 0);
	sim_led_update();
	return act;
}

static void sim_reboot(void)
{
	sim.now_ms = 0;
	sim.audio_busy = false;
	sim.audio_stop = false;
	sim.segment_active = false;
	sim.star_flash = false;
	sim.committed_records = 0;
	sim.session_segments = 0;
	sim.last_record_seq = 0;
	sim.led = PENDANT_LED_OFF;
	pendant_capture_init(&sim.cap);
	pendant_storage_init(&sim.storage);
	pendant_power_init(&sim.power);
	sim_ring_cfg_init();
	CHECK(nand_ring_open(&sim.ring, &sim.ring_cfg) == 0);
	sim_led_update();
}

static void sim_device_init(void)
{
	if (sim.nand.mem != NULL) {
		free(sim.nand.mem);
		sim.nand.mem = NULL;
	}
	memset(&sim, 0, sizeof(sim));
	sim.nand.mem = NULL;
	sim.inject_capture_fail_after = -1;
	sim.inject_seal_fail_after = -1;
	sim.inject_commit_fail_after = -1;
	sim.mark_next_seq = 1;
	sim_led_update();
	sim_nand_alloc();
	sim_ring_cfg_init();
	pendant_capture_init(&sim.cap);
	pendant_storage_init(&sim.storage);
	pendant_power_init(&sim.power);
	CHECK(nand_ring_open(&sim.ring, &sim.ring_cfg) == 0);
	sim_led_update();
}

static void sim_device_destroy(void)
{
	free(sim.nand.mem);
	sim.nand.mem = NULL;
}

/* ---- scan/read helpers ---- */
struct scan_ctx {
	uint64_t seqs[64];
	uint32_t count;
};

static void scan_cb(const struct nand_ring_record *rec, void *user)
{
	struct scan_ctx *ctx = (struct scan_ctx *)user;

	if (ctx->count < 64U) {
		ctx->seqs[ctx->count++] = rec->record_seq;
	}
}

static int sim_scan_records(struct nand_ring_stats *stats, struct scan_ctx *ctx)
{
	memset(ctx, 0, sizeof(*ctx));
	return nand_ring_scan(&sim.ring_cfg, scan_cb, ctx, stats);
}

/* ---- scenarios ---- */
static void setup_battery_ok(void)
{
	enum pendant_power_action act = sim_power_sample(true, false, false, 0,
							 80, 25);

	CHECK(act == PENDANT_POWER_ACT_NONE);
	CHECK(sim.power.state == PENDANT_POWER_BATTERY_OK);
	CHECK(pendant_power_capture_allowed(&sim.power));
	CHECK(!pendant_power_auto_save_required(&sim.power));
}

static void scenario_moment(void)
{
	struct nand_ring_stats st;
	struct scan_ctx ctx;
	uint8_t payload[SIM_PAYLOAD_LEN];
	struct nand_ring_record rec;

	printf("[scenario] moment: tap -> streaming -> star -> hold -> sealed records\n");
	sim_device_init();
	setup_battery_ok();
	CHECK(sim.cap.state == PENDANT_CAPTURE_IDLE);
	CHECK(sim.led == PENDANT_LED_OFF);

	CHECK(sim_capture_event(PENDANT_CAP_EV_TAP) == PENDANT_CAP_ACT_START_MOMENT);
	CHECK(sim.cap.state == PENDANT_CAPTURE_MOMENT_REC);
	CHECK(sim.audio_busy && sim.segment_active && sim.storage.state == PENDANT_STORAGE_ACQUIRING);
	CHECK(sim.led == PENDANT_LED_MOMENT_GREEN_SOLID);

	sim_run_ms(2500);
	CHECK(sim.committed_records == 1U && sim.last_record_seq == 1U);
	CHECK(sim.storage.state == PENDANT_STORAGE_ACQUIRING && sim.segment_active);
	CHECK(sim.led == PENDANT_LED_MOMENT_GREEN_SOLID);

	CHECK(sim_capture_event(PENDANT_CAP_EV_TAP) == PENDANT_CAP_ACT_WRITE_STAR);
	CHECK(sim.cap.star_count == 1U && sim.mark_count == 1U);
	CHECK(sim.marks[0].marker_seq == 1U && sim.marks[0].frame_index == 125U);
	CHECK(sim.marks[0].nearest_seq == 1U);
	CHECK(sim.star_flash && sim.led == PENDANT_LED_STAR_FLASH);
	sim_run_ms(130);
	CHECK(!sim.star_flash && sim.led == PENDANT_LED_MOMENT_GREEN_SOLID);

	sim_run_ms(1400); /* t=4030: segment 2 committed, segment 3 active */
	CHECK(sim.committed_records == 2U && sim.last_record_seq == 2U);
	CHECK(sim.storage.state == PENDANT_STORAGE_ACQUIRING && sim.segment_active);

	CHECK(sim_capture_event(PENDANT_CAP_EV_HOLD) == PENDANT_CAP_ACT_SAVE_MOMENT);
	CHECK(sim.cap.state == PENDANT_CAPTURE_IDLE);
	CHECK(sim.audio_busy && sim.audio_stop && sim.segment_active);
	CHECK(sim.led == PENDANT_LED_OFF);

	sim_run_ms(2100);
	CHECK(sim.committed_records == 3U && sim.last_record_seq == 3U);
	CHECK(sim.session_segments == 3U);
	CHECK(!sim.audio_busy && !sim.segment_active);
	CHECK(sim.storage.state == PENDANT_STORAGE_IDLE);
	CHECK(sim.led == PENDANT_LED_OFF);
	CHECK(sim.storage.dropped_segments == 0U);
	CHECK(!sim.storage.plaintext_committed);
	CHECK(sim.nand.bad_ops == 0U);

	CHECK(sim_scan_records(&st, &ctx) == 0);
	CHECK(st.valid_records == 3U && st.max_record_seq == 3U);
	for (uint32_t s = 1; s <= 3; s++) {
		CHECK(nand_ring_read(&sim.ring_cfg, s, payload, sizeof(payload), &rec) == 0);
		CHECK(rec.session_id == 1U);
		CHECK(sim_payload_matches(payload, sizeof(payload), 1U, s));
	}
	printf("  moment PASS: committed=3 sealed_records=3 marks=1 plaintext_committed=0 led_transitions=%u\n",
	       sim.led_transitions);
	sim_device_destroy();
}

static void scenario_power(void)
{
	printf("[scenario] power: charging/low/critical/thermal/standby/wake + auto-save\n");
	sim_device_init();
	setup_battery_ok();
	CHECK(sim.led == PENDANT_LED_OFF);

	CHECK(sim_power_sample(true, true, true, 90, 50, 25) == PENDANT_POWER_ACT_NONE);
	CHECK(sim.power.state == PENDANT_POWER_CHARGING);
	CHECK(sim.led == PENDANT_LED_CHARGING_WHITE_BREATH);

	CHECK(sim_power_sample(true, false, false, 0, 8, 25) ==
	      PENDANT_POWER_ACT_REQUEST_AUTO_SAVE);
	CHECK(sim.power.state == PENDANT_POWER_LOW_BATTERY);
	CHECK(pendant_power_auto_save_required(&sim.power));
	CHECK(pendant_power_capture_allowed(&sim.power));
	CHECK(sim.led == PENDANT_LED_LOW_BATTERY_AMBER_BLINK);

	CHECK(sim_capture_event(PENDANT_CAP_EV_TAP) == PENDANT_CAP_ACT_START_MOMENT);
	sim_run_ms(2100);
	CHECK(sim.committed_records == 1U);

	CHECK(sim_power_sample(true, false, false, 0, 2, 25) ==
	      PENDANT_POWER_ACT_REQUEST_AUTO_SAVE);
	CHECK(sim.power.state == PENDANT_POWER_CRITICAL_BATTERY);
	CHECK(!pendant_power_capture_allowed(&sim.power));
	CHECK(sim.led == PENDANT_LED_LOW_BATTERY_AMBER_BLINK);
	/* Critical battery policy: stop/save current segment immediately. */
	CHECK(sim_capture_event(PENDANT_CAP_EV_HOLD) == PENDANT_CAP_ACT_SAVE_MOMENT);
	sim_run_ms(2100);
	CHECK(sim.cap.state == PENDANT_CAPTURE_IDLE && !sim.audio_busy);
	CHECK(sim.committed_records == 2U);
	CHECK(sim.storage.state == PENDANT_STORAGE_IDLE);
	CHECK(!sim.storage.plaintext_committed);

	CHECK(sim_power_sample(true, false, false, 0, 80, 50) ==
	      PENDANT_POWER_ACT_LATCH_THERMAL);
	CHECK(sim.power.state == PENDANT_POWER_THERMAL_FAULT);
	CHECK(!pendant_power_capture_allowed(&sim.power));
	CHECK(sim.led == PENDANT_LED_FAULT_RED_BLINK);
	/* Latched thermal ignores cool samples until explicit recovery. */
	CHECK(sim_power_sample(true, false, false, 0, 80, 25) == PENDANT_POWER_ACT_NONE);
	CHECK(sim.power.state == PENDANT_POWER_THERMAL_FAULT);
	CHECK(sim.led == PENDANT_LED_FAULT_RED_BLINK);
	CHECK(pendant_power_recover_thermal(&sim.power) ==
	      PENDANT_POWER_ACT_RECOVER_THERMAL);
	CHECK(sim.power.state == PENDANT_POWER_BATTERY_OK);
	sim_led_update();
	CHECK(pendant_power_enter_standby(&sim.power) ==
	      PENDANT_POWER_ACT_ENTER_LOW_POWER);
	CHECK(sim.power.state == PENDANT_POWER_STANDBY);
	CHECK(!pendant_power_capture_allowed(&sim.power));
	sim_led_update();
	CHECK(sim.led == PENDANT_LED_OFF);
	CHECK(pendant_power_wake(&sim.power) == PENDANT_POWER_ACT_WAKE);
	CHECK(sim.power.state == PENDANT_POWER_BATTERY_OK);
	CHECK(pendant_power_capture_allowed(&sim.power));
	/* Invalid gauge sample is ignored. */
	CHECK(sim_power_sample(false, false, false, 0, 0, 0) == PENDANT_POWER_ACT_NONE);
	CHECK(sim.power.state == PENDANT_POWER_BATTERY_OK);
	printf("  power PASS: charging/low/critical/auto-save/thermal-latch/recover/standby/wake\n");
	sim_device_destroy();
}

static void scenario_faults(void)
{
	struct nand_ring_stats st;
	struct scan_ctx ctx;
	uint8_t payload[SIM_PAYLOAD_LEN];
	struct nand_ring_record rec;

	printf("[scenario] faults: inject capture/seal/commit failures + recover\n");
	for (int kind = 0; kind < 3; kind++) {
		sim_device_init();
		setup_battery_ok();
		if (kind == 0) {
			sim.inject_capture_fail_after = 0;
		} else if (kind == 1) {
			sim.inject_seal_fail_after = 0;
		} else {
			sim.inject_commit_fail_after = 0;
		}
		CHECK(sim_capture_event(PENDANT_CAP_EV_TAP) == PENDANT_CAP_ACT_START_MOMENT);
		sim_run_ms(2100);
		CHECK(sim.cap.state == PENDANT_CAPTURE_FAULT);
		CHECK(sim.storage.state == PENDANT_STORAGE_FAULT);
		CHECK(!sim.audio_busy && !sim.segment_active);
		CHECK(sim.committed_records == 0U);
		CHECK(!sim.storage.plaintext_committed);
		CHECK(!sim.storage.plaintext_present);
		CHECK(sim.led == PENDANT_LED_FAULT_RED_BLINK);
		/* Fault blocks tap; recover clears both capture and storage faults. */
		CHECK(sim_capture_event(PENDANT_CAP_EV_TAP) == PENDANT_CAP_ACT_NONE);
		CHECK(sim_capture_event(PENDANT_CAP_EV_RECOVER_OK) == PENDANT_CAP_ACT_RECOVER);
		CHECK(sim.cap.state == PENDANT_CAPTURE_IDLE);
		CHECK(sim.storage.state == PENDANT_STORAGE_IDLE);
		CHECK(sim.led == PENDANT_LED_OFF);
		/* Clean session after recovery commits correctly. */
		CHECK(sim_capture_event(PENDANT_CAP_EV_TAP) == PENDANT_CAP_ACT_START_MOMENT);
		sim_run_ms(2100);
		CHECK(sim.cap.state == PENDANT_CAPTURE_MOMENT_REC);
		CHECK(sim.committed_records == 1U);
		CHECK(sim_capture_event(PENDANT_CAP_EV_HOLD) == PENDANT_CAP_ACT_SAVE_MOMENT);
		sim_run_ms(2100);
		CHECK(sim.committed_records == 2U);
		CHECK(sim.cap.state == PENDANT_CAPTURE_IDLE);
		CHECK(sim.storage.state == PENDANT_STORAGE_IDLE);
		CHECK(sim_scan_records(&st, &ctx) == 0);
		CHECK(st.valid_records == 2U);
		CHECK(nand_ring_read(&sim.ring_cfg, 2U, payload, sizeof(payload), &rec) == 0);
		CHECK(sim_payload_matches(payload, sizeof(payload), rec.session_id, 2U));
		sim_device_destroy();
	}
	printf("  faults PASS: capture/seal/commit failure latch both FSMs, no plaintext commit, recover+clean session ok\n");
}

static void scenario_wrap_marks(void)
{
	struct nand_ring_stats st;
	struct scan_ctx ctx;
	uint8_t payload[SIM_PAYLOAD_LEN];
	struct nand_ring_record rec;

	printf("[scenario] wrap: 128-slot mark journal wrap + 8-block NAND ring eviction\n");
	sim_device_init();
	setup_battery_ok();
	for (uint32_t i = 1; i <= 130U; i++) {
		uint64_t seq = sim_add_mark(9U, i, i * 20U, i);

		CHECK(seq == i);
		CHECK(sim.marks[(i - 1U) % SIM_MARK_SLOTS].valid);
		if (i == 128U) {
			CHECK(sim.mark_count == 128U);
		}
		if (i == 129U) {
			CHECK(sim.mark_count == 1U);
			CHECK(sim.marks[0].marker_seq == 129U);
		}
		if (i == 130U) {
			CHECK(sim.mark_count == 2U);
			CHECK(sim.marks[1].marker_seq == 130U);
		}
	}
	/* Continuous capture across ring wrap: 15 two-second segments > 8 blocks. */
	CHECK(sim_capture_event(PENDANT_CAP_EV_TAP) == PENDANT_CAP_ACT_START_MOMENT);
	for (int i = 0; i < 15; i++) {
		sim_run_ms(2000);
	}
	CHECK(sim.committed_records == 15U && sim.last_record_seq == 15U);
	CHECK(sim_scan_records(&st, &ctx) == 0);
	CHECK(st.valid_records == SIM_BLOCK_COUNT);
	CHECK(st.max_record_seq == 15U);
	CHECK(ctx.count == SIM_BLOCK_COUNT);
	bool seen[16];

	memset(seen, 0, sizeof(seen));
	for (uint32_t i = 0; i < ctx.count; i++) {
		CHECK(ctx.seqs[i] >= 8U && ctx.seqs[i] <= 15U);
		seen[ctx.seqs[i]] = true;
	}
	for (uint32_t s = 8; s <= 15; s++) {
		CHECK(seen[s]);
		CHECK(nand_ring_read(&sim.ring_cfg, s, payload, sizeof(payload), &rec) == 0);
		CHECK(rec.session_id == 1U);
		/* Segment index = record seq within this second session. */
		CHECK(sim_payload_matches(payload, sizeof(payload), 1U, s));
	}
	CHECK(nand_ring_read(&sim.ring_cfg, 1U, payload, sizeof(payload), &rec) == -ENOENT);
	CHECK(sim_capture_event(PENDANT_CAP_EV_HOLD) == PENDANT_CAP_ACT_SAVE_MOMENT);
	sim_run_ms(2100);
	CHECK(sim.cap.state == PENDANT_CAPTURE_IDLE);
	CHECK(!sim.audio_busy && sim.storage.state == PENDANT_STORAGE_IDLE);
	CHECK(sim.committed_records == 16U && sim.last_record_seq == 16U);
	printf("  wrap PASS: marks 130→count=2 seq=130, NAND ring valid=8 latest=15..16 exact; old evicted\n");
	sim_device_destroy();
}

static void scenario_powercut(void)
{
	printf("[scenario] powercut: NAND erase/page/header/commit cuts during capture\n");
	int trials = 0;

	for (int cut_off = 0; cut_off <= 4; cut_off++) {
		for (int variant = 0; variant < 2; variant++) {
			struct nand_ring_stats st;
			struct scan_ctx ctx;
			uint8_t payload[SIM_PAYLOAD_LEN];
			struct nand_ring_record rec;
			uint8_t p1[SIM_PAYLOAD_LEN], p2[SIM_PAYLOAD_LEN];

			sim_device_init();
			setup_battery_ok();
			CHECK(sim_capture_event(PENDANT_CAP_EV_TAP) ==
			      PENDANT_CAP_ACT_START_MOMENT);
			sim_run_ms(2000); /* commit record 1 */
			sim_run_ms(2000); /* commit record 2 */
			CHECK(sim.committed_records == 2U && sim.last_record_seq == 2U);
			sim_make_payload(1U, 1U, p1);
			sim_make_payload(1U, 2U, p2);
			/* Star marker before cut must persist across reboot. */
			CHECK(sim_capture_event(PENDANT_CAP_EV_TAP) ==
			      PENDANT_CAP_ACT_WRITE_STAR);
			CHECK(sim.mark_count == 1U);
			sim.nand.cut_at = (int)sim.nand.mut_ops + cut_off;
			sim.nand.cut_prefix = (variant == 0) ?
				((cut_off == 0) ? SIM_BLOCK_SIZE / 2U : SIM_PAGE_SIZE / 2U) :
				((cut_off == 0) ? SIM_BLOCK_SIZE : SIM_PAGE_SIZE);
			sim.nand.cut_triggered = false;
			sim_run_ms(2000); /* third segment hits cut during append */
			CHECK(sim.nand.cut_triggered);
			CHECK(sim.cap.state == PENDANT_CAPTURE_FAULT);
			CHECK(sim.storage.state == PENDANT_STORAGE_FAULT);
			CHECK(!sim.audio_busy && !sim.segment_active);
			sim.nand.cut_at = -1;
			sim.nand.cut_triggered = false;
			/* Reboot: FSMs reset, marks persist, ring scans/recovers. */
			sim_reboot();
			setup_battery_ok();
			CHECK(sim.cap.state == PENDANT_CAPTURE_IDLE);
			CHECK(sim.storage.state == PENDANT_STORAGE_IDLE);
			CHECK(sim.mark_count == 1U && sim.marks[0].valid);
			CHECK(sim_scan_records(&st, &ctx) == 0);
			CHECK(st.valid_records >= 2U);
			CHECK(nand_ring_read(&sim.ring_cfg, 1U, payload, sizeof(payload), &rec) == 0 &&
			      memcmp(payload, p1, sizeof(p1)) == 0);
			CHECK(nand_ring_read(&sim.ring_cfg, 2U, payload, sizeof(payload), &rec) == 0 &&
			      memcmp(payload, p2, sizeof(p2)) == 0);
			/* Any extra committed record must be exact segment 3; no
			 * corrupt/invalid record may be accepted. */
			if (nand_ring_read(&sim.ring_cfg, 3U, payload, sizeof(payload), &rec) == 0) {
				CHECK(sim_payload_matches(payload, sizeof(payload), 1U, 3U));
			}
			/* Continue new session after recovery; prior records remain. */
			CHECK(sim_capture_event(PENDANT_CAP_EV_TAP) ==
			      PENDANT_CAP_ACT_START_MOMENT);
			sim_run_ms(2000);
			CHECK(sim.committed_records == 1U); /* new boot counter */
			CHECK(sim_scan_records(&st, &ctx) == 0);
			CHECK(st.valid_records <= SIM_BLOCK_COUNT);
			uint64_t new_seq = st.max_record_seq;

			CHECK(new_seq >= 3U);
			CHECK(nand_ring_read(&sim.ring_cfg, 1U, payload, sizeof(payload), &rec) == 0 &&
			      memcmp(payload, p1, sizeof(p1)) == 0);
			CHECK(nand_ring_read(&sim.ring_cfg, 2U, payload, sizeof(payload), &rec) == 0 &&
			      memcmp(payload, p2, sizeof(p2)) == 0);
			CHECK(nand_ring_read(&sim.ring_cfg, new_seq, payload, sizeof(payload), &rec) == 0);
			CHECK(sim_payload_matches(payload, sizeof(payload), rec.session_id, 1U));
			trials++;
			sim_device_destroy();
		}
	}
	printf("  powercut PASS: trials=%d cuts at erase/2payload/header/commit x partial/full; prior records + star marker survived, no invalid accepted, recovery append ok\n",
	       trials);
}

static void scenario_60min(void)
{
	struct nand_ring_stats st;
	struct scan_ctx ctx;
	uint8_t payload[SIM_PAYLOAD_LEN];
	struct nand_ring_record rec;

	printf("[scenario] 60min: accelerated 3600 s continuous capture + 60 s stars\n");
	sim_device_init();
	setup_battery_ok();
	CHECK(sim_capture_event(PENDANT_CAP_EV_TAP) == PENDANT_CAP_ACT_START_MOMENT);
	for (int minute = 1; minute <= 59; minute++) {
		sim_run_ms(60000);
		CHECK(sim.cap.state == PENDANT_CAPTURE_MOMENT_REC);
		CHECK(sim.audio_busy && !sim.audio_stop);
		CHECK(sim.storage.state != PENDANT_STORAGE_FAULT);
		CHECK(sim_capture_event(PENDANT_CAP_EV_TAP) == PENDANT_CAP_ACT_WRITE_STAR);
		CHECK(sim.mark_count == (uint32_t)minute);
	}
	CHECK(sim.now_ms == 3540000U);
	sim_run_ms(59999); /* up to 1 ms before the 60-min boundary */
	CHECK(sim.now_ms == 3599999U);
	CHECK(sim.cap.state == PENDANT_CAPTURE_MOMENT_REC);
	CHECK(sim.audio_busy && !sim.audio_stop && sim.segment_active);
	CHECK(sim.committed_records == 1799U);
	CHECK(sim.mark_count == 59U);
	CHECK(sim.marks[0].marker_seq == 1U && sim.marks[58].marker_seq == 59U);
	/* Hold 1 ms before the 60-min boundary; final segment flushes on stop. */
	CHECK(sim_capture_event(PENDANT_CAP_EV_HOLD) == PENDANT_CAP_ACT_SAVE_MOMENT);
	sim_run_ms(1);
	CHECK(sim.now_ms == 3600000U);
	CHECK(sim.cap.state == PENDANT_CAPTURE_IDLE);
	CHECK(!sim.audio_busy && !sim.segment_active);
	CHECK(sim.storage.state == PENDANT_STORAGE_IDLE);
	CHECK(sim.storage.fault_count == 0U);
	CHECK(sim.storage.dropped_segments == 0U);
	CHECK(!sim.storage.plaintext_committed);
	CHECK(sim.committed_records == 1800U);
	CHECK(sim.session_segments == 1800U);
	CHECK(sim.last_record_seq == 1800U);
	CHECK(sim.led == PENDANT_LED_OFF);
	CHECK(sim.nand.bad_ops == 0U);
	CHECK(sim_scan_records(&st, &ctx) == 0);
	CHECK(st.valid_records == SIM_BLOCK_COUNT);
	CHECK(st.max_record_seq == 1800U);
	/* Ring keeps latest 8 records 1793..1800; oldest evicted. */
	for (uint32_t s = 1793; s <= 1800; s++) {
		CHECK(nand_ring_read(&sim.ring_cfg, s, payload, sizeof(payload), &rec) == 0);
		CHECK(rec.session_id == 1U);
		CHECK(sim_payload_matches(payload, sizeof(payload), 1U, s));
	}
	CHECK(nand_ring_read(&sim.ring_cfg, 1U, payload, sizeof(payload), &rec) == -ENOENT);
	printf("  60min PASS: virtual_ms=3600000 segments=1800 records_sealed=1800 marks=59 ring_valid=8 latest_seq=1800 plaintext_committed=0 faults=0 dropped=0\n");
	sim_device_destroy();
}

static void scenario_ambient(void)
{
	printf("[scenario] ambient: opt-in feature flag + FSM/UX transitions\n");
	sim_device_init();
	setup_battery_ok();
	int act = sim_capture_event(PENDANT_CAP_EV_AMBIENT_ENABLE);

#if PENDANT_FEATURE_AMBIENT_CAPTURE
	CHECK(act == PENDANT_CAP_ACT_START_AMBIENT);
	CHECK(sim.cap.state == PENDANT_CAPTURE_AMBIENT_ARMED);
	CHECK(pendant_capture_is_recording(&sim.cap));
	CHECK(pendant_capture_is_visible(&sim.cap));
	CHECK(sim.led == PENDANT_LED_AMBIENT_BLUE_BREATH);
	CHECK(sim_capture_event(PENDANT_CAP_EV_HOLD) == PENDANT_CAP_ACT_PAUSE_AMBIENT);
	CHECK(sim.cap.state == PENDANT_CAPTURE_PAUSED);
	CHECK(!pendant_capture_is_recording(&sim.cap));
	CHECK(pendant_capture_is_visible(&sim.cap));
	CHECK(sim.led == PENDANT_LED_PAUSED_AMBER_SOLID);
	CHECK(sim_capture_event(PENDANT_CAP_EV_TAP) == PENDANT_CAP_ACT_NONE);
	CHECK(sim_capture_event(PENDANT_CAP_EV_HOLD) == PENDANT_CAP_ACT_RESUME_AMBIENT);
	CHECK(sim.cap.state == PENDANT_CAPTURE_AMBIENT_ARMED);
	CHECK(sim.led == PENDANT_LED_AMBIENT_BLUE_BREATH);
	CHECK(sim_capture_event(PENDANT_CAP_EV_AMBIENT_DISABLE) == PENDANT_CAP_ACT_STOP_AMBIENT);
	CHECK(sim.cap.state == PENDANT_CAPTURE_IDLE);
	CHECK(sim.led == PENDANT_LED_OFF);
	printf("  ambient PASS: opt-in armed visible blue > paused amber > resumed > disabled idle\n");
#else
	CHECK(act == PENDANT_CAP_ACT_NONE);
	CHECK(sim.cap.state == PENDANT_CAPTURE_IDLE);
	CHECK(sim.led == PENDANT_LED_OFF);
	printf("  ambient PASS: default feature off -> opt-in event rejected, LED remains OFF\n");
#endif
	sim_device_destroy();
}

int main(int argc, char **argv)
{
	const char *choice = "all";

	for (int i = 1; i < argc; i++) {
		if (strcmp(argv[i], "--verbose") == 0 || strcmp(argv[i], "-v") == 0) {
			verbose = true;
		} else if (strcmp(argv[i], "--scenario") == 0 && i + 1 < argc) {
			choice = argv[++i];
		} else if (argv[i][0] != '-') {
			choice = argv[i];
		}
	}
	printf("PENDANT_SIM ambient_feature=%d scenario=%s\n",
	       PENDANT_FEATURE_AMBIENT_CAPTURE, choice);
	if (strcmp(choice, "all") == 0 || strcmp(choice, "moment") == 0) {
		scenario_moment();
	}
	if (strcmp(choice, "all") == 0 || strcmp(choice, "power") == 0) {
		scenario_power();
	}
	if (strcmp(choice, "all") == 0 || strcmp(choice, "faults") == 0) {
		scenario_faults();
	}
	if (strcmp(choice, "all") == 0 || strcmp(choice, "wrap") == 0) {
		scenario_wrap_marks();
	}
	if (strcmp(choice, "all") == 0 || strcmp(choice, "powercut") == 0) {
		scenario_powercut();
	}
	if (strcmp(choice, "all") == 0 || strcmp(choice, "60min") == 0) {
		scenario_60min();
	}
	if (strcmp(choice, "all") == 0 || strcmp(choice, "ambient") == 0) {
		scenario_ambient();
	}
	if (failures != 0) {
		fprintf(stderr, "PENDANT_SIM_FAILED failures=%d\n", failures);
		return EXIT_FAILURE;
	}
	printf("PENDANT_SIM_OK scenario=%s\n", choice);
	return EXIT_SUCCESS;
}
