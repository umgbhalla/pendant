/* SPDX-License-Identifier: Apache-2.0
 * Host-testable log-structured sealed-record ring for external SPI NAND.
 *
 * Geometry: erase block = pages_per_block × page_size; one sealed record per
 * block. Block page 0 = metadata header, payload pages 1..N, last page = commit
 * record (written last after payload/header readback verification). Boot scan
 * accepts a block only when header+commit match and every payload page CRC and
 * total payload CRC verify; partial/torn blocks are ignored and reusable.
 * Only sealed objects may be appended (flags == NAND_RING_FLAG_SEALED).
 * All flash I/O goes through callbacks; caller supplies >= 2*page_size scratch.
 */
#ifndef PENDANT_NAND_RING_H
#define PENDANT_NAND_RING_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NAND_RING_FLAG_SEALED 1U
#define NAND_RING_PAGE_HEADER_BYTES 40U
#define NAND_RING_META_BYTES 64U

struct nand_ring_cfg {
	uint32_t page_size;
	uint32_t pages_per_block;
	uint32_t block_count;
	void *io;
	int (*read_page)(void *io, uint32_t block, uint32_t page, uint8_t *buf);
	int (*program_page)(void *io, uint32_t block, uint32_t page, const uint8_t *buf);
	int (*erase_block)(void *io, uint32_t block);
	int (*is_bad)(void *io, uint32_t block);
	uint8_t *scratch; /* at least 2 * page_size bytes, caller-owned */
	size_t scratch_len;
};

struct nand_ring_record {
	uint32_t block;
	uint64_t record_seq;
	uint64_t ring_seq;
	uint64_t session_id;
	uint32_t payload_len;
	uint32_t payload_crc;
	uint32_t page_count;
	uint32_t flags;
};

struct nand_ring_stats {
	uint32_t good_blocks;
	uint32_t bad_blocks;
	uint32_t valid_records;
	uint64_t max_record_seq;
	uint64_t max_ring_seq;
};

struct nand_ring {
	struct nand_ring_cfg cfg;
	uint64_t max_record_seq;
	uint64_t max_ring_seq;
	uint32_t max_payload;
	bool ready;
};

typedef void (*nand_ring_scan_cb)(const struct nand_ring_record *rec, void *user);

int nand_ring_open(struct nand_ring *r, const struct nand_ring_cfg *cfg);
int nand_ring_scan(const struct nand_ring_cfg *cfg, nand_ring_scan_cb cb,
		   void *user, struct nand_ring_stats *stats);
int nand_ring_append(struct nand_ring *r, const uint8_t *sealed_payload,
		     size_t len, uint64_t session_id, uint32_t flags,
		     struct nand_ring_record *out);
int nand_ring_read(const struct nand_ring_cfg *cfg, uint64_t record_seq,
		   uint8_t *out, size_t cap, struct nand_ring_record *rec_out);

#endif /* PENDANT_NAND_RING_H */
