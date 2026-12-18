/* Durable internal-flash ring store for OPNDOP1 audio segments.
 *
 * Flash partition layout (app-only DTS overlay): 0xDE000..0xE8000 = 5 slots
 * of 8192 B (2 x 4 KiB pages): 64-byte commit header + up to 8128 B payload.
 * The trailing 96 KiB [0xE8000, 0x100000) is reserved for the nRF7002 RPU patch.
 * Payload is written and read-back verified BEFORE the CRC-protected header is
 * written, so an interrupted append leaves an invalid header and is ignored.
 */
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/crc.h>

#include "segment_store.h"

#define SEG_MAGIC0 'P'
#define SEG_MAGIC1 'N'
#define SEG_MAGIC2 'D'
#define SEG_MAGIC3 'S'
#define SEG_MAGIC4 'E'
#define SEG_MAGIC5 'G'
#define SEG_MAGIC6 '0'
#define SEG_MAGIC7 '1'

static const struct flash_area *seg_fa;
static bool seg_ready;
static _Alignas(4) uint8_t segment_scratch[SEGMENT_MAX_PAYLOAD];

static uint16_t get16(const uint8_t *p)
{
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	       ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint64_t get64(const uint8_t *p)
{
	return (uint64_t)get32(p) | ((uint64_t)get32(p + 4) << 32);
}

static void put16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

static void put64(uint8_t *p, uint64_t v)
{
	put32(p, (uint32_t)v);
	put32(p + 4, (uint32_t)(v >> 32));
}

static bool magic_ok(const uint8_t *p)
{
	static const uint8_t magic[8] = {
		SEG_MAGIC0, SEG_MAGIC1, SEG_MAGIC2, SEG_MAGIC3,
		SEG_MAGIC4, SEG_MAGIC5, SEG_MAGIC6, SEG_MAGIC7
	};

	return memcmp(p, magic, sizeof(magic)) == 0;
}

static void header_build(uint8_t hdr[SEGMENT_HEADER_BYTES],
			 const struct segment_store_meta *m, uint32_t *hcrc_out)
{
	memset(hdr, 0, SEGMENT_HEADER_BYTES);
	memcpy(hdr, "PNDSEG01", 8);
	put16(hdr + 8, SEGMENT_FORMAT_VERSION);
	put16(hdr + 10, SEGMENT_HEADER_BYTES);
	put32(hdr + 12, m->seq);
	put32(hdr + 16, m->payload_len);
	put32(hdr + 20, m->captured_frames);
	put32(hdr + 24, m->packet_count);
	put32(hdr + 28, m->captured_samples);
	put32(hdr + 32, m->codec_profile);
	put32(hdr + 36, m->lookahead);
	put32(hdr + 40, m->payload_crc32);
	put32(hdr + 44, m->flags);
	put64(hdr + 48, m->created_uptime_ms);
	uint32_t hcrc = crc32_ieee(hdr, 56);

	put32(hdr + 56, hcrc);
	put32(hdr + 60, 0);
	if (hcrc_out != NULL) {
		*hcrc_out = hcrc;
	}
}

static bool header_parse(const uint8_t hdr[SEGMENT_HEADER_BYTES],
			 struct segment_store_meta *m, uint32_t *hcrc_out)
{
	uint32_t flags = get32(hdr + 44);

	if (!magic_ok(hdr) ||
	    get16(hdr + 8) != SEGMENT_FORMAT_VERSION ||
	    get16(hdr + 10) != SEGMENT_HEADER_BYTES ||
	    (flags != SEGMENT_FLAG_PLAINTEXT &&
	     flags != SEGMENT_FLAG_ENCRYPTED) ||
	    get32(hdr + 60) != 0U) {
		return false;
	}
	uint32_t hcrc = get32(hdr + 56);

	if (crc32_ieee(hdr, 56) != hcrc) {
		return false;
	}
	uint32_t seq = get32(hdr + 12);
	uint32_t payload_len = get32(hdr + 16);

	if (seq == 0U || payload_len == 0U ||
	    payload_len > SEGMENT_MAX_PAYLOAD || (payload_len % 4U) != 0U ||
	    get32(hdr + 20) == 0U || get32(hdr + 24) == 0U ||
	    get32(hdr + 28) == 0U) {
		return false;
	}
	if (m != NULL) {
		memset(m, 0, sizeof(*m));
		m->seq = seq;
		m->flags = flags;
		m->payload_len = payload_len;
		m->captured_frames = get32(hdr + 20);
		m->packet_count = get32(hdr + 24);
		m->captured_samples = get32(hdr + 28);
		m->codec_profile = get32(hdr + 32);
		m->lookahead = get32(hdr + 36);
		m->payload_crc32 = get32(hdr + 40);
		m->created_uptime_ms = get64(hdr + 48);
	}
	if (hcrc_out != NULL) {
		*hcrc_out = hcrc;
	}
	return true;
}

uint8_t *segment_store_scratch(void)
{
	return segment_scratch;
}

int segment_store_init(void)
{
	if (seg_ready) {
		return 0;
	}
	int rc = flash_area_open(PARTITION_ID(pendant_storage), &seg_fa);

	if (rc != 0 || seg_fa == NULL) {
		return rc != 0 ? rc : -ENODEV;
	}
	if (!flash_area_device_is_ready(seg_fa)) {
		return -ENODEV;
	}
	if (seg_fa->fa_size != (size_t)SEGMENT_SLOT_BYTES * SEGMENT_SLOT_COUNT) {
		return -EINVAL;
	}
	seg_ready = true;
	return 0;
}

static int read_header(uint32_t slot, struct segment_store_meta *meta,
		       uint32_t *hcrc, bool *valid)
{
	uint8_t hdr[SEGMENT_HEADER_BYTES];
	int rc = flash_area_read(seg_fa, (off_t)slot * SEGMENT_SLOT_BYTES,
				 hdr, sizeof(hdr));

	if (rc != 0) {
		return rc;
	}
	*valid = header_parse(hdr, meta, hcrc);
	return 0;
}

static int scan_state(uint32_t *max_seq, uint32_t *valid_count)
{
	uint32_t max_s = 0U;
	uint32_t count = 0U;

	for (uint32_t slot = 0U; slot < SEGMENT_SLOT_COUNT; ++slot) {
		struct segment_store_meta m;
		uint32_t hcrc;
		bool valid = false;
		int rc = read_header(slot, &m, &hcrc, &valid);

		if (rc != 0) {
			return rc;
		}
		if (valid) {
			++count;
			if (m.seq > max_s) {
				max_s = m.seq;
			}
		}
	}
	if (max_seq != NULL) {
		*max_seq = max_s;
	}
	if (valid_count != NULL) {
		*valid_count = count;
	}
	return 0;
}

static int verify_erased(uint32_t slot)
{
	uint8_t buf[128];
	off_t base = (off_t)slot * SEGMENT_SLOT_BYTES;

	for (size_t done = 0; done < SEGMENT_SLOT_BYTES;
	     done += sizeof(buf)) {
		int rc = flash_area_read(seg_fa, base + (off_t)done, buf,
					 sizeof(buf));

		if (rc != 0) {
			return rc;
		}
		for (size_t i = 0; i < sizeof(buf); ++i) {
			if (buf[i] != 0xFFU) {
				return -EIO;
			}
		}
	}
	return 0;
}

static int verify_written(uint32_t slot, off_t rel_off, const uint8_t *data,
			  size_t len)
{
	uint8_t buf[128];
	off_t base = (off_t)slot * SEGMENT_SLOT_BYTES + rel_off;

	for (size_t done = 0; done < len;) {
		size_t chunk = len - done;

		if (chunk > sizeof(buf)) {
			chunk = sizeof(buf);
		}
		int rc = flash_area_read(seg_fa, base + (off_t)done, buf,
					 chunk);

		if (rc != 0) {
			return rc;
		}
		if (memcmp(buf, data + done, chunk) != 0) {
			return -EIO;
		}
		done += chunk;
	}
	return 0;
}

static int payload_crc_from_flash(uint32_t slot, uint32_t len,
				  uint32_t *crc_out)
{
	uint8_t buf[128];
	uint32_t crc = 0U;
	off_t base = (off_t)slot * SEGMENT_SLOT_BYTES + SEGMENT_HEADER_BYTES;

	for (uint32_t done = 0U; done < len;) {
		uint32_t chunk = len - done;

		if (chunk > sizeof(buf)) {
			chunk = sizeof(buf);
		}
		int rc = flash_area_read(seg_fa, base + (off_t)done, buf,
					 chunk);

		if (rc != 0) {
			return rc;
		}
		crc = crc32_ieee_update(crc, buf, chunk);
		done += chunk;
	}
	*crc_out = crc;
	return 0;
}

int segment_store_append(const uint8_t *payload, size_t len,
			 const struct segment_store_meta *meta,
			 struct segment_store_receipt *out)
{
	int rc;
	uint32_t max_seq = 0U;

	if (payload == NULL || meta == NULL || out == NULL ||
	    len == 0U || len > SEGMENT_MAX_PAYLOAD || (len % 4U) != 0U) {
		return -EINVAL;
	}
	rc = segment_store_init();
	if (rc != 0) {
		return rc;
	}
	rc = scan_state(&max_seq, NULL);
	if (rc != 0) {
		return rc;
	}
	struct segment_store_meta m = *meta;

	m.seq = (max_seq == UINT32_MAX) ? 1U : max_seq + 1U;
	m.payload_len = (uint32_t)len;
	uint32_t crc = crc32_ieee(payload, len);

	if (m.payload_crc32 != 0U && m.payload_crc32 != crc) {
		return -EBADMSG;
	}
	m.payload_crc32 = crc;
	if (m.created_uptime_ms == 0U) {
		m.created_uptime_ms = (uint64_t)k_uptime_get();
	}
	if (m.flags == 0U) {
		m.flags = SEGMENT_FLAG_PLAINTEXT;
	}
	if (m.flags != SEGMENT_FLAG_PLAINTEXT &&
	    m.flags != SEGMENT_FLAG_ENCRYPTED) {
		return -EINVAL;
	}
	uint32_t slot = (m.seq - 1U) % SEGMENT_SLOT_COUNT;
	off_t slot_off = (off_t)slot * SEGMENT_SLOT_BYTES;

	rc = flash_area_erase(seg_fa, slot_off, SEGMENT_SLOT_BYTES);
	if (rc != 0) {
		return rc;
	}
	rc = verify_erased(slot);
	if (rc != 0) {
		return rc;
	}
	rc = flash_area_write(seg_fa, slot_off + SEGMENT_HEADER_BYTES,
			      payload, len);
	if (rc != 0) {
		return rc;
	}
	rc = verify_written(slot, SEGMENT_HEADER_BYTES, payload, len);
	if (rc != 0) {
		return rc;
	}
	uint8_t hdr[SEGMENT_HEADER_BYTES];
	uint32_t hcrc = 0U;

	header_build(hdr, &m, &hcrc);
	rc = flash_area_write(seg_fa, slot_off, hdr, sizeof(hdr));
	if (rc != 0) {
		return rc;
	}
	rc = verify_written(slot, 0, hdr, sizeof(hdr));
	if (rc != 0) {
		return rc;
	}
	memset(out, 0, sizeof(*out));
	out->seq = m.seq;
	out->slot = slot;
	out->flash_offset = (uint32_t)(seg_fa->fa_off + slot_off);
	out->payload_len = m.payload_len;
	out->payload_crc32 = m.payload_crc32;
	out->header_crc32 = hcrc;
	out->verified = true;
	return 0;
}

int segment_store_list(segment_store_list_cb cb, void *user,
		       struct segment_store_summary *summary)
{
	int rc = segment_store_init();

	if (rc != 0) {
		return rc;
	}
	if (summary == NULL) {
		return -EINVAL;
	}
	memset(summary, 0, sizeof(*summary));
	summary->slot_count = SEGMENT_SLOT_COUNT;
	for (uint32_t slot = 0U; slot < SEGMENT_SLOT_COUNT; ++slot) {
		struct segment_store_meta m;
		uint32_t hcrc = 0U;
		bool valid = false;

		rc = read_header(slot, &m, &hcrc, &valid);
		if (rc != 0) {
			return rc;
		}
		if (!valid) {
			continue;
		}
		++summary->valid_count;
		if (m.seq > summary->max_seq) {
			summary->max_seq = m.seq;
		}
		uint32_t crc = 0U;
		bool crc_ok = false;

		if (payload_crc_from_flash(slot, m.payload_len, &crc) == 0) {
			crc_ok = (crc == m.payload_crc32);
		}
		struct segment_store_receipt r = {
			.seq = m.seq,
			.slot = slot,
			.flash_offset = (uint32_t)(seg_fa->fa_off +
						   (off_t)slot * SEGMENT_SLOT_BYTES),
			.payload_len = m.payload_len,
			.payload_crc32 = m.payload_crc32,
			.header_crc32 = hcrc,
			.verified = true,
		};

		if (cb != NULL) {
			cb(&r, &m, crc_ok, user);
		}
	}
	return 0;
}

int segment_store_read(uint32_t seq, uint8_t *payload, size_t cap,
		       struct segment_store_meta *meta,
		       struct segment_store_receipt *receipt, bool *crc_ok)
{
	int rc = segment_store_init();

	if (rc != 0) {
		return rc;
	}
	if (seq == 0U || payload == NULL || meta == NULL ||
	    receipt == NULL || crc_ok == NULL) {
		return -EINVAL;
	}
	for (uint32_t slot = 0U; slot < SEGMENT_SLOT_COUNT; ++slot) {
		struct segment_store_meta m;
		uint32_t hcrc = 0U;
		bool valid = false;

		rc = read_header(slot, &m, &hcrc, &valid);
		if (rc != 0) {
			return rc;
		}
		if (!valid || m.seq != seq) {
			continue;
		}
		if (m.payload_len > cap) {
			return -ENOSPC;
		}
		off_t slot_off = (off_t)slot * SEGMENT_SLOT_BYTES;

		rc = flash_area_read(seg_fa,
				     slot_off + SEGMENT_HEADER_BYTES,
				     payload, m.payload_len);
		if (rc != 0) {
			return rc;
		}
		uint32_t crc = crc32_ieee(payload, m.payload_len);

		*meta = m;
		memset(receipt, 0, sizeof(*receipt));
		receipt->seq = m.seq;
		receipt->slot = slot;
		receipt->flash_offset = (uint32_t)(seg_fa->fa_off + slot_off);
		receipt->payload_len = m.payload_len;
		receipt->payload_crc32 = m.payload_crc32;
		receipt->header_crc32 = hcrc;
		receipt->verified = true;
		*crc_ok = (crc == m.payload_crc32);
		return 0;
	}
	return -ENOENT;
}
