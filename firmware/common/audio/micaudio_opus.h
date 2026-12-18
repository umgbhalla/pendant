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

/* Start an async CELT capture/encode job that posts each encoded 60-byte packet
 * to queue as struct micaudio_opus_stream_packet. Consumer must drain while the
 * worker runs, then call micaudio_opus_stream_finish() to join. */
int micaudio_opus_stream_start(uint32_t duration_ms, struct k_msgq *queue);
bool micaudio_opus_stream_done(void);
int micaudio_opus_stream_finish(struct micaudio_opus_stream_info *info);

#endif /* PENDANT_MICAUDIO_OPUS_H */
