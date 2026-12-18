/* SPDX-License-Identifier: Apache-2.0
 * Bounded single-block raw SPI NAND driver (host-testable command backend).
 *
 * Hard guard: every page/block operation must target exactly one configured
 * scratch block on a verified Micron 2C35 die (CS1/P1.15 or CS3/P1.12).
 * Out-of-range blocks/pages/lengths are rejected BEFORE any SPI transfer.
 * No SET FEATURE/RESET/generic write/erase command is issued; only:
 * READ ID 0x9F, GET FEATURE 0x0F (reads), WREN 0x06, BLOCK ERASE 0xD8,
 * PROGRAM LOAD 0x02, PROGRAM EXECUTE 0x10, PAGE READ 0x13, READ FROM CACHE 0x03.
 * Not integrated into a shell/device write path yet; host-tested first.
 */
#ifndef PENDANT_NAND_BOUNDED_H
#define PENDANT_NAND_BOUNDED_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NAND_BOUNDED_PAGES_PER_BLOCK 64U
#define NAND_BOUNDED_BLOCKS_TOTAL 2048U
#define NAND_BOUNDED_MAIN_BYTES 4096U
#define NAND_BOUNDED_SPARE_BYTES 256U
#define NAND_BOUNDED_RAW_BYTES 4352U
#define NAND_BOUNDED_WORK_BYTES 4356U /* 4 header + 4352 raw */
#define NAND_BOUNDED_CMD_BYTES 4359U  /* max 3 program header + 4352 data */

struct nand_bounded_ops {
	void *io;
	/* One SPI frame (CS low for len bytes then high). rx may equal/alias tx
	 * only for full-duplex callers; driver uses separate buffers. */
	int (*xfer)(void *io, uint8_t cs, const uint8_t *tx, uint8_t *rx,
		    size_t len);
	void (*delay_us)(void *io, uint32_t us);
	/* Optional factory bad-block check (NULL = assume good). */
	int (*is_bad_block)(void *io, uint8_t cs, uint32_t block);
};

struct nand_bounded_cfg {
	struct nand_bounded_ops ops;
	uint8_t cs;               /* only 1 (P1.15) or 3 (P1.12) verified dies */
	uint32_t scratch_block;   /* 0..2047; every op must match exactly */
	uint8_t *tx_work;         /* >= NAND_BOUNDED_WORK_BYTES */
	uint8_t *rx_work;         /* >= NAND_BOUNDED_WORK_BYTES */
	size_t work_len;
};

struct nand_bounded {
	struct nand_bounded_cfg cfg;
	bool ready;
};

int nand_bounded_init(struct nand_bounded *d,
		      const struct nand_bounded_cfg *cfg);
int nand_bounded_erase_block(struct nand_bounded *d, uint32_t block);
int nand_bounded_program_page(struct nand_bounded *d, uint32_t block,
			      uint32_t page, const uint8_t *data, size_t len);
int nand_bounded_read_page(struct nand_bounded *d, uint32_t block,
			   uint32_t page, uint8_t out[NAND_BOUNDED_RAW_BYTES],
			   uint8_t *status_out);

#endif /* PENDANT_NAND_BOUNDED_H */
