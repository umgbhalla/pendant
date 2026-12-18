/* SPDX-License-Identifier: Apache-2.0
 * Double-buffered streaming capture storage path for the clean moment profile:
 * Opus worker continuously captures PDM and delivers OPNDOP1 plaintext into a
 * free slot; coordinator seals HPKE OPNDES1 in RAM and commits only encrypted
 * containers while capture continues in the other slot.
 *
 * Shell diagnostics: `sealed list`, `sealed read <seq>`, `ownerkey [hex]`.
 */
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <psa/crypto.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/printk.h>

#include "encrypted_segment_header.h"
#include "micaudio.h"
#include "micaudio_opus.h"
#include "moment_audio.h"
#include "recording_hpke.h"
#include "recording_hpke_psa.h"
#include "segment_store.h"

enum slot_state {
	SLOT_FREE = 0,
	SLOT_PENDING,
	SLOT_PLAINTEXT,
	SLOT_SEALED,
};

struct audio_slot {
	_Alignas(4) uint8_t buf[SEGMENT_MAX_PAYLOAD];
	enum slot_state state;
	struct micaudio_opus_segment_info info;
};

static struct audio_slot slots[PENDANT_AUDIO_SLOTS];
static K_MUTEX_DEFINE(slots_lock);
static K_SEM_DEFINE(slot_ready_sem, 0, PENDANT_AUDIO_SLOTS);
static uint8_t recipient_key[RECORDING_HPKE_PUBLIC_BYTES];
static bool owner_key_set;
static struct recording_hpke_psa_context hpke_ctx = RECORDING_HPKE_PSA_CONTEXT_INIT;
static int hpke_init_rc = -1;

/* Public, test-only lab recipient key (matches local host private key). */
static const char lab_recipient_hex[] =
	"0414d2c2f370f76c7dd565ed0ed00ab9a239c7ede813d82dfffc1b0e8050be4377"
	"93b6a4eeb1e00d895cfea6090d5603006a36ccf1887ceea8da02619f4aa90db1";

static void wipe_volatile(void *ptr, size_t len)
{
	volatile uint8_t *p = (volatile uint8_t *)ptr;

	while (len-- != 0U) {
		*p++ = 0;
	}
}

static int hex_nibble(char c)
{
	if (c >= '0' && c <= '9') return c - '0';
	if (c >= 'a' && c <= 'f') return c - 'a' + 10;
	if (c >= 'A' && c <= 'F') return c - 'A' + 10;
	return -1;
}

static int parse_hex_key(const char *hex, uint8_t out[RECORDING_HPKE_PUBLIC_BYTES])
{
	if (hex == NULL || strlen(hex) != RECORDING_HPKE_PUBLIC_BYTES * 2U) {
		return -EINVAL;
	}
	for (size_t i = 0; i < RECORDING_HPKE_PUBLIC_BYTES; i++) {
		int hi = hex_nibble(hex[i * 2U]);
		int lo = hex_nibble(hex[i * 2U + 1U]);

		if (hi < 0 || lo < 0) {
			return -EINVAL;
		}
		out[i] = (uint8_t)((hi << 4) | lo);
	}
	if (out[0] != 0x04U) {
		return -EINVAL;
	}
	return 0;
}

void pendant_audio_reset_slots(void)
{
	k_mutex_lock(&slots_lock, K_FOREVER);
	for (size_t i = 0; i < PENDANT_AUDIO_SLOTS; i++) {
		wipe_volatile(slots[i].buf, sizeof(slots[i].buf));
		memset(&slots[i].info, 0, sizeof(slots[i].info));
		slots[i].state = SLOT_FREE;
	}
	k_mutex_unlock(&slots_lock);
	while (k_sem_take(&slot_ready_sem, K_NO_WAIT) == 0) {
	}
}

int pendant_audio_init(void)
{
	pendant_audio_reset_slots();
	if (parse_hex_key(lab_recipient_hex, recipient_key) == 0) {
		owner_key_set = true;
	}
	micaudio_init();
	return 0;
}

bool pendant_audio_owner_key_is_set(void)
{
	return owner_key_set;
}

int pendant_audio_set_owner_key_hex(const char *hex)
{
	uint8_t tmp[RECORDING_HPKE_PUBLIC_BYTES];
	int rc = parse_hex_key(hex, tmp);

	if (rc != 0) {
		return rc;
	}
	memcpy(recipient_key, tmp, sizeof(recipient_key));
	wipe_volatile(tmp, sizeof(tmp));
	owner_key_set = true;
	return 0;
}

int pendant_audio_slot_put(const uint8_t *payload, size_t len,
			   const struct micaudio_opus_segment_info *info)
{
	if (payload == NULL || info == NULL || len == 0U ||
	    len > SEGMENT_MAX_PAYLOAD || len != info->payload_len) {
		return -EINVAL;
	}
	k_mutex_lock(&slots_lock, K_FOREVER);
	int chosen = -1;

	for (int i = 0; i < (int)PENDANT_AUDIO_SLOTS; i++) {
		if (slots[i].state == SLOT_FREE) {
			chosen = i;
			break;
		}
	}
	if (chosen < 0) {
		k_mutex_unlock(&slots_lock);
		return -ENOSPC;
	}
	memcpy(slots[chosen].buf, payload, len);
	slots[chosen].info = *info;
	slots[chosen].state = SLOT_PENDING;
	k_mutex_unlock(&slots_lock);
	k_sem_give(&slot_ready_sem);
	return 0;
}

int pendant_audio_slot_wait(uint32_t timeout_ms)
{
	int rc = k_sem_take(&slot_ready_sem, K_MSEC(timeout_ms));

	if (rc != 0) {
		return -EAGAIN;
	}
	k_mutex_lock(&slots_lock, K_FOREVER);
	int chosen = -1;

	for (int i = 0; i < (int)PENDANT_AUDIO_SLOTS; i++) {
		if (slots[i].state == SLOT_PENDING) {
			slots[i].state = SLOT_PLAINTEXT;
			chosen = i;
			break;
		}
	}
	k_mutex_unlock(&slots_lock);
	return chosen >= 0 ? chosen : -EAGAIN;
}

static int seal_buffer(uint8_t *buf, const struct micaudio_opus_segment_info *info,
		       struct segment_store_meta *meta_out, size_t *stored_len_out,
		       uint32_t *container_len_out)
{
	uint8_t info_buf[ES_INFO_BYTES];
	uint8_t enc[RECORDING_HPKE_PUBLIC_BYTES];

	if (info == NULL || meta_out == NULL || stored_len_out == NULL ||
	    container_len_out == NULL) {
		return -EINVAL;
	}
	if (!owner_key_set) {
		wipe_volatile(buf, SEGMENT_MAX_PAYLOAD);
		return -EINVAL;
	}
	size_t plaintext_len = info->payload_len;

	if (plaintext_len == 0U || plaintext_len > SEGMENT_MAX_PAYLOAD) {
		wipe_volatile(buf, SEGMENT_MAX_PAYLOAD);
		return -EINVAL;
	}
	size_t container_len = ES_HEADER_BYTES + ES_ENCAP_BYTES +
			       plaintext_len + ES_TAG_BYTES;
	size_t stored_len = (container_len + 3U) & ~(size_t)3U;

	if (stored_len > SEGMENT_MAX_PAYLOAD) {
		wipe_volatile(buf, SEGMENT_MAX_PAYLOAD);
		return -ENOSPC;
	}
	if (hpke_init_rc < 0) {
		hpke_init_rc = recording_hpke_psa_init(&hpke_ctx);
	}
	if (hpke_init_rc != RECORDING_HPKE_OK ||
	    recording_hpke_psa_faulted(&hpke_ctx)) {
		wipe_volatile(buf, SEGMENT_MAX_PAYLOAD);
		return -EIO;
	}
	struct segment_store_summary sum;
	int lrc = segment_store_list(NULL, NULL, &sum);

	if (lrc != 0) {
		wipe_volatile(buf, SEGMENT_MAX_PAYLOAD);
		return lrc;
	}
	uint32_t next_seq = (sum.max_seq == UINT32_MAX) ? 1U : sum.max_seq + 1U;
	struct es_binding binding = {
		.device_id = { 'P','E','N','D','A','N','T','-','D','E','V','-','0','0','0','1' },
		.volume_id = { 'P','E','N','D','A','N','T','-','V','O','L','-','0','0','0','1' },
		.recording_id = { 'P','E','N','D','A','N','T','-','R','E','C','-','0','0','0','1' },
		.generation = 1U,
		.segment_sequence = next_seq,
		.plaintext_bytes = plaintext_len,
	};
	size_t hash_len = 0U;

	if (psa_hash_compute(PSA_ALG_SHA_256, recipient_key, sizeof(recipient_key),
			     binding.key_fingerprint, sizeof(binding.key_fingerprint),
			     &hash_len) != PSA_SUCCESS ||
	    hash_len != sizeof(binding.key_fingerprint)) {
		wipe_volatile(buf, SEGMENT_MAX_PAYLOAD);
		return -EIO;
	}
	memmove(buf + ES_HEADER_BYTES + ES_ENCAP_BYTES, buf, plaintext_len);
	if (es_header_build(buf, ES_HEADER_BYTES, &binding) != ES_OK ||
	    es_info_build(info_buf, sizeof(info_buf), buf, ES_HEADER_BYTES,
			  &binding) != ES_OK) {
		wipe_volatile(info_buf, sizeof(info_buf));
		wipe_volatile(buf, SEGMENT_MAX_PAYLOAD);
		return -EIO;
	}
	size_t sealed_len = 0U;
	uint8_t *cipher = buf + ES_HEADER_BYTES + ES_ENCAP_BYTES;
	int rc = recording_hpke_psa_seal_in_place(
		&hpke_ctx, recipient_key, sizeof(recipient_key), info_buf,
		sizeof(info_buf), NULL, 0U, cipher, plaintext_len,
		plaintext_len + ES_TAG_BYTES, enc, sizeof(enc), &sealed_len);

	wipe_volatile(info_buf, sizeof(info_buf));
	if (rc != RECORDING_HPKE_OK || sealed_len != plaintext_len + ES_TAG_BYTES) {
		wipe_volatile(enc, sizeof(enc));
		wipe_volatile(buf, SEGMENT_MAX_PAYLOAD);
		return -EIO;
	}
	memcpy(buf + ES_HEADER_BYTES, enc, ES_ENCAP_BYTES);
	wipe_volatile(enc, sizeof(enc));
	if (es_container_validate(buf, container_len, &binding) != ES_OK) {
		wipe_volatile(buf, SEGMENT_MAX_PAYLOAD);
		return -EIO;
	}
	if (stored_len > container_len) {
		memset(buf + container_len, 0, stored_len - container_len);
	}
	memset(meta_out, 0, sizeof(*meta_out));
	meta_out->flags = SEGMENT_FLAG_ENCRYPTED;
	meta_out->payload_len = (uint32_t)stored_len;
	meta_out->captured_frames = info->frames;
	meta_out->packet_count = info->packets;
	meta_out->captured_samples = info->samples;
	meta_out->codec_profile = info->codec_profile;
	meta_out->lookahead = info->lookahead;
	meta_out->payload_crc32 = 0U;
	meta_out->created_uptime_ms = (uint64_t)k_uptime_get();
	*stored_len_out = stored_len;
	*container_len_out = (uint32_t)container_len;
	return 0;
}

int pendant_audio_slot_seal(int slot, struct segment_store_meta *meta_out,
			    size_t *stored_len_out,
			    uint32_t *container_len_out)
{
	if (slot < 0 || slot >= (int)PENDANT_AUDIO_SLOTS) {
		return -EINVAL;
	}
	k_mutex_lock(&slots_lock, K_FOREVER);
	if (slots[slot].state != SLOT_PLAINTEXT) {
		k_mutex_unlock(&slots_lock);
		return -EBUSY;
	}
	struct micaudio_opus_segment_info info = slots[slot].info;
	uint8_t *buf = slots[slot].buf;

	k_mutex_unlock(&slots_lock);
	int rc = seal_buffer(buf, &info, meta_out, stored_len_out,
			     container_len_out);

	k_mutex_lock(&slots_lock, K_FOREVER);
	if (slots[slot].state == SLOT_PLAINTEXT) {
		if (rc == 0) {
			slots[slot].state = SLOT_SEALED;
		} else {
			wipe_volatile(slots[slot].buf, sizeof(slots[slot].buf));
			memset(&slots[slot].info, 0, sizeof(slots[slot].info));
			slots[slot].state = SLOT_FREE;
		}
	}
	k_mutex_unlock(&slots_lock);
	return rc;
}

int pendant_audio_slot_commit(int slot, size_t stored_len,
			      const struct segment_store_meta *meta,
			      struct segment_store_receipt *receipt_out)
{
	if (slot < 0 || slot >= (int)PENDANT_AUDIO_SLOTS ||
	    meta == NULL || receipt_out == NULL) {
		return -EINVAL;
	}
	k_mutex_lock(&slots_lock, K_FOREVER);
	if (slots[slot].state != SLOT_SEALED) {
		k_mutex_unlock(&slots_lock);
		return -EBUSY;
	}
	uint8_t *buf = slots[slot].buf;

	k_mutex_unlock(&slots_lock);
	int rc = segment_store_append(buf, stored_len, meta, receipt_out);

	k_mutex_lock(&slots_lock, K_FOREVER);
	wipe_volatile(slots[slot].buf, sizeof(slots[slot].buf));
	memset(&slots[slot].info, 0, sizeof(slots[slot].info));
	slots[slot].state = SLOT_FREE;
	k_mutex_unlock(&slots_lock);
	return rc;
}

void pendant_audio_slot_abort(int slot)
{
	if (slot < 0 || slot >= (int)PENDANT_AUDIO_SLOTS) {
		return;
	}
	k_mutex_lock(&slots_lock, K_FOREVER);
	wipe_volatile(slots[slot].buf, sizeof(slots[slot].buf));
	memset(&slots[slot].info, 0, sizeof(slots[slot].info));
	slots[slot].state = SLOT_FREE;
	k_mutex_unlock(&slots_lock);
}

static void sealed_list_cb(const struct segment_store_receipt *r,
			   const struct segment_store_meta *m,
			   bool crc_ok, void *user)
{
	const struct shell *sh = (const struct shell *)user;

	shell_print(sh,
		    "SEALED_ENTRY seq=%u slot=%u flags=%u kind=%s len=%u frames=%u packets=%u samples=%u crc_ok=%d flash_offset=0x%06x",
		    r->seq, r->slot, m->flags,
		    (m->flags == SEGMENT_FLAG_ENCRYPTED) ? "encrypted" : "plaintext",
		    r->payload_len, m->captured_frames, m->packet_count,
		    m->captured_samples, crc_ok ? 1 : 0, r->flash_offset);
}

static int cmd_sealed(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2 && strcmp(argv[1], "list") == 0) {
		struct segment_store_summary sum;
		int rc = segment_store_list(sealed_list_cb, (void *)sh, &sum);

		if (rc != 0) {
			shell_error(sh, "segment_store_list failed: %d", rc);
			return rc;
		}
		shell_print(sh, "SEALED_LIST valid=%u max_seq=%u slots=%u",
			    sum.valid_count, sum.max_seq, sum.slot_count);
		return 0;
	}
	if (argc == 3 && strcmp(argv[1], "read") == 0) {
		char *end = NULL;
		unsigned long seq = strtoul(argv[2], &end, 10);

		if (end == argv[2] || *end != '\0' || seq == 0UL || seq > UINT32_MAX) {
			shell_error(sh, "usage: sealed read <seq>");
			return -EINVAL;
		}
		uint8_t *buf = segment_store_scratch();
		struct segment_store_meta meta;
		struct segment_store_receipt rec;
		bool crc_ok = false;
		int rc = segment_store_read((uint32_t)seq, buf, SEGMENT_MAX_PAYLOAD,
					    &meta, &rec, &crc_ok);

		if (rc != 0) {
			shell_error(sh, "sealed read %lu failed: %d", seq, rc);
			return rc;
		}
		shell_print(sh,
			    "SEALED_BEGIN seq=%u len=%u flags=%u frames=%u packets=%u samples=%u crc_ok=%d flash_offset=0x%06x",
			    (uint32_t)seq, rec.payload_len, meta.flags,
			    meta.captured_frames, meta.packet_count,
			    meta.captured_samples, crc_ok ? 1 : 0, rec.flash_offset);
		static const char digits[] = "0123456789abcdef";
		char hex[33U * 2U + 1U];

		for (size_t off = 0; off < rec.payload_len; off += 32U) {
			size_t n = rec.payload_len - off;

			if (n > 32U) {
				n = 32U;
			}
			for (size_t i = 0; i < n; i++) {
				hex[i * 2U] = digits[buf[off + i] >> 4];
				hex[i * 2U + 1U] = digits[buf[off + i] & 0x0FU];
			}
			hex[n * 2U] = '\0';
			shell_print(sh, "SEALED_CHUNK %u %u %s", (uint32_t)seq,
				    (unsigned)off, hex);
		}
		shell_print(sh, "SEALED_DONE seq=%u len=%u crc_ok=%d rc=0",
			    (uint32_t)seq, rec.payload_len, crc_ok ? 1 : 0);
		return 0;
	}
	shell_print(sh, "usage: sealed list | sealed read <seq>");
	return -EINVAL;
}

SHELL_CMD_REGISTER(sealed, NULL,
		   "Inspect/dump sealed flash containers: sealed list | sealed read <seq>",
		   cmd_sealed);

static int cmd_ownerkey(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 1) {
		shell_print(sh, "OWNERKEY set=%d", pendant_audio_owner_key_is_set() ? 1 : 0);
		return 0;
	}
	if (argc != 2) {
		shell_print(sh, "usage: ownerkey [130-hex uncompressed P-256 public key]");
		return -EINVAL;
	}
	int rc = pendant_audio_set_owner_key_hex(argv[1]);

	if (rc != 0) {
		shell_error(sh, "ownerkey invalid: must be 65-byte 04||X||Y P-256 key as 130 hex chars");
		return rc;
	}
	shell_print(sh, "OWNERKEY set=1");
	return 0;
}

SHELL_CMD_REGISTER(ownerkey, NULL, "Set RAM-only HPKE recipient public key (lab default otherwise)",
		   cmd_ownerkey);
