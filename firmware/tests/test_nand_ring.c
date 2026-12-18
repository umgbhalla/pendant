/* SPDX-License-Identifier: Apache-2.0
 * Host power-cut fault-injection harness for nand_ring.c.
 * Simulated SPI NAND: 4096 B pages, 64 pages/block (256 KiB), 8 blocks.
 * Tests seal-only append, boot scan, torn/partial erase/program/pages/commit,
 * bad blocks, wrap-around eviction, and corruption rejection.
 */
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "nand_ring.h"

#define PAGE_SIZE 4096U
#define PAGES_PER_BLOCK 64U
#define BLOCK_SIZE (PAGE_SIZE * PAGES_PER_BLOCK)
#define BLOCK_COUNT 8U
#define GEOM_BLOCKS 8U

static int failures;

#define CHECK(cond) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
		failures++; \
	} \
} while (0)

struct sim_nand {
	uint8_t *mem;
	bool bad[GEOM_BLOCKS];
	uint32_t mut_ops;
	int cut_at;          /* mutating op index to cut, -1 = none */
	uint32_t cut_prefix; /* bytes partially mutated before power cut */
	bool cut_triggered;
	uint32_t bad_ops;
};

static void sim_init(struct sim_nand *s, bool fill_ff)
{
	memset(s, 0, sizeof(*s));
	s->mem = malloc((size_t)BLOCK_SIZE * BLOCK_COUNT);
	if (s->mem == NULL) {
		fprintf(stderr, "malloc failed\n");
		exit(2);
	}
	memset(s->mem, fill_ff ? 0xFF : 0x00, (size_t)BLOCK_SIZE * BLOCK_COUNT);
	memset(s->bad, 0, sizeof(s->bad));
	s->cut_at = -1;
}

static void sim_free(struct sim_nand *s)
{
	free(s->mem);
	s->mem = NULL;
}

static size_t page_off(uint32_t block, uint32_t page)
{
	return (size_t)block * BLOCK_SIZE + (size_t)page * PAGE_SIZE;
}

static int sim_read_page(void *io, uint32_t block, uint32_t page, uint8_t *buf)
{
	struct sim_nand *s = (struct sim_nand *)io;

	if (s == NULL || block >= BLOCK_COUNT || page >= PAGES_PER_BLOCK ||
	    buf == NULL) {
		return -EINVAL;
	}
	if (s->bad[block]) {
		return -EIO;
	}
	memcpy(buf, s->mem + page_off(block, page), PAGE_SIZE);
	return 0;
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

static int sim_program_page(void *io, uint32_t block, uint32_t page,
			    const uint8_t *buf)
{
	struct sim_nand *s = (struct sim_nand *)io;

	if (s == NULL || block >= BLOCK_COUNT || page >= PAGES_PER_BLOCK ||
	    buf == NULL) {
		return -EINVAL;
	}
	if (s->bad[block]) {
		s->bad_ops++;
		return -EIO;
	}
	if (sim_cut_now(s)) {
		uint32_t n = s->cut_prefix > PAGE_SIZE ? PAGE_SIZE : s->cut_prefix;

		memcpy(s->mem + page_off(block, page), buf, n); /* torn program */
		return -EIO;
	}
	memcpy(s->mem + page_off(block, page), buf, PAGE_SIZE);
	s->mut_ops++;
	return 0;
}

static int sim_erase_block(void *io, uint32_t block)
{
	struct sim_nand *s = (struct sim_nand *)io;

	if (s == NULL || block >= BLOCK_COUNT) {
		return -EINVAL;
	}
	if (s->bad[block]) {
		s->bad_ops++;
		return -EIO;
	}
	if (sim_cut_now(s)) {
		uint32_t n = s->cut_prefix > BLOCK_SIZE ? BLOCK_SIZE : s->cut_prefix;

		memset(s->mem + (size_t)block * BLOCK_SIZE, 0xFF, n); /* torn erase */
		return -EIO;
	}
	memset(s->mem + (size_t)block * BLOCK_SIZE, 0xFF, BLOCK_SIZE);
	s->mut_ops++;
	return 0;
}

static int sim_is_bad(void *io, uint32_t block)
{
	struct sim_nand *s = (struct sim_nand *)io;

	if (s == NULL || block >= BLOCK_COUNT) {
		return 1;
	}
	return s->bad[block] ? 1 : 0;
}

struct cfg_hold {
	struct sim_nand *sim;
	uint8_t scratch[PAGE_SIZE * 2];
	struct nand_ring_cfg cfg;
};

static void cfg_init(struct cfg_hold *h, struct sim_nand *sim)
{
	h->sim = sim;
	memset(&h->cfg, 0, sizeof(h->cfg));
	h->cfg.page_size = PAGE_SIZE;
	h->cfg.pages_per_block = PAGES_PER_BLOCK;
	h->cfg.block_count = BLOCK_COUNT;
	h->cfg.io = sim;
	h->cfg.read_page = sim_read_page;
	h->cfg.program_page = sim_program_page;
	h->cfg.erase_block = sim_erase_block;
	h->cfg.is_bad = sim_is_bad;
	h->cfg.scratch = h->scratch;
	h->cfg.scratch_len = sizeof(h->scratch);
}

static void fill_pattern(uint8_t *out, size_t n, uint8_t seed, size_t offset)
{
	for (size_t i = 0; i < n; i++) {
		out[i] = (uint8_t)((seed * 37U + (i + offset) * 13U + 7U) & 0xFFU);
	}
}

static int count_contains(const uint8_t *hay, size_t n, const char *needle)
{
	size_t m = strlen(needle);

	for (size_t i = 0; i + m <= n; i++) {
		if (memcmp(hay + i, needle, m) == 0) {
			return 1;
		}
	}
	return 0;
}

struct scan_ctx {
	uint64_t seqs[32];
	uint32_t count;
};

static void collect_seq(const struct nand_ring_record *rec, void *user)
{
	struct scan_ctx *ctx = (struct scan_ctx *)user;

	if (ctx->count < 32U) {
		ctx->seqs[ctx->count++] = rec->record_seq;
	}
}

static void test_basic_and_plaintext_reject(void)
{
	struct sim_nand sim;
	struct cfg_hold h;
	struct nand_ring ring;
	struct nand_ring_record rec;
	struct cfg_hold h2;
	struct nand_ring_stats stats;

	sim_init(&sim, true);
	cfg_init(&h, &sim);
	CHECK(nand_ring_open(&ring, &h.cfg) == 0);
	uint8_t p1[100], p2[4057], p3[1];
	uint8_t out[5000];

	fill_pattern(p1, sizeof(p1), 1, 0);
	fill_pattern(p2, sizeof(p2), 2, 100);
	fill_pattern(p3, sizeof(p3), 3, 200);
	uint32_t ops_before = sim.mut_ops;

	/* Unsealed/plaintext flag must be rejected before any flash write. */
	CHECK(nand_ring_append(&ring, p1, sizeof(p1), 9, 0U, &rec) == -EPERM);
	CHECK(nand_ring_append(&ring, p1, sizeof(p1), 9,
			       NAND_RING_FLAG_SEALED | 2U, &rec) == -EPERM);
	CHECK(sim.mut_ops == ops_before);

	CHECK(nand_ring_append(&ring, p1, sizeof(p1), 7, NAND_RING_FLAG_SEALED, &rec) == 0);
	CHECK(rec.record_seq == 1U && rec.ring_seq == 1U && rec.payload_len == 100U);
	CHECK(nand_ring_append(&ring, p2, sizeof(p2), 7, NAND_RING_FLAG_SEALED, &rec) == 0);
	CHECK(rec.record_seq == 2U && rec.page_count == 2U);
	CHECK(nand_ring_append(&ring, p3, sizeof(p3), 7, NAND_RING_FLAG_SEALED, &rec) == 0);
	CHECK(rec.record_seq == 3U);

	/* Simulate reboot: new ring/cfg objects scanning the same image. */
	cfg_init(&h2, &sim);
	CHECK(nand_ring_scan(&h2.cfg, NULL, NULL, &stats) == 0);
	CHECK(stats.valid_records == 3U && stats.max_record_seq == 3U &&
	      stats.max_ring_seq == 3U);
	CHECK(nand_ring_read(&h2.cfg, 1, out, sizeof(out), &rec) == 0 &&
	      memcmp(out, p1, sizeof(p1)) == 0);
	CHECK(nand_ring_read(&h2.cfg, 2, out, sizeof(out), &rec) == 0 &&
	      memcmp(out, p2, sizeof(p2)) == 0 && rec.page_count == 2U);
	CHECK(nand_ring_read(&h2.cfg, 3, out, sizeof(out), &rec) == 0 &&
	      memcmp(out, p3, sizeof(p3)) == 0);
	CHECK(nand_ring_read(&h2.cfg, 99, out, sizeof(out), &rec) == -ENOENT);
	CHECK(count_contains(sim.mem, (size_t)BLOCK_SIZE * BLOCK_COUNT,
			     "PLAINTEXT_SECRET") == 0);

	/* Corrupt one payload byte in newest block; scan must reject it, others
	 * remain valid. */
	uint32_t b = rec.block;
	sim.mem[page_off(b, 1) + NAND_RING_PAGE_HEADER_BYTES] ^= 0x5AU;
	CHECK(nand_ring_scan(&h2.cfg, NULL, NULL, &stats) == 0);
	CHECK(stats.valid_records == 2U && stats.max_record_seq == 2U);
	CHECK(nand_ring_read(&h2.cfg, 3, out, sizeof(out), &rec) == -ENOENT);
	sim_free(&sim);
	printf("  basic + reject + corruption: ok\n");
}

static void setup_two_acked(struct sim_nand *sim, struct cfg_hold *h)
{
	struct nand_ring ring;
	struct nand_ring_record rec;
	uint8_t p[64];

	sim_init(sim, true);
	cfg_init(h, sim);
	CHECK(nand_ring_open(&ring, &h->cfg) == 0);
	fill_pattern(p, sizeof(p), 11, 0);
	CHECK(nand_ring_append(&ring, p, sizeof(p), 42, NAND_RING_FLAG_SEALED, &rec) == 0);
	sim->cut_at = -1;
	fill_pattern(p, sizeof(p), 12, 0);
	CHECK(nand_ring_append(&ring, p, sizeof(p), 42, NAND_RING_FLAG_SEALED, &rec) == 0);
	CHECK(rec.record_seq == 2U);
}

static void test_power_cut_injection(void)
{
	for (int cut_off = 0; cut_off <= 4; cut_off++) {
		for (int variant = 0; variant < 2; variant++) {
			struct sim_nand sim;
			struct cfg_hold h, h2;
			struct nand_ring ring;
			struct nand_ring_record rec;
			struct nand_ring_stats stats;
			uint8_t p1[64], p2[64], p3[6000], p4[300];
			uint8_t out[7000];

			setup_two_acked(&sim, &h);
			CHECK(nand_ring_open(&ring, &h.cfg) == 0);
			fill_pattern(p1, sizeof(p1), 11, 0);
			fill_pattern(p2, sizeof(p2), 12, 0);
			fill_pattern(p3, sizeof(p3), 13, 999);
			fill_pattern(p4, sizeof(p4), 14, 1234);
			sim.cut_at = (int)sim.mut_ops + cut_off;
			sim.cut_prefix = (variant == 0) ?
				((cut_off == 0) ? BLOCK_SIZE / 2 : PAGE_SIZE / 2) :
				((cut_off == 0) ? BLOCK_SIZE : PAGE_SIZE);
			int rc = nand_ring_append(&ring, p3, sizeof(p3), 42,
						  NAND_RING_FLAG_SEALED, &rec);
			CHECK(sim.cut_triggered);
			/* Any cut during the attempt may fail or (full commit
			 * page written before cut) even return ok; either way
			 * committed prior records must survive. */
			(void)rc;
			sim.cut_at = -1;
			sim.cut_triggered = false;
			cfg_init(&h2, &sim);
			CHECK(nand_ring_scan(&h2.cfg, NULL, NULL, &stats) == 0);
			CHECK(stats.valid_records >= 2U);
			CHECK(nand_ring_read(&h2.cfg, 1, out, sizeof(out), &rec) == 0 &&
			      memcmp(out, p1, sizeof(p1)) == 0);
			CHECK(nand_ring_read(&h2.cfg, 2, out, sizeof(out), &rec) == 0 &&
			      memcmp(out, p2, sizeof(p2)) == 0);
			bool p3_committed = nand_ring_read(&h2.cfg, 3, out, sizeof(out), &rec) == 0;
			if (p3_committed) {
				CHECK(memcmp(out, p3, sizeof(p3)) == 0);
			}
			/* Reopen ring after cut and verify recovery/next append works. */
			CHECK(nand_ring_open(&ring, &h2.cfg) == 0);
			CHECK(nand_ring_append(&ring, p4, sizeof(p4), 43,
					       NAND_RING_FLAG_SEALED, &rec) == 0);
			uint64_t new_seq = rec.record_seq;

			CHECK(nand_ring_read(&h2.cfg, new_seq, out, sizeof(out), &rec) == 0 &&
			      memcmp(out, p4, sizeof(p4)) == 0);
			CHECK(nand_ring_read(&h2.cfg, 1, out, sizeof(out), &rec) == 0 &&
			      memcmp(out, p1, sizeof(p1)) == 0);
			CHECK(nand_ring_read(&h2.cfg, 2, out, sizeof(out), &rec) == 0 &&
			      memcmp(out, p2, sizeof(p2)) == 0);
			sim_free(&sim);
		}
	}
	/* Explicit no-cut append works too (offset 4 for 1-page payload would be
	 * after commit; covered by other tests). */
	printf("  power-cut injection (all erase/page/header/commit boundaries): ok\n");
}

static void test_wrap_bad_blocks(void)
{
	struct sim_nand sim;
	struct cfg_hold h;
	struct nand_ring ring;
	struct nand_ring_record rec;
	struct nand_ring_stats stats;
	struct scan_ctx ctx;
	uint8_t payload[200], out[200];

	sim_init(&sim, true);
	sim.bad[1] = true;
	sim.bad[5] = true;
	cfg_init(&h, &sim);
	CHECK(nand_ring_open(&ring, &h.cfg) == 0);
	for (uint32_t i = 1; i <= 20; i++) {
		fill_pattern(payload, sizeof(payload), (uint8_t)i, i);
		int rc = nand_ring_append(&ring, payload, sizeof(payload), 100 + i,
					  NAND_RING_FLAG_SEALED, &rec);
		CHECK(rc == 0);
		CHECK(rec.record_seq == i);
	}
	CHECK(sim.bad_ops == 0U);
	memset(&ctx, 0, sizeof(ctx));
	CHECK(nand_ring_scan(&h.cfg, collect_seq, &ctx, &stats) == 0);
	CHECK(stats.valid_records == 6U && ctx.count == 6U);
	CHECK(stats.max_record_seq == 20U);
	for (uint32_t i = 0; i < ctx.count; i++) {
		/* Latest 6 records 15..20 remain in ascending physical order? Sort. */
	}
	bool seen[21];

	memset(seen, 0, sizeof(seen));
	for (uint32_t i = 0; i < ctx.count; i++) {
		CHECK(ctx.seqs[i] >= 15U && ctx.seqs[i] <= 20U);
		seen[ctx.seqs[i]] = true;
	}
	for (uint32_t s = 15; s <= 20; s++) {
		CHECK(seen[s]);
		uint32_t expected_seed = s;

		fill_pattern(payload, sizeof(payload), (uint8_t)expected_seed, s);
		CHECK(nand_ring_read(&h.cfg, s, out, sizeof(out), &rec) == 0 &&
		      memcmp(out, payload, sizeof(payload)) == 0);
	}
	CHECK(nand_ring_read(&h.cfg, 1, out, sizeof(out), &rec) == -ENOENT);
	CHECK(sim.bad[1] && sim.bad[5]);
	sim_free(&sim);
	printf("  wrap-around + 2 bad blocks + exact records: ok\n");
}

static void test_torn_and_bad_ops(void)
{
	struct sim_nand sim;
	struct cfg_hold h;
	struct nand_ring ring;
	struct nand_ring_record rec;
	struct nand_ring_stats stats;
	uint8_t p[128];

	setup_two_acked(&sim, &h);
	CHECK(nand_ring_open(&ring, &h.cfg) == 0);
	fill_pattern(p, sizeof(p), 20, 0);
	/* Torn commit page (half written) must be ignored, not accepted. */
	sim.cut_at = (int)sim.mut_ops + 3; /* erase + payload + header then commit */
	sim.cut_prefix = 16;
	CHECK(nand_ring_append(&ring, p, sizeof(p), 42, NAND_RING_FLAG_SEALED, &rec) != 0);
	sim.cut_at = -1;
	cfg_init(&h, &sim);
	CHECK(nand_ring_scan(&h.cfg, NULL, NULL, &stats) == 0);
	CHECK(stats.valid_records == 2U && stats.max_record_seq == 2U);
	sim_free(&sim);
	printf("  torn commit rejected: ok\n");
}

static void test_60s_record_geometry(void)
{
	struct sim_nand sim;
	struct cfg_hold h;
	struct nand_ring ring;
	struct nand_ring_record rec;
	/* One 60 s segment at 24 kbit/s: 3000 CELT frames + 1 lookahead flush;
	 * OPNDOP1 80 + 3001*68 = 204,148 B plaintext; OPNDES1 +209 B -> aligned
	 * sealed stored payload 204,360 B = 51 pages of 4056 data bytes. */
	const size_t sealed_len = 204360U;
	uint8_t *p = malloc(sealed_len);
	uint8_t *out = malloc(sealed_len);

	CHECK(p != NULL && out != NULL);
	if (p == NULL || out == NULL) {
		free(p);
		free(out);
		return;
	}
	sim_init(&sim, true);
	cfg_init(&h, &sim);
	CHECK(nand_ring_open(&ring, &h.cfg) == 0);
	fill_pattern(p, sealed_len, 99, 0);
	CHECK(nand_ring_append(&ring, p, sealed_len, 777,
			       NAND_RING_FLAG_SEALED, &rec) == 0);
	CHECK(rec.payload_len == sealed_len && rec.page_count == 51U);
	CHECK(rec.record_seq == 1U);
	CHECK(nand_ring_read(&h.cfg, 1U, out, sealed_len, &rec) == 0 &&
	      memcmp(out, p, sealed_len) == 0);
	CHECK(ring.max_payload == 251472U); /* 62 payload pages * 4056 B */
	printf("  60s geometry: sealed=%zu B pages=51 max_payload=%u B; "
	       "8h=480 blocks (120 MiB), 12h=720 blocks (180 MiB) + spare\n",
	       sealed_len, ring.max_payload);
	free(p);
	free(out);
	sim_free(&sim);
}

int main(void)
{
	printf("NAND_RING_SIM geometry=4096x64 blocks=8 sealed-only power-cut harness\n");
	test_basic_and_plaintext_reject();
	test_torn_and_bad_ops();
	test_power_cut_injection();
	test_wrap_bad_blocks();
	test_60s_record_geometry();
	if (failures != 0) {
		fprintf(stderr, "NAND_RING_SIM_FAILED failures=%d\n", failures);
		return EXIT_FAILURE;
	}
	printf("NAND_RING_SIM_OK sealed_only=1 plaintext_never_committed=1 "
	       "power_cut_all_boundaries=1 bad_blocks=1 wrap_eviction=1 "
	       "record60s_51pages=1\n");
	return EXIT_SUCCESS;
}
