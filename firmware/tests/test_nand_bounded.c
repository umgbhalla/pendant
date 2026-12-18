/* SPDX-License-Identifier: Apache-2.0
 * Host mock test for bounded single-block raw NAND driver.
 * Verifies hard scratch-block guards reject before any SPI transfer, exact
 * command sequences (no SET FEATURE/RESET/forbidden opcode), erase→verify FF→
 * program→readback→erase, status/ECC failure paths and timeout handling.
 */
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nand_bounded.h"

#define SCRATCH_BLOCK 123U
#define MOCK_PAGES 64U
#define MOCK_RAW 4352U

static int failures;

#define CHECK(cond) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
		failures++; \
	} \
} while (0)

struct mock {
	uint8_t array[MOCK_PAGES][MOCK_RAW];
	uint8_t cache[MOCK_RAW];
	uint8_t load[MOCK_RAW];
	size_t load_len;
	bool wren;
	bool loaded;
	bool forbidden;
	bool fail_erase;
	bool fail_program;
	bool stuck_busy;
	bool ecc_uncorrectable;
	uint8_t status_after;
	uint32_t xfer_calls;
	uint32_t erases;
	uint32_t programs;
	uint32_t out_of_range_attempts;
	uint32_t delay_us_total;
	bool bad_block;
	uint8_t expected_cs;
	uint8_t id2, id3;
	uint8_t config_b0;
};

static int mock_xfer(void *io, uint8_t cs, const uint8_t *tx, uint8_t *rx,
		     size_t len)
{
	struct mock *m = (struct mock *)io;

	m->xfer_calls++;
	if (cs != m->expected_cs || tx == NULL || len == 0U) {
		m->forbidden = true;
		--m->xfer_calls; /* invalid transfer did not run */
		return -EIO;
	}
	if (rx != NULL) {
		memset(rx, 0, len);
	}
	switch (tx[0]) {
	case 0x9F: /* READ ID (1 dummy + 2 id bytes in rx[2..3]) */
		if (len != 4U || rx == NULL) {
			m->forbidden = true;
			return -EINVAL;
		}
		rx[2] = m->id2;
		rx[3] = m->id3;
		return 0;
	case 0x0F: /* GET FEATURE */
		if (len != 3U || rx == NULL) {
			m->forbidden = true;
			return -EINVAL;
		}
		if (tx[1] == 0xB0U) {
			rx[2] = m->config_b0;
			return 0;
		}
		if (tx[1] == 0xC0U) {
			uint8_t status = 0;

			if (m->stuck_busy) {
				status = 0x01U;
			} else {
				status = m->status_after;
			}
			if (m->ecc_uncorrectable && status == 0U) {
				status = 0x20U; /* ECCS=2 */
			}
			rx[2] = status;
			return 0;
		}
		m->forbidden = true;
		return -EINVAL;
	case 0x06: /* WREN */
		if (len != 1U) {
			m->forbidden = true;
			return -EINVAL;
		}
		m->wren = true;
		m->status_after = 0;
		return 0;
	case 0xD8: { /* BLOCK ERASE */
		if (len != 4U || !m->wren) {
			m->forbidden = true;
			return -EINVAL;
		}
		uint32_t row = ((uint32_t)tx[1] << 16) | ((uint32_t)tx[2] << 8) | tx[3];
		uint32_t block = row / 64U;

		if (row % 64U != 0U || block != SCRATCH_BLOCK) {
			m->out_of_range_attempts++;
			m->wren = false;
			return -EPERM;
		}
		m->wren = false;
		if (m->fail_erase) {
			m->status_after = 0x04U; /* E_FAIL */
			return 0;
		}
		memset(m->array, 0xFF, sizeof(m->array));
		m->erases++;
		return 0;
	}
	case 0x02: /* PROGRAM LOAD */
		if (!m->wren || rx == NULL || len < 4U) {
			m->forbidden = true;
			return -EINVAL;
		}
		if (tx[1] != 0U || tx[2] != 0U || len - 3U > MOCK_RAW) {
			m->forbidden = true;
			return -EINVAL;
		}
		m->load_len = len - 3U;
		memcpy(m->load, tx + 3, m->load_len);
		m->loaded = true;
		return 0;
	case 0x10: { /* PROGRAM EXECUTE */
		if (len != 4U || !m->wren || !m->loaded) {
			m->forbidden = true;
			return -EINVAL;
		}
		uint32_t row = ((uint32_t)tx[1] << 16) | ((uint32_t)tx[2] << 8) | tx[3];
		uint32_t block = row / 64U;
		uint32_t page = row % 64U;

		if (block != SCRATCH_BLOCK || page >= MOCK_PAGES) {
			m->out_of_range_attempts++;
			m->wren = false;
			return -EPERM;
		}
		m->wren = false;
		m->loaded = false;
		if (m->fail_program) {
			m->status_after = 0x04U;
			return 0;
		}
		memset(m->array[page], 0xFF, MOCK_RAW);
		memcpy(m->array[page], m->load, m->load_len);
		m->programs++;
		return 0;
	}
	case 0x13: { /* PAGE READ */
		if (len != 4U) {
			m->forbidden = true;
			return -EINVAL;
		}
		uint32_t row = ((uint32_t)tx[1] << 16) | ((uint32_t)tx[2] << 8) | tx[3];
		uint32_t block = row / 64U;
		uint32_t page = row % 64U;

		if (block != SCRATCH_BLOCK || page >= MOCK_PAGES) {
			m->out_of_range_attempts++;
			return -EPERM;
		}
		memcpy(m->cache, m->array[page], MOCK_RAW);
		return 0;
	}
	case 0x03: /* READ FROM CACHE column 0 */
		if (len != 4U + MOCK_RAW || rx == NULL) {
			m->forbidden = true;
			return -EINVAL;
		}
		memset(rx, 0, len);
		memcpy(rx + 4, m->cache, MOCK_RAW);
		return 0;
	default:
		/* Includes 0x1F SET FEATURE, 0xFF RESET, 0x04 WRDI, etc. */
		m->forbidden = true;
		return -EPERM;
	}
}

static void mock_delay(void *io, uint32_t us)
{
	struct mock *m = (struct mock *)io;

	m->delay_us_total += us;
}

static int mock_is_bad(void *io, uint8_t cs, uint32_t block)
{
	struct mock *m = (struct mock *)io;

	(void)cs;
	(void)block;
	return m->bad_block ? 1 : 0;
}

static void mock_init(struct mock *m)
{
	memset(m, 0, sizeof(*m));
	memset(m->array, 0xFF, sizeof(m->array));
	m->id2 = 0x2CU;
	m->id3 = 0x35U;
	m->config_b0 = 0x10U;
	m->expected_cs = 1U;
}

static void cfg_init(struct nand_bounded_cfg *c, struct mock *m,
		     uint8_t txw[4359], uint8_t rxw[4359])
{
	memset(c, 0, sizeof(*c));
	c->ops.io = m;
	c->ops.xfer = mock_xfer;
	c->ops.delay_us = mock_delay;
	c->ops.is_bad_block = mock_is_bad;
	c->cs = 1U;
	c->scratch_block = SCRATCH_BLOCK;
	c->tx_work = txw;
	c->rx_work = rxw;
	c->work_len = 4359U;
}

static void test_init_guards(void)
{
	struct mock m;
	struct nand_bounded_cfg c;
	struct nand_bounded d;
	uint8_t txw[4359], rxw[4359];
	uint8_t out[MOCK_RAW];

	mock_init(&m);
	cfg_init(&c, &m, txw, rxw);
	/* Invalid cs (only verified CS1/CS3 allowed). */
	c.cs = 2U;
	CHECK(nand_bounded_init(&d, &c) == -EINVAL);
	c.cs = 0U;
	CHECK(nand_bounded_init(&d, &c) == -EINVAL);
	/* Invalid scratch block. */
	c.cs = 1U;
	c.scratch_block = 2048U;
	CHECK(nand_bounded_init(&d, &c) == -EINVAL);
	c.scratch_block = 122U;
	CHECK(nand_bounded_init(&d, &c) == 0);
	/* Wrong die ID / config must fail with no writes. */
	struct mock m2;

	mock_init(&m2);
	m2.id3 = 0x31U;
	struct nand_bounded_cfg c2;

	cfg_init(&c2, &m2, txw, rxw);
	CHECK(nand_bounded_init(&d, &c2) == -ENODEV);
	struct mock m3;

	mock_init(&m3);
	m3.config_b0 = 0x11U;
	cfg_init(&c2, &m3, txw, rxw);
	CHECK(nand_bounded_init(&d, &c2) == -EPERM);
	struct mock m4;

	mock_init(&m4);
	m4.bad_block = true;
	cfg_init(&c2, &m4, txw, rxw);
	CHECK(nand_bounded_init(&d, &c2) == -EIO);
	/* Invalid scratch buffers. */
	cfg_init(&c2, &m, txw, rxw);
	c2.work_len = NAND_BOUNDED_WORK_BYTES - 1U;
	CHECK(nand_bounded_init(&d, &c2) == -EINVAL);
	c2.work_len = 4359U;
	c2.cs = 3U;
	m.expected_cs = 3U;
	CHECK(nand_bounded_init(&d, &c2) == 0);
	/* Unready driver rejects before xfer. */
	struct nand_bounded unready = { 0 };

	uint32_t before = m.xfer_calls;
	CHECK(nand_bounded_erase_block(&unready, SCRATCH_BLOCK) == -EINVAL);
	CHECK(nand_bounded_read_page(&unready, SCRATCH_BLOCK, 0, out, NULL) == -EINVAL);
	CHECK(m.xfer_calls == before);
	CHECK(!m.forbidden && m.out_of_range_attempts == 0);
	printf("  init/identity/config/buffer guards + bad block: ok\n");
}

static void test_range_guards_and_single_block(void)
{
	struct mock m;
	struct nand_bounded_cfg c;
	struct nand_bounded d;
	uint8_t txw[4359], rxw[4359];
	uint8_t data[MOCK_RAW], out[MOCK_RAW];

	mock_init(&m);
	cfg_init(&c, &m, txw, rxw);
	CHECK(nand_bounded_init(&d, &c) == 0);
	CHECK(!m.forbidden);

	/* All rejected calls must perform ZERO SPI transfers. */
	uint32_t calls = m.xfer_calls;

	CHECK(nand_bounded_erase_block(&d, SCRATCH_BLOCK + 1) == -EPERM);
	CHECK(nand_bounded_erase_block(&d, SCRATCH_BLOCK - 1) == -EPERM);
	CHECK(nand_bounded_erase_block(&d, 0) == -EPERM);
	CHECK(nand_bounded_erase_block(&d, 2047) == -EPERM);
	uint8_t small[4] = { 1, 2, 3, 4 };

	CHECK(nand_bounded_program_page(&d, SCRATCH_BLOCK + 1, 0, small, 4) == -EPERM);
	CHECK(nand_bounded_program_page(&d, SCRATCH_BLOCK, 64, small, 4) == -EINVAL);
	CHECK(nand_bounded_program_page(&d, SCRATCH_BLOCK, 0, NULL, 4) == -EINVAL);
	CHECK(nand_bounded_program_page(&d, SCRATCH_BLOCK, 0, small, 0) == -EINVAL);
	CHECK(nand_bounded_program_page(&d, SCRATCH_BLOCK, 0, data, MOCK_RAW + 1) == -EINVAL);
	CHECK(nand_bounded_read_page(&d, SCRATCH_BLOCK + 1, 0, out, NULL) == -EPERM);
	CHECK(nand_bounded_read_page(&d, SCRATCH_BLOCK, 64, out, NULL) == -EINVAL);
	CHECK(nand_bounded_read_page(&d, SCRATCH_BLOCK, 0, NULL, NULL) == -EINVAL);
	CHECK(m.xfer_calls == calls);
	CHECK(!m.forbidden && m.out_of_range_attempts == 0);

	/* Erase scratch block -> every page reads all 0xFF. */
	CHECK(nand_bounded_erase_block(&d, SCRATCH_BLOCK) == 0);
	CHECK(m.erases == 1U);
	uint8_t status = 0xFF;

	CHECK(nand_bounded_read_page(&d, SCRATCH_BLOCK, 0, out, &status) == 0);
	CHECK(status == 0U);
	for (size_t i = 0; i < MOCK_RAW; i++) {
		CHECK(out[i] == 0xFFU);
	}

	/* Program full raw page at page 7 and partial 100 B page at page 63. */
	for (size_t i = 0; i < MOCK_RAW; i++) {
		data[i] = (uint8_t)((i * 37U + 11U) & 0xFFU);
	}
	CHECK(nand_bounded_program_page(&d, SCRATCH_BLOCK, 7, data, MOCK_RAW) == 0);
	CHECK(m.programs == 1U);
	CHECK(nand_bounded_read_page(&d, SCRATCH_BLOCK, 7, out, &status) == 0);
	CHECK(status == 0U && memcmp(out, data, MOCK_RAW) == 0);
	uint8_t partial[100];

	for (size_t i = 0; i < sizeof(partial); i++) {
		partial[i] = (uint8_t)(0xA0U + i);
	}
	CHECK(nand_bounded_program_page(&d, SCRATCH_BLOCK, 63, partial, sizeof(partial)) == 0);
	CHECK(nand_bounded_read_page(&d, SCRATCH_BLOCK, 63, out, &status) == 0);
	CHECK(memcmp(out, partial, sizeof(partial)) == 0);
	for (size_t i = sizeof(partial); i < MOCK_RAW; i++) {
		CHECK(out[i] == 0xFFU);
	}

	/* Erase again -> all programmed bytes gone. */
	CHECK(nand_bounded_erase_block(&d, SCRATCH_BLOCK) == 0);
	CHECK(m.erases == 2U);
	CHECK(nand_bounded_read_page(&d, SCRATCH_BLOCK, 7, out, &status) == 0);
	for (size_t i = 0; i < MOCK_RAW; i++) {
		CHECK(out[i] == 0xFFU);
	}

	/* Failure status paths: erase/program E_FAIL must return -EIO. */
	m.fail_erase = true;
	CHECK(nand_bounded_erase_block(&d, SCRATCH_BLOCK) == -EIO);
	CHECK(m.xfer_calls > calls && !m.forbidden);
	m.fail_erase = false;
	m.fail_program = true;
	CHECK(nand_bounded_program_page(&d, SCRATCH_BLOCK, 1, small, sizeof(small)) == -EIO);
	m.fail_program = false;

	/* ECC uncorrectable status and stuck-busy timeout. */
	m.ecc_uncorrectable = true;
	CHECK(nand_bounded_read_page(&d, SCRATCH_BLOCK, 0, out, NULL) == -EIO);
	m.ecc_uncorrectable = false;
	m.stuck_busy = true;
	CHECK(nand_bounded_erase_block(&d, SCRATCH_BLOCK) == -ETIMEDOUT);
	CHECK(m.delay_us_total > 0U);
	m.stuck_busy = false;

	CHECK(!m.forbidden);
	CHECK(m.out_of_range_attempts == 0U);
	printf("  range guards + erase/program/readback/erase + fail/ecc/timeout: ok\n");
}

int main(void)
{
	printf("NAND_BOUNDED_SIM scratch_block=%u pages=%u raw=%u\n",
	       SCRATCH_BLOCK, MOCK_PAGES, MOCK_RAW);
	test_init_guards();
	test_range_guards_and_single_block();
	if (failures != 0) {
		fprintf(stderr, "NAND_BOUNDED_SIM_FAILED failures=%d\n", failures);
		return EXIT_FAILURE;
	}
	printf("NAND_BOUNDED_SIM_OK hard_single_block_guard=1 no_feature_write=1 "
	       "no_forbidden_opcodes=1 erase_program_readback=1 fail_ecc_timeout=1\n");
	return EXIT_SUCCESS;
}
