/* SPDX-License-Identifier: Apache-2.0 */
#include "nand_ring.h"

#include <errno.h>
#include <string.h>

static const uint8_t k_magic_header[8] = { 'P', 'N', 'R', 'I', 'N', 'G', '0', '1' };
static const uint8_t k_magic_commit[8] = { 'P', 'N', 'R', 'C', 'M', 'T', '0', '1' };
static const uint8_t k_magic_page[8] = { 'P', 'N', 'P', 'A', 'G', 'E', '0', '1' };

struct block_meta {
	uint64_t record_seq;
	uint64_t ring_seq;
	uint64_t session_id;
	uint32_t payload_len;
	uint32_t payload_crc;
	uint32_t page_count;
	uint32_t flags;
};

static void put16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
	for (uint32_t i = 0; i < 4; i++) {
		p[i] = (uint8_t)(v >> (i * 8U));
	}
}

static void put64(uint8_t *p, uint64_t v)
{
	for (uint32_t i = 0; i < 8; i++) {
		p[i] = (uint8_t)(v >> (i * 8U));
	}
}

static uint16_t get16(const uint8_t *p)
{
	return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static uint32_t get32(const uint8_t *p)
{
	uint32_t v = 0;

	for (uint32_t i = 0; i < 4; i++) {
		v |= (uint32_t)p[i] << (i * 8U);
	}
	return v;
}

static uint64_t get64(const uint8_t *p)
{
	uint64_t v = 0;

	for (uint32_t i = 0; i < 8; i++) {
		v |= (uint64_t)p[i] << (i * 8U);
	}
	return v;
}

static uint32_t crc_update(uint32_t crc, const uint8_t *data, size_t len)
{
	for (size_t i = 0; i < len; i++) {
		crc ^= data[i];
		for (uint32_t b = 0; b < 8; b++) {
			crc = (crc & 1U) ? ((crc >> 1) ^ 0xEDB88320U) : (crc >> 1);
		}
	}
	return crc;
}

static uint32_t crc_calc(const uint8_t *data, size_t len)
{
	return ~crc_update(0xFFFFFFFFU, data, len);
}

static bool all_ff(const uint8_t *p, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		if (p[i] != 0xFFU) {
			return false;
		}
	}
	return true;
}

static bool cfg_valid(const struct nand_ring_cfg *cfg, uint32_t *data_per_page,
		      uint32_t *max_payload)
{
	if (cfg == NULL || cfg->io == NULL || cfg->read_page == NULL ||
	    cfg->program_page == NULL || cfg->erase_block == NULL ||
	    cfg->is_bad == NULL || cfg->scratch == NULL ||
	    cfg->page_size < NAND_RING_META_BYTES ||
	    cfg->pages_per_block < 3U || cfg->block_count == 0U ||
	    cfg->scratch_len < (size_t)cfg->page_size * 2U) {
		return false;
	}
	if (cfg->page_size <= NAND_RING_PAGE_HEADER_BYTES) {
		return false;
	}
	*data_per_page = cfg->page_size - NAND_RING_PAGE_HEADER_BYTES;
	*max_payload = (cfg->pages_per_block - 2U) * (*data_per_page);
	return *max_payload > 0U;
}

static bool meta_is_bad_block(const struct nand_ring_cfg *cfg, uint32_t block)
{
	return cfg->is_bad(cfg->io, block) != 0;
}

static void meta_fill_page(uint8_t *page, uint32_t page_size,
			   const uint8_t magic[8], const struct block_meta *m)
{
	memset(page, 0xFF, page_size);
	memset(page, 0, NAND_RING_META_BYTES);
	memcpy(page, magic, 8);
	put16(page + 8, 1U);
	put16(page + 10, NAND_RING_META_BYTES);
	put64(page + 12, m->record_seq);
	put64(page + 20, m->ring_seq);
	put64(page + 28, m->session_id);
	put32(page + 36, m->payload_len);
	put32(page + 40, m->payload_crc);
	put32(page + 44, m->page_count);
	put32(page + 48, m->flags);
	put32(page + 60, crc_calc(page, 60U));
}

static bool meta_parse_page(const uint8_t *page, uint32_t page_size,
			    const uint8_t magic[8], struct block_meta *m)
{
	if (page_size < NAND_RING_META_BYTES ||
	    memcmp(page, magic, 8) != 0 ||
	    get16(page + 8) != 1U ||
	    get16(page + 10) != NAND_RING_META_BYTES) {
		return false;
	}
	if (crc_calc(page, 60U) != get32(page + 60)) {
		return false;
	}
	m->record_seq = get64(page + 12);
	m->ring_seq = get64(page + 20);
	m->session_id = get64(page + 28);
	m->payload_len = get32(page + 36);
	m->payload_crc = get32(page + 40);
	m->page_count = get32(page + 44);
	m->flags = get32(page + 48);
	if (m->record_seq == 0U || m->ring_seq == 0U ||
	    m->payload_len == 0U || m->page_count == 0U ||
	    m->flags != NAND_RING_FLAG_SEALED) {
		return false;
	}
	return true;
}

static bool meta_equal(const struct block_meta *a, const struct block_meta *b)
{
	return a->record_seq == b->record_seq && a->ring_seq == b->ring_seq &&
	       a->session_id == b->session_id &&
	       a->payload_len == b->payload_len &&
	       a->payload_crc == b->payload_crc &&
	       a->page_count == b->page_count && a->flags == b->flags;
}

static bool meta_shape_ok(const struct block_meta *m, uint32_t data_per_page,
			  uint32_t pages_per_block, uint32_t max_payload)
{
	uint32_t expected;

	if (m->payload_len == 0U || m->payload_len > max_payload ||
	    m->page_count == 0U || m->page_count > pages_per_block - 2U) {
		return false;
	}
	expected = (m->payload_len + data_per_page - 1U) / data_per_page;
	return expected == m->page_count;
}

/* Validate a block's metadata header + commit page (no payload CRC pass). */
static bool read_block_meta(const struct nand_ring_cfg *cfg, uint32_t block,
			    struct block_meta *out, bool *has_any_meta)
{
	struct block_meta h, c;
	uint8_t *page = cfg->scratch;

	*has_any_meta = false;
	if (cfg->read_page(cfg->io, block, 0U, page) != 0) {
		return false;
	}
	bool h_ok = meta_parse_page(page, cfg->page_size, k_magic_header, &h);

	if (h_ok) {
		*has_any_meta = true;
	}
	if (cfg->read_page(cfg->io, block, cfg->pages_per_block - 1U, page) != 0) {
		return false;
	}
	bool c_ok = meta_parse_page(page, cfg->page_size, k_magic_commit, &c);

	if (c_ok) {
		*has_any_meta = true;
	}
	if (!h_ok || !c_ok || !meta_equal(&h, &c)) {
		return false;
	}
	*out = h;
	return true;
}

static int validate_block_payload(const struct nand_ring_cfg *cfg, uint32_t block,
				  uint32_t data_per_page, uint32_t max_payload,
				  struct nand_ring_record *rec_out,
				  uint8_t *out, size_t cap)
{
	uint8_t *page = cfg->scratch;
	struct block_meta h, c;

	if (cfg->read_page(cfg->io, block, 0U, page) != 0 ||
	    !meta_parse_page(page, cfg->page_size, k_magic_header, &h) ||
	    !meta_shape_ok(&h, data_per_page, cfg->pages_per_block, max_payload)) {
		return -EBADMSG;
	}
	if (cfg->read_page(cfg->io, block, cfg->pages_per_block - 1U, page) != 0 ||
	    !meta_parse_page(page, cfg->page_size, k_magic_commit, &c) ||
	    !meta_equal(&h, &c)) {
		return -EBADMSG;
	}
	if (out != NULL && cap < h.payload_len) {
		return -ENOSPC;
	}
	uint32_t running = 0xFFFFFFFFU;
	uint32_t copied = 0U;

	for (uint32_t i = 0; i < h.page_count; i++) {
		if (cfg->read_page(cfg->io, block, 1U + i, page) != 0) {
			return -EIO;
		}
		uint32_t remain = h.payload_len - copied;
		uint32_t expected_len = remain > data_per_page ? data_per_page : remain;

		if (memcmp(page, k_magic_page, 8) != 0 ||
		    get32(page + 8) != 1U ||
		    get64(page + 12) != h.record_seq ||
		    get32(page + 20) != i ||
		    get32(page + 24) != h.page_count ||
		    get32(page + 28) != expected_len ||
		    get32(page + 32) != h.payload_crc) {
			return -EBADMSG;
		}
		uint32_t pcrc = 0xFFFFFFFFU;

		pcrc = crc_update(pcrc, page, 36U);
		pcrc = crc_update(pcrc, page + NAND_RING_PAGE_HEADER_BYTES,
				  expected_len);
		if (~pcrc != get32(page + 36)) {
			return -EBADMSG;
		}
		const uint8_t *data = page + NAND_RING_PAGE_HEADER_BYTES;

		running = crc_update(running, data, expected_len);
		if (out != NULL) {
			memcpy(out + copied, data, expected_len);
		}
		copied += expected_len;
	}
	if (~running != h.payload_crc) {
		return -EBADMSG;
	}
	if (rec_out != NULL) {
		memset(rec_out, 0, sizeof(*rec_out));
		rec_out->block = block;
		rec_out->record_seq = h.record_seq;
		rec_out->ring_seq = h.ring_seq;
		rec_out->session_id = h.session_id;
		rec_out->payload_len = h.payload_len;
		rec_out->payload_crc = h.payload_crc;
		rec_out->page_count = h.page_count;
		rec_out->flags = h.flags;
	}
	return 0;
}

int nand_ring_scan(const struct nand_ring_cfg *cfg, nand_ring_scan_cb cb,
		   void *user, struct nand_ring_stats *stats)
{
	uint32_t data_per_page, max_payload;

	if (!cfg_valid(cfg, &data_per_page, &max_payload)) {
		return -EINVAL;
	}
	struct nand_ring_stats local;

	memset(&local, 0, sizeof(local));
	for (uint32_t b = 0; b < cfg->block_count; b++) {
		if (meta_is_bad_block(cfg, b)) {
			local.bad_blocks++;
			continue;
		}
		local.good_blocks++;
		struct nand_ring_record rec;

		if (validate_block_payload(cfg, b, data_per_page, max_payload,
					   &rec, NULL, 0U) != 0) {
			continue;
		}
		local.valid_records++;
		if (rec.record_seq > local.max_record_seq) {
			local.max_record_seq = rec.record_seq;
		}
		if (rec.ring_seq > local.max_ring_seq) {
			local.max_ring_seq = rec.ring_seq;
		}
		if (cb != NULL) {
			cb(&rec, user);
		}
	}
	if (stats != NULL) {
		*stats = local;
	}
	return 0;
}

int nand_ring_open(struct nand_ring *r, const struct nand_ring_cfg *cfg)
{
	uint32_t data_per_page, max_payload;

	if (r == NULL || !cfg_valid(cfg, &data_per_page, &max_payload)) {
		return -EINVAL;
	}
	memset(r, 0, sizeof(*r));
	r->cfg = *cfg;
	r->max_payload = max_payload;
	struct nand_ring_stats stats;

	memset(&stats, 0, sizeof(stats));
	int rc = nand_ring_scan(&r->cfg, NULL, NULL, &stats);

	if (rc != 0) {
		return rc;
	}
	r->max_record_seq = stats.max_record_seq;
	r->max_ring_seq = stats.max_ring_seq;
	r->ready = true;
	return 0;
}

static int program_and_verify(struct nand_ring *r, uint32_t block, uint32_t page,
			      const uint8_t *buf)
{
	const uint32_t ps = r->cfg.page_size;
	int rc = r->cfg.program_page(r->cfg.io, block, page, buf);

	if (rc != 0) {
		return rc;
	}
	uint8_t *verify = r->cfg.scratch + ps;

	if (r->cfg.read_page(r->cfg.io, block, page, verify) != 0) {
		return -EIO;
	}
	if (memcmp(verify, buf, ps) != 0) {
		return -EIO;
	}
	return 0;
}

int nand_ring_append(struct nand_ring *r, const uint8_t *sealed_payload,
		     size_t len, uint64_t session_id, uint32_t flags,
		     struct nand_ring_record *out)
{
	if (r == NULL || !r->ready) {
		return -EINVAL;
	}
	if (flags != NAND_RING_FLAG_SEALED) {
		return -EPERM; /* never commit plaintext/unsealed objects */
	}
	if (sealed_payload == NULL || len == 0U || len > r->max_payload ||
	    len > UINT32_MAX) {
		return -EINVAL;
	}
	const struct nand_ring_cfg *cfg = &r->cfg;
	const uint32_t ps = cfg->page_size;
	const uint32_t data_per_page = ps - NAND_RING_PAGE_HEADER_BYTES;
	bool have_uncommitted = false;
	bool have_committed = false;
	uint32_t target = 0U;
	uint64_t oldest_ring = UINT64_MAX;
	uint64_t max_meta_ring = 0U;

	/* Prefer an uncommitted good block; otherwise evict the oldest ring_seq. */
	for (uint32_t b = 0; b < cfg->block_count; b++) {
		if (meta_is_bad_block(cfg, b)) {
			continue;
		}
		struct block_meta m;
		bool any = false;
		bool committed = read_block_meta(cfg, b, &m, &any);

		if (!committed) {
			if (!have_uncommitted) {
				have_uncommitted = true;
				target = b;
			}
			continue;
		}
		if (m.ring_seq > max_meta_ring) {
			max_meta_ring = m.ring_seq;
		}
		if (!have_committed || m.ring_seq < oldest_ring) {
			have_committed = true;
			oldest_ring = m.ring_seq;
			if (!have_uncommitted) {
				target = b;
			}
		}
	}
	if (!have_uncommitted && !have_committed) {
		r->ready = false;
		return -ENOSPC;
	}

	/* Erase selected good block and verify fully erased. */
	int rc = cfg->erase_block(cfg->io, target);

	if (rc != 0) {
		r->ready = false;
		return rc;
	}
	uint8_t *page = cfg->scratch;

	for (uint32_t p = 0; p < cfg->pages_per_block; p++) {
		if (cfg->read_page(cfg->io, target, p, page) != 0 ||
		    !all_ff(page, ps)) {
			r->ready = false;
			return -EIO;
		}
	}

	uint32_t page_count = ((uint32_t)len + data_per_page - 1U) / data_per_page;
	if (page_count == 0U || page_count > cfg->pages_per_block - 2U) {
		r->ready = false;
		return -ENOSPC;
	}
	struct block_meta meta = {
		.record_seq = r->max_record_seq + 1U,
		.ring_seq = (max_meta_ring > r->max_ring_seq ?
			     max_meta_ring : r->max_ring_seq) + 1U,
		.session_id = session_id,
		.payload_len = (uint32_t)len,
		.payload_crc = crc_calc(sealed_payload, len),
		.page_count = page_count,
		.flags = flags,
	};

	uint32_t offset = 0U;
	for (uint32_t i = 0; i < page_count; i++) {
		uint32_t remain = (uint32_t)len - offset;
		uint32_t dlen = remain > data_per_page ? data_per_page : remain;

		memset(page, 0xFF, ps);
		memcpy(page, k_magic_page, 8);
		put32(page + 8, 1U);
		put64(page + 12, meta.record_seq);
		put32(page + 20, i);
		put32(page + 24, meta.page_count);
		put32(page + 28, dlen);
		put32(page + 32, meta.payload_crc);
		memcpy(page + NAND_RING_PAGE_HEADER_BYTES,
		       sealed_payload + offset, dlen);
		uint32_t hcrc = 0xFFFFFFFFU;

		hcrc = crc_update(hcrc, page, 36U);
		hcrc = crc_update(hcrc, page + NAND_RING_PAGE_HEADER_BYTES, dlen);
		put32(page + 36, ~hcrc);
		rc = program_and_verify(r, target, 1U + i, page);
		if (rc != 0) {
			r->ready = false;
			return rc;
		}
		offset += dlen;
	}

	/* Header page next, commit page last. */
	meta_fill_page(page, ps, k_magic_header, &meta);
	rc = program_and_verify(r, target, 0U, page);
	if (rc != 0) {
		r->ready = false;
		return rc;
	}
	meta_fill_page(page, ps, k_magic_commit, &meta);
	rc = program_and_verify(r, target, cfg->pages_per_block - 1U, page);
	if (rc != 0) {
		r->ready = false;
		return rc;
	}
	r->max_record_seq = meta.record_seq;
	r->max_ring_seq = meta.ring_seq;
	if (out != NULL) {
		memset(out, 0, sizeof(*out));
		out->block = target;
		out->record_seq = meta.record_seq;
		out->ring_seq = meta.ring_seq;
		out->session_id = meta.session_id;
		out->payload_len = meta.payload_len;
		out->payload_crc = meta.payload_crc;
		out->page_count = meta.page_count;
		out->flags = meta.flags;
	}
	return 0;
}

int nand_ring_read(const struct nand_ring_cfg *cfg, uint64_t record_seq,
		   uint8_t *out, size_t cap, struct nand_ring_record *rec_out)
{
	uint32_t data_per_page, max_payload;

	if (out == NULL || !cfg_valid(cfg, &data_per_page, &max_payload)) {
		return -EINVAL;
	}
	for (uint32_t b = 0; b < cfg->block_count; b++) {
		if (meta_is_bad_block(cfg, b)) {
			continue;
		}
		struct nand_ring_record rec;
		int rc = validate_block_payload(cfg, b, data_per_page, max_payload,
						&rec, out, cap);

		if (rc == 0 && rec.record_seq == record_seq) {
			if (rec_out != NULL) {
				*rec_out = rec;
			}
			return 0;
		}
	}
	return -ENOENT;
}
