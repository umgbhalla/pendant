/* SPDX-License-Identifier: Apache-2.0
 * Durable star marker journal for the clean moment profile.
 * Dedicated 8 KiB internal-flash marks partition (not loader/audio partition).
 */
#ifndef PENDANT_MOMENT_STAR_MARKS_H
#define PENDANT_MOMENT_STAR_MARKS_H

#include <stdbool.h>
#include <stdint.h>

struct star_mark {
	uint64_t marker_seq;
	uint64_t uptime_ms;
	uint32_t session_id;
	uint32_t star_index;
	uint32_t frame_index;
	uint32_t nearest_seq;
};

int star_marks_init(void);
int star_marks_record(uint32_t session_id, uint32_t star_index,
		      uint32_t frame_index, uint32_t nearest_seq,
		      struct star_mark *out);
int star_marks_list(void (*cb)(const struct star_mark *m, uint32_t slot,
			       void *user), void *user, uint32_t *count_out);

#endif /* PENDANT_MOMENT_STAR_MARKS_H */
