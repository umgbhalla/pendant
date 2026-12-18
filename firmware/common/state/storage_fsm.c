/* SPDX-License-Identifier: Apache-2.0 */
#include <string.h>

#include "pendant/storage_fsm.h"

static enum pendant_storage_action latch_fault(struct pendant_storage *s)
{
	/* A fault always drops transient plaintext and any uncommitted sealed
	 * candidate; only a successful commit may survive. */
	if (s->plaintext_present || s->sealed_present) {
		s->dropped_segments++;
	}
	s->plaintext_present = false;
	s->sealed_present = false;
	s->plaintext_committed = false;
	s->fault_count++;
	s->state = PENDANT_STORAGE_FAULT;
	return PENDANT_STORAGE_ACT_FAULT_LATCH;
}

void pendant_storage_init(struct pendant_storage *s)
{
	if (s == NULL) {
		return;
	}
	memset(s, 0, sizeof(*s));
	s->state = PENDANT_STORAGE_IDLE;
}

enum pendant_storage_action pendant_storage_event(struct pendant_storage *s,
						   enum pendant_storage_event ev)
{
	if (s == NULL) {
		return PENDANT_STORAGE_ACT_NONE;
	}

	if (ev == PENDANT_STORAGE_EV_FAULT) {
		if (s->state == PENDANT_STORAGE_FAULT) {
			return PENDANT_STORAGE_ACT_NONE;
		}
		return latch_fault(s);
	}

	if (s->state == PENDANT_STORAGE_FAULT) {
		if (ev == PENDANT_STORAGE_EV_RECOVER_OK) {
			s->state = PENDANT_STORAGE_IDLE;
			return PENDANT_STORAGE_ACT_RECOVER;
		}
		return PENDANT_STORAGE_ACT_NONE;
	}

	switch (s->state) {
	case PENDANT_STORAGE_IDLE:
		if (ev == PENDANT_STORAGE_EV_BEGIN_SEGMENT) {
			s->plaintext_present = true;
			s->sealed_present = false;
			s->plaintext_committed = false;
			s->state = PENDANT_STORAGE_ACQUIRING;
			return PENDANT_STORAGE_ACT_NONE;
		}
		return PENDANT_STORAGE_ACT_NONE;

	case PENDANT_STORAGE_ACQUIRING:
		if (ev == PENDANT_STORAGE_EV_SEGMENT_READY) {
			s->state = PENDANT_STORAGE_SEALING;
			return PENDANT_STORAGE_ACT_SEAL;
		}
		if (ev == PENDANT_STORAGE_EV_ABORT) {
			s->plaintext_present = false;
			s->sealed_present = false;
			s->dropped_segments++;
			s->state = PENDANT_STORAGE_IDLE;
			return PENDANT_STORAGE_ACT_DROP_PLAINTEXT;
		}
		return PENDANT_STORAGE_ACT_NONE;

	case PENDANT_STORAGE_SEALING:
		if (ev == PENDANT_STORAGE_EV_SEAL_OK) {
			/* Sealed container is now the only committed candidate; drop
			 * the transient plaintext image before commit. */
			s->plaintext_present = false;
			s->sealed_present = true;
			s->state = PENDANT_STORAGE_COMMITTING;
			return PENDANT_STORAGE_ACT_COMMIT_SEALED;
		}
		if (ev == PENDANT_STORAGE_EV_SEAL_FAIL) {
			return latch_fault(s); /* drops plaintext, never commits */
		}
		if (ev == PENDANT_STORAGE_EV_ABORT) {
			s->plaintext_present = false;
			s->sealed_present = false;
			s->dropped_segments++;
			s->state = PENDANT_STORAGE_IDLE;
			return PENDANT_STORAGE_ACT_DROP_PLAINTEXT;
		}
		return PENDANT_STORAGE_ACT_NONE;

	case PENDANT_STORAGE_COMMITTING:
		if (ev == PENDANT_STORAGE_EV_COMMIT_OK) {
			if (s->plaintext_present || !s->sealed_present ||
			    s->plaintext_committed) {
				return latch_fault(s);
			}
			s->sealed_present = false;
			s->committed_segments++;
			s->state = PENDANT_STORAGE_IDLE;
			return PENDANT_STORAGE_ACT_INDEX_SEALED;
		}
		if (ev == PENDANT_STORAGE_EV_COMMIT_FAIL) {
			return latch_fault(s);
		}
		return PENDANT_STORAGE_ACT_NONE;

	case PENDANT_STORAGE_FAULT:
	default:
		return PENDANT_STORAGE_ACT_NONE;
	}
}

bool pendant_storage_seal_before_commit_ok(const struct pendant_storage *s)
{
	if (s == NULL) {
		return false;
	}
	if (s->plaintext_committed) {
		return false;
	}
	switch (s->state) {
	case PENDANT_STORAGE_ACQUIRING:
	case PENDANT_STORAGE_SEALING:
		/* Transient RAM plaintext is allowed until seal completes. */
		return true;
	case PENDANT_STORAGE_COMMITTING:
		return !s->plaintext_present && s->sealed_present;
	case PENDANT_STORAGE_IDLE:
	case PENDANT_STORAGE_FAULT:
	default:
		return !s->plaintext_present;
	}
}

const char *pendant_storage_state_name(enum pendant_storage_state state)
{
	switch (state) {
	case PENDANT_STORAGE_IDLE:
		return "IDLE";
	case PENDANT_STORAGE_ACQUIRING:
		return "ACQUIRING";
	case PENDANT_STORAGE_SEALING:
		return "SEALING";
	case PENDANT_STORAGE_COMMITTING:
		return "COMMITTING";
	case PENDANT_STORAGE_FAULT:
		return "FAULT";
	default:
		return "?";
	}
}
