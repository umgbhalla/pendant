/* SPDX-License-Identifier: Apache-2.0
 * Real PDM->Opus capture + double-buffered seal-before-commit storage API
 * for the clean moment profile (continuous session, async seal/commit).
 */
#ifndef PENDANT_MOMENT_AUDIO_H
#define PENDANT_MOMENT_AUDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "micaudio_opus.h"
#include "segment_store.h"

#define PENDANT_AUDIO_SEGMENT_MS 2000U
#define PENDANT_AUDIO_SLOTS 2U

int pendant_audio_init(void);
bool pendant_audio_owner_key_is_set(void);
int pendant_audio_set_owner_key_hex(const char *hex);

/* Producer (Opus worker) hands completed OPNDOP1 plaintext to a free slot;
 * nonblocking copy only. Consumer (coordinator thread) waits/seals/commits. */
void pendant_audio_reset_slots(void);
int pendant_audio_slot_put(const uint8_t *payload, size_t len,
			   const struct micaudio_opus_segment_info *info);
int pendant_audio_slot_wait(uint32_t timeout_ms);
int pendant_audio_slot_seal(int slot, struct segment_store_meta *meta_out,
			    size_t *stored_len_out,
			    uint32_t *container_len_out);
int pendant_audio_slot_commit(int slot, size_t stored_len,
			      const struct segment_store_meta *meta,
			      struct segment_store_receipt *receipt_out);
void pendant_audio_slot_abort(int slot);

#endif /* PENDANT_MOMENT_AUDIO_H */
