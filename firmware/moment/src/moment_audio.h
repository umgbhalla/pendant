/* SPDX-License-Identifier: Apache-2.0
 * Real PDM->Opus capture + seal-before-commit storage API for moment profile.
 */
#ifndef PENDANT_MOMENT_AUDIO_H
#define PENDANT_MOMENT_AUDIO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "micaudio_opus.h"
#include "segment_store.h"

#define PENDANT_AUDIO_SEGMENT_MS 2000U

int pendant_audio_init(void);
bool pendant_audio_owner_key_is_set(void);
int pendant_audio_set_owner_key_hex(const char *hex);

int pendant_audio_capture_segment(uint32_t duration_ms,
				   struct micaudio_opus_segment_info *info);
int pendant_audio_seal_last(const struct micaudio_opus_segment_info *info,
			    struct segment_store_meta *meta_out,
			    size_t *stored_len_out,
			    uint32_t *container_len_out);
int pendant_audio_commit_last(size_t stored_len,
			       const struct segment_store_meta *meta,
			       struct segment_store_receipt *receipt_out);
void pendant_audio_wipe_buffer(void);

#endif /* PENDANT_MOMENT_AUDIO_H */
