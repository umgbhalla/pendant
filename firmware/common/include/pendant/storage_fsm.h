/* SPDX-License-Identifier: Apache-2.0
 * Storage / seal-before-commit state machine (hardware-agnostic).
 *
 * Plaintext audio exists only transiently while acquiring and sealing. A
 * segment is committed only after the seal step succeeds; any seal/commit
 * failure discards plaintext and latches FAULT. `plaintext_committed` is an
 * invariant that must never become true.
 */
#ifndef PENDANT_STORAGE_FSM_H
#define PENDANT_STORAGE_FSM_H

#include <stdbool.h>
#include <stdint.h>

enum pendant_storage_state {
	PENDANT_STORAGE_IDLE = 0,
	PENDANT_STORAGE_ACQUIRING,
	PENDANT_STORAGE_SEALING,
	PENDANT_STORAGE_COMMITTING,
	PENDANT_STORAGE_FAULT,
};

enum pendant_storage_event {
	PENDANT_STORAGE_EV_BEGIN_SEGMENT = 1,
	PENDANT_STORAGE_EV_SEGMENT_READY,
	PENDANT_STORAGE_EV_SEAL_OK,
	PENDANT_STORAGE_EV_SEAL_FAIL,
	PENDANT_STORAGE_EV_COMMIT_OK,
	PENDANT_STORAGE_EV_COMMIT_FAIL,
	PENDANT_STORAGE_EV_ABORT,
	PENDANT_STORAGE_EV_FAULT,
	PENDANT_STORAGE_EV_RECOVER_OK,
};

enum pendant_storage_action {
	PENDANT_STORAGE_ACT_NONE = 0,
	PENDANT_STORAGE_ACT_SEAL,
	PENDANT_STORAGE_ACT_COMMIT_SEALED,
	PENDANT_STORAGE_ACT_INDEX_SEALED,
	PENDANT_STORAGE_ACT_DROP_PLAINTEXT,
	PENDANT_STORAGE_ACT_FAULT_LATCH,
	PENDANT_STORAGE_ACT_RECOVER,
};

struct pendant_storage {
	enum pendant_storage_state state;
	uint32_t committed_segments;
	uint32_t dropped_segments;
	uint32_t fault_count;
	bool plaintext_present;   /* transient plaintext in RAM; never persisted */
	bool sealed_present;      /* sealed candidate exists in COMMITTING */
	bool plaintext_committed; /* invariant: must remain false */
};

void pendant_storage_init(struct pendant_storage *s);
enum pendant_storage_action pendant_storage_event(struct pendant_storage *s,
						   enum pendant_storage_event ev);
bool pendant_storage_seal_before_commit_ok(const struct pendant_storage *s);
const char *pendant_storage_state_name(enum pendant_storage_state state);

#endif /* PENDANT_STORAGE_FSM_H */
