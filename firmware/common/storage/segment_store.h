/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PENDANT_SEGMENT_STORE_H
#define PENDANT_SEGMENT_STORE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SEGMENT_SLOT_BYTES      8192U
#define SEGMENT_HEADER_BYTES    64U
#define SEGMENT_MAX_PAYLOAD     (SEGMENT_SLOT_BYTES - SEGMENT_HEADER_BYTES)
#define SEGMENT_SLOT_COUNT      5U
#define SEGMENT_FORMAT_VERSION  1U
#define SEGMENT_FLAG_PLAINTEXT  1U
#define SEGMENT_FLAG_ENCRYPTED  2U

struct segment_store_meta {
	uint32_t seq;
	uint32_t flags;
	uint32_t payload_len;
	uint32_t captured_frames;
	uint32_t packet_count;
	uint32_t captured_samples;
	uint32_t codec_profile;
	uint32_t lookahead;
	uint32_t payload_crc32;
	uint64_t created_uptime_ms;
};

struct segment_store_receipt {
	uint32_t seq;
	uint32_t slot;
	uint32_t flash_offset;
	uint32_t payload_len;
	uint32_t payload_crc32;
	uint32_t header_crc32;
	bool verified;
};

struct segment_store_summary {
	uint32_t valid_count;
	uint32_t max_seq;
	uint32_t slot_count;
};

typedef void (*segment_store_list_cb)(const struct segment_store_receipt *r,
				      const struct segment_store_meta *m,
				      bool crc_ok, void *user);

uint8_t *segment_store_scratch(void);

int segment_store_init(void);
int segment_store_append(const uint8_t *payload, size_t len,
			 const struct segment_store_meta *meta,
			 struct segment_store_receipt *out);
int segment_store_list(segment_store_list_cb cb, void *user,
		       struct segment_store_summary *summary);
int segment_store_read(uint32_t seq, uint8_t *payload, size_t cap,
		       struct segment_store_meta *meta,
		       struct segment_store_receipt *receipt, bool *crc_ok);

#endif /* PENDANT_SEGMENT_STORE_H */
