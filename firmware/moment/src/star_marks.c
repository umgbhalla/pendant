/* SPDX-License-Identifier: Apache-2.0
 * Fixed 64-byte durable star marker records in a dedicated 8 KiB partition.
 * Survives reboot; each record is CRC-protected and readback-verified.
 */
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/crc.h>
#include <zephyr/sys/printk.h>

#include "star_marks.h"

#define MARK_RECORD_BYTES 64U
#define MARK_MAGIC "PNMARK1" /* 7 chars + NUL at byte 7 */
#define MARK_VERSION 1U
#define MARK_PARTITION_SIZE 8192U
#define MARK_MAX_SLOTS (MARK_PARTITION_SIZE / MARK_RECORD_BYTES)

static const struct flash_area *marks_fa;
static bool marks_ready;
static K_MUTEX_DEFINE(marks_lock);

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

static bool all_ff(const uint8_t *p, size_t n)
{
	for (size_t i = 0; i < n; i++) {
		if (p[i] != 0xFFU) {
			return false;
		}
	}
	return true;
}

static void record_build(uint8_t out[MARK_RECORD_BYTES],
			 const struct star_mark *m)
{
	memset(out, 0, MARK_RECORD_BYTES);
	memcpy(out, MARK_MAGIC, 8);
	put16(out + 8, MARK_VERSION);
	put16(out + 10, MARK_RECORD_BYTES);
	put64(out + 12, m->marker_seq);
	put64(out + 20, m->uptime_ms);
	put32(out + 28, m->session_id);
	put32(out + 32, m->star_index);
	put32(out + 36, m->frame_index);
	put32(out + 40, m->nearest_seq);
	put32(out + 44, 0U);
	put32(out + 48, 0U);
	put32(out + 52, 0U);
	put32(out + 56, 0U);
	put32(out + 60, crc32_ieee(out, 60));
}

static bool record_parse(const uint8_t in[MARK_RECORD_BYTES], struct star_mark *m)
{
	if (memcmp(in, MARK_MAGIC, 8) != 0 ||
	    get16(in + 8) != MARK_VERSION ||
	    get16(in + 10) != MARK_RECORD_BYTES) {
		return false;
	}
	if (crc32_ieee(in, 60) != get32(in + 60)) {
		return false;
	}
	if (m != NULL) {
		m->marker_seq = get64(in + 12);
		m->uptime_ms = get64(in + 20);
		m->session_id = get32(in + 28);
		m->star_index = get32(in + 32);
		m->frame_index = get32(in + 36);
		m->nearest_seq = get32(in + 40);
	}
	return true;
}

int star_marks_init(void)
{
	int rc = flash_area_open(PARTITION_ID(pendant_marks), &marks_fa);

	if (rc != 0) {
		marks_ready = false;
		return rc;
	}
	if (!flash_area_device_is_ready(marks_fa) ||
	    marks_fa->fa_size != MARK_PARTITION_SIZE) {
		marks_ready = false;
		return -ENODEV;
	}
	marks_ready = true;
	return 0;
}

int star_marks_list(void (*cb)(const struct star_mark *m, uint32_t slot,
			       void *user), void *user, uint32_t *count_out)
{
	uint8_t rec[MARK_RECORD_BYTES];
	uint32_t count = 0;

	if (!marks_ready) {
		return -ENODEV;
	}
	k_mutex_lock(&marks_lock, K_FOREVER);
	for (uint32_t slot = 0; slot < MARK_MAX_SLOTS; slot++) {
		int rc = flash_area_read(marks_fa, (off_t)slot * MARK_RECORD_BYTES,
					 rec, sizeof(rec));
		if (rc != 0) {
			k_mutex_unlock(&marks_lock);
			return rc;
		}
		struct star_mark m;

		if (record_parse(rec, &m)) {
			count++;
			if (cb != NULL) {
				cb(&m, slot, user);
			}
		}
	}
	k_mutex_unlock(&marks_lock);
	if (count_out != NULL) {
		*count_out = count;
	}
	return 0;
}

int star_marks_record(uint32_t session_id, uint32_t star_index,
		      uint32_t frame_index, uint32_t nearest_seq,
		      struct star_mark *out)
{
	_Alignas(4) uint8_t rec[MARK_RECORD_BYTES];
	_Alignas(4) uint8_t verify[MARK_RECORD_BYTES];
	uint64_t max_seq = 0;
	struct star_mark m;

	if (!marks_ready) {
		return -ENODEV;
	}
	k_mutex_lock(&marks_lock, K_FOREVER);
	/* Find max marker_seq and first fully erased slot (or erase partition if
	 * no erased slot is available). */
	for (uint32_t slot = 0; slot < MARK_MAX_SLOTS; slot++) {
		int rc = flash_area_read(marks_fa, (off_t)slot * MARK_RECORD_BYTES,
					 rec, sizeof(rec));
		if (rc != 0) {
			k_mutex_unlock(&marks_lock);
			return rc;
		}
		struct star_mark existing;

		if (record_parse(rec, &existing)) {
			if (existing.marker_seq > max_seq) {
				max_seq = existing.marker_seq;
			}
		}
	}
	int target = -1;

	for (uint32_t slot = 0; slot < MARK_MAX_SLOTS; slot++) {
		int rc = flash_area_read(marks_fa, (off_t)slot * MARK_RECORD_BYTES,
					 rec, sizeof(rec));
		if (rc != 0) {
			k_mutex_unlock(&marks_lock);
			return rc;
		}
		if (all_ff(rec, sizeof(rec))) {
			target = (int)slot;
			break;
		}
	}
	if (target < 0) {
		int rc = flash_area_erase(marks_fa, 0, marks_fa->fa_size);
		if (rc != 0) {
			k_mutex_unlock(&marks_lock);
			return rc;
		}
		target = 0;
	}
	memset(&m, 0, sizeof(m));
	m.marker_seq = max_seq + 1U;
	m.uptime_ms = (uint64_t)k_uptime_get();
	m.session_id = session_id;
	m.star_index = star_index;
	m.frame_index = frame_index;
	m.nearest_seq = nearest_seq;
	record_build(rec, &m);
	int rc = flash_area_write(marks_fa, (off_t)target * MARK_RECORD_BYTES,
				  rec, sizeof(rec));
	if (rc == 0) {
		rc = flash_area_read(marks_fa, (off_t)target * MARK_RECORD_BYTES,
				     verify, sizeof(verify));
	}
	if (rc == 0 && memcmp(verify, rec, sizeof(rec)) != 0) {
		rc = -EIO;
	}
	k_mutex_unlock(&marks_lock);
	if (rc == 0 && out != NULL) {
		*out = m;
	}
	return rc;
}

static void marks_shell_cb(const struct star_mark *m, uint32_t slot, void *user)
{
	const struct shell *sh = (const struct shell *)user;

	shell_print(sh,
		    "MARK seq=%llu slot=%u uptime_ms=%llu session=%u star=%u frame=%u nearest_seq=%u crc_ok=1",
		    (unsigned long long)m->marker_seq, slot,
		    (unsigned long long)m->uptime_ms, m->session_id,
		    m->star_index, m->frame_index, m->nearest_seq);
}

static int cmd_marks(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2 && strcmp(argv[1], "list") == 0) {
		uint32_t count = 0;
		int rc = star_marks_list(marks_shell_cb, (void *)sh, &count);

		if (rc != 0) {
			shell_error(sh, "marks list failed: %d", rc);
			return rc;
		}
		shell_print(sh, "MARKS_COUNT count=%u slots=%u", count,
			    (unsigned)(MARK_MAX_SLOTS));
		return 0;
	}
	shell_print(sh, "usage: marks list");
	return -EINVAL;
}

SHELL_CMD_REGISTER(marks, NULL, "List durable star markers: marks list", cmd_marks);
