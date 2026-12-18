/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PENDANT_MICAUDIO_OPUS_H
#define PENDANT_MICAUDIO_OPUS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <zephyr/kernel.h>

struct micaudio_opus_segment_info {
	uint32_t frames;
	uint32_t packets;
	uint32_t samples;
	uint32_t payload_len;
	uint32_t payload_crc32;
	uint32_t lookahead;
	uint32_t codec_profile;
	uint32_t nonzero;
	uint32_t saturated;
	int16_t vmin;
	int16_t vmax;
	uint32_t hash;
	uint64_t enc_cycles_total;
	uint64_t enc_cycles_max;
	uint64_t created_uptime_ms;
	int err;
	int cleanup_err;
	int codec_rc;
	bool power_off;
	bool faulted;
};

/* Capture live PDM audio, encode CELT Opus frames + one lookahead flush packet,
 * and build an OPNDOP1 plaintext segment in payload[0..capacity).
 * Must only be called while no other Opus worker job is active. */
int micaudio_opus_capture_segment(
	uint32_t duration_ms, uint8_t *payload, size_t capacity,
	struct micaudio_opus_segment_info *info);

struct micaudio_opus_stream_packet {
	uint8_t packet[60];
	uint32_t index;
	uint32_t reserved;
	uint64_t ts_ms;
};

struct micaudio_opus_stream_info {
	uint32_t frames;
	uint32_t samples;
	uint32_t lookahead;
	uint32_t codec_profile;
	uint64_t enc_cycles_total;
	uint64_t enc_cycles_max;
	int err;
	int cleanup_err;
	int codec_rc;
	bool power_off;
	bool faulted;
};

struct micaudio_opus_session_info {
	uint32_t segments;
	uint32_t frames;
	uint64_t enc_cycles_total;
	uint64_t enc_cycles_max;
	uint32_t boundary_ms_max;
	uint32_t boundary_count;
	uint32_t wall_ms;
	uint32_t capture_start_uptime_ms;
	uint32_t first_frame_uptime_ms;
	uint32_t last_frame_uptime_ms;
	uint32_t capture_end_uptime_ms;
	uint32_t gap_count;
	uint32_t gap_ms_total;
	uint32_t gap_ms_max;
	int err;
	int cleanup_err;
	int codec_rc;
	bool power_off;
	bool faulted;
};

/* Called from the Opus worker for each completed OPNDOP1 v1 segment (2 s
 * nominal or final partial on stop). Callback must copy/own payload; it must
 * not block for a full segment. Returning nonzero aborts the session. */
typedef int (*micaudio_opus_segment_cb)(
	void *user, const struct micaudio_opus_segment_info *info,
	const uint8_t *payload, size_t len);

/* Continuous gap-free session: PDM/encoder stay active across 2 s segment
 * boundaries; stop flag ends input, final partial segment is flushed/delivered
 * (if clean), then existing stop/scrub/rail cleanup runs once. */
int micaudio_opus_session_start(const volatile bool *stop,
				micaudio_opus_segment_cb cb, void *user);
bool micaudio_opus_session_done(void);
int micaudio_opus_session_join(struct micaudio_opus_session_info *info);

/* Start an async CELT capture/encode job that posts each encoded 60-byte packet
 * to queue as struct micaudio_opus_stream_packet. Consumer must drain while the
 * worker runs, then call micaudio_opus_stream_finish() to join. */
int micaudio_opus_stream_start(uint32_t duration_ms, struct k_msgq *queue);
bool micaudio_opus_stream_done(void);
int micaudio_opus_stream_finish(struct micaudio_opus_stream_info *info);

#endif /* PENDANT_MICAUDIO_OPUS_H */
