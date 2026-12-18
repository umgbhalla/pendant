/* SPDX-License-Identifier: Apache-2.0 */
#include "nand_bounded.h"

#include <errno.h>
#include <string.h>

#define OP_READ_ID 0x9FU
#define OP_GET_FEATURE 0x0FU
#define OP_WREN 0x06U
#define OP_ERASE 0xD8U
#define OP_PROGRAM_LOAD 0x02U
#define OP_PROGRAM_EXEC 0x10U
#define OP_PAGE_READ 0x13U
#define OP_READ_CACHE 0x03U
#define FEATURE_B0 0xB0U
#define FEATURE_C0 0xC0U
#define READY_POLL_LIMIT 1000U

static void put_row(uint8_t *tx, uint32_t row, size_t off)
{
	tx[off] = (uint8_t)(row >> 16);
	tx[off + 1] = (uint8_t)(row >> 8);
	tx[off + 2] = (uint8_t)row;
}

static int op_xfer(struct nand_bounded *d, const uint8_t *tx, uint8_t *rx,
		   size_t len)
{
	return d->cfg.ops.xfer(d->cfg.ops.io, d->cfg.cs, tx, rx, len);
}

static int guard_block(struct nand_bounded *d, uint32_t block)
{
	if (d == NULL || !d->ready) {
		return -EINVAL;
	}
	if (block >= NAND_BOUNDED_BLOCKS_TOTAL ||
	    block != d->cfg.scratch_block) {
		return -EPERM;
	}
	if (d->cfg.ops.is_bad_block != NULL &&
	    d->cfg.ops.is_bad_block(d->cfg.ops.io, d->cfg.cs, block) != 0) {
		return -EIO;
	}
	return 0;
}

static int guard_page(struct nand_bounded *d, uint32_t block, uint32_t page)
{
	int rc = guard_block(d, block);

	if (rc != 0) {
		return rc;
	}
	if (page >= NAND_BOUNDED_PAGES_PER_BLOCK) {
		return -EINVAL;
	}
	return 0;
}

static int get_feature(struct nand_bounded *d, uint8_t feature, uint8_t *value)
{
	uint8_t tx[3] = { OP_GET_FEATURE, feature, 0 };
	uint8_t rx[3] = { 0 };
	int rc = op_xfer(d, tx, rx, sizeof(tx));

	if (rc != 0) {
		return rc;
	}
	*value = rx[2];
	return 0;
}

static int wait_ready(struct nand_bounded *d, uint8_t *status_out)
{
	for (uint32_t i = 0; i < READY_POLL_LIMIT; i++) {
		uint8_t status = 0xFF;
		int rc = get_feature(d, FEATURE_C0, &status);

		if (rc != 0) {
			return rc;
		}
		if ((status & 0x01U) != 0U) {
			if (d->cfg.ops.delay_us != NULL) {
				d->cfg.ops.delay_us(d->cfg.ops.io, 100U);
			}
			continue;
		}
		if ((status & 0x8EU) != 0U) {
			if (status_out != NULL) {
				*status_out = status;
			}
			return -EIO;
		}
		if (status_out != NULL) {
			*status_out = status;
		}
		return 0;
	}
	return -ETIMEDOUT;
}

static int write_enable(struct nand_bounded *d)
{
	uint8_t tx[1] = { OP_WREN };
	uint8_t rx[1] = { 0 };

	return op_xfer(d, tx, rx, sizeof(tx));
}

int nand_bounded_init(struct nand_bounded *d,
		      const struct nand_bounded_cfg *cfg)
{
	if (d == NULL || cfg == NULL || cfg->ops.xfer == NULL ||
	    (cfg->cs != 1U && cfg->cs != 3U) ||
	    cfg->scratch_block >= NAND_BOUNDED_BLOCKS_TOTAL ||
	    cfg->tx_work == NULL || cfg->rx_work == NULL ||
	    cfg->work_len < NAND_BOUNDED_WORK_BYTES ||
	    cfg->tx_work == cfg->rx_work) {
		return -EINVAL;
	}
	memset(d, 0, sizeof(*d));
	d->cfg = *cfg;
	if (cfg->ops.is_bad_block != NULL &&
	    cfg->ops.is_bad_block(cfg->ops.io, cfg->cs,
				  cfg->scratch_block) != 0) {
		return -EIO;
	}
	/* Read-only identity/config checks before any operation. */
	uint8_t id_tx[4] = { OP_READ_ID, 0, 0, 0 };
	uint8_t id_rx[4] = { 0 };
	int rc = op_xfer(d, id_tx, id_rx, sizeof(id_tx));

	if (rc != 0) {
		return rc;
	}
	if (id_rx[2] != 0x2CU || id_rx[3] != 0x35U) {
		return -ENODEV;
	}
	uint8_t config = 0;

	rc = get_feature(d, FEATURE_B0, &config);
	if (rc != 0) {
		return rc;
	}
	if (config != 0x10U) {
		return -EPERM; /* never alter feature registers in this driver */
	}
	d->ready = true;
	return 0;
}

int nand_bounded_erase_block(struct nand_bounded *d, uint32_t block)
{
	int rc = guard_block(d, block);

	if (rc != 0) {
		return rc;
	}
	rc = write_enable(d);
	if (rc != 0) {
		return rc;
	}
	uint8_t erase[4] = { OP_ERASE, 0, 0, 0 };
	uint8_t dummy[4] = { 0 };

	put_row(erase, block * NAND_BOUNDED_PAGES_PER_BLOCK, 1);
	rc = op_xfer(d, erase, dummy, sizeof(erase));
	if (rc != 0) {
		return rc;
	}
	return wait_ready(d, NULL);
}

int nand_bounded_program_page(struct nand_bounded *d, uint32_t block,
			      uint32_t page, const uint8_t *data, size_t len)
{
	int rc = guard_page(d, block, page);

	if (rc != 0) {
		return rc;
	}
	if (data == NULL || len == 0U || len > NAND_BOUNDED_RAW_BYTES) {
		return -EINVAL;
	}
	rc = write_enable(d);
	if (rc != 0) {
		return rc;
	}
	/* PROGRAM LOAD x1: opcode + 2-byte column 0 + data frame. */
	d->cfg.tx_work[0] = OP_PROGRAM_LOAD;
	d->cfg.tx_work[1] = 0;
	d->cfg.tx_work[2] = 0;
	memcpy(d->cfg.tx_work + 3, data, len);
	memset(d->cfg.rx_work, 0, 3U + len);
	rc = op_xfer(d, d->cfg.tx_work, d->cfg.rx_work, 3U + len);
	if (rc != 0) {
		return rc;
	}
	uint8_t exec[4] = { OP_PROGRAM_EXEC, 0, 0, 0 };
	uint8_t dummy[4] = { 0 };
	uint32_t row = block * NAND_BOUNDED_PAGES_PER_BLOCK + page;

	put_row(exec, row, 1);
	rc = op_xfer(d, exec, dummy, sizeof(exec));
	if (rc != 0) {
		return rc;
	}
	return wait_ready(d, NULL);
}

int nand_bounded_read_page(struct nand_bounded *d, uint32_t block,
			   uint32_t page, uint8_t out[NAND_BOUNDED_RAW_BYTES],
			   uint8_t *status_out)
{
	int rc = guard_page(d, block, page);

	if (rc != 0) {
		return rc;
	}
	if (out == NULL) {
		return -EINVAL;
	}
	uint8_t load[4] = { OP_PAGE_READ, 0, 0, 0 };
	uint8_t dummy[4] = { 0 };
	uint32_t row = block * NAND_BOUNDED_PAGES_PER_BLOCK + page;

	put_row(load, row, 1);
	rc = op_xfer(d, load, dummy, sizeof(load));
	if (rc != 0) {
		return rc;
	}
	uint8_t status = 0;

	rc = wait_ready(d, &status);
	if (rc != 0) {
		return rc;
	}
	uint8_t ecc = (status >> 4) & 7U;

	if (ecc == 2U || ecc == 4U || ecc == 6U || ecc == 7U) {
		if (status_out != NULL) {
			*status_out = status;
		}
		return -EIO;
	}
	const size_t len = 4U + NAND_BOUNDED_RAW_BYTES;

	memset(d->cfg.tx_work, 0, len);
	memset(d->cfg.rx_work, 0, len);
	d->cfg.tx_work[0] = OP_READ_CACHE;
	rc = op_xfer(d, d->cfg.tx_work, d->cfg.rx_work, len);
	if (rc != 0) {
		return rc;
	}
	memcpy(out, d->cfg.rx_work + 4U, NAND_BOUNDED_RAW_BYTES);
	if (status_out != NULL) {
		*status_out = status;
	}
	return 0;
}
