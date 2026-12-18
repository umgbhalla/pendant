/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PENDANT_MICAUDIO_H
#define PENDANT_MICAUDIO_H

#include <stdbool.h>
#include <stdint.h>

#define MICAUDIO_RATE_HZ       16000U
#define MICAUDIO_FRAME_SAMPLES 320U
#define MICAUDIO_FRAME_BYTES   (MICAUDIO_FRAME_SAMPLES * sizeof(int16_t))

struct micaudio_stats {
	uint32_t samples;
	uint32_t nonzero;
	uint32_t saturated;
	uint32_t sum_abs;
	uint64_t sum_square;
	int16_t vmin;
	int16_t vmax;
	int16_t first_samples[8];
	int cleanup_err;
	bool power_off;
	bool faulted;
};

typedef int (*micaudio_frame_cb)(const int16_t *pcm, uint32_t samples,
				 void *user);

void micaudio_init(void);
bool micaudio_is_faulted(void);
int micaudio_capture(uint32_t duration_ms, micaudio_frame_cb cb, void *user,
		     struct micaudio_stats *stats);

#endif /* PENDANT_MICAUDIO_H */
