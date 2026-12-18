/* SPDX-License-Identifier: Apache-2.0 */
#include <string.h>

#include "pendant/capture_fsm.h"
#include "pendant/features.h"

static enum pendant_capture_action latch_fault(struct pendant_capture *c)
{
	c->state = PENDANT_CAPTURE_FAULT;
	c->fault_count++;
	return PENDANT_CAP_ACT_FAULT_LATCH;
}

void pendant_capture_init(struct pendant_capture *c)
{
	if (c == NULL) {
		return;
	}
	memset(c, 0, sizeof(*c));
	c->state = PENDANT_CAPTURE_IDLE;
}

enum pendant_capture_action pendant_capture_event(struct pendant_capture *c,
						   enum pendant_capture_event ev)
{
	if (c == NULL) {
		return PENDANT_CAP_ACT_NONE;
	}

	/* Fault can latch from any non-fault state and blocks all capture events
	 * until explicit recovery. */
	if (ev == PENDANT_CAP_EV_FAULT) {
		if (c->state == PENDANT_CAPTURE_FAULT) {
			return PENDANT_CAP_ACT_NONE;
		}
		return latch_fault(c);
	}
	if (c->state == PENDANT_CAPTURE_FAULT) {
		if (ev == PENDANT_CAP_EV_RECOVER_OK) {
			c->state = PENDANT_CAPTURE_IDLE;
			return PENDANT_CAP_ACT_RECOVER;
		}
		return PENDANT_CAP_ACT_NONE;
	}

	switch (c->state) {
	case PENDANT_CAPTURE_IDLE:
#if PENDANT_FEATURE_MOMENT_CAPTURE
		if (ev == PENDANT_CAP_EV_TAP) {
			c->session_id++;
			c->state = PENDANT_CAPTURE_MOMENT_REC;
			return PENDANT_CAP_ACT_START_MOMENT;
		}
#endif
#if PENDANT_FEATURE_AMBIENT_CAPTURE
		if (ev == PENDANT_CAP_EV_AMBIENT_ENABLE) {
			c->session_id++;
			c->state = PENDANT_CAPTURE_AMBIENT_ARMED;
			return PENDANT_CAP_ACT_START_AMBIENT;
		}
#endif
		return PENDANT_CAP_ACT_NONE;

	case PENDANT_CAPTURE_MOMENT_REC:
		if (ev == PENDANT_CAP_EV_TAP) {
#if PENDANT_FEATURE_DURABLE_STARS
			c->star_count++;
			return PENDANT_CAP_ACT_WRITE_STAR;
#else
			return PENDANT_CAP_ACT_NONE;
#endif
		}
		if (ev == PENDANT_CAP_EV_HOLD) {
			c->state = PENDANT_CAPTURE_IDLE;
			return PENDANT_CAP_ACT_SAVE_MOMENT;
		}
		return PENDANT_CAP_ACT_NONE;

	case PENDANT_CAPTURE_AMBIENT_ARMED:
		if (ev == PENDANT_CAP_EV_TAP) {
#if PENDANT_FEATURE_DURABLE_STARS
			c->star_count++;
			return PENDANT_CAP_ACT_WRITE_STAR;
#else
			return PENDANT_CAP_ACT_NONE;
#endif
		}
		if (ev == PENDANT_CAP_EV_HOLD) {
			c->state = PENDANT_CAPTURE_PAUSED;
			return PENDANT_CAP_ACT_PAUSE_AMBIENT;
		}
		if (ev == PENDANT_CAP_EV_AMBIENT_DISABLE) {
			c->state = PENDANT_CAPTURE_IDLE;
			return PENDANT_CAP_ACT_STOP_AMBIENT;
		}
		return PENDANT_CAP_ACT_NONE;

	case PENDANT_CAPTURE_PAUSED:
		if (ev == PENDANT_CAP_EV_HOLD) {
			c->state = PENDANT_CAPTURE_AMBIENT_ARMED;
			return PENDANT_CAP_ACT_RESUME_AMBIENT;
		}
		if (ev == PENDANT_CAP_EV_AMBIENT_DISABLE) {
			c->state = PENDANT_CAPTURE_IDLE;
			return PENDANT_CAP_ACT_STOP_AMBIENT;
		}
		return PENDANT_CAP_ACT_NONE;

	case PENDANT_CAPTURE_FAULT:
	default:
		return PENDANT_CAP_ACT_NONE;
	}
}

bool pendant_capture_is_recording(const struct pendant_capture *c)
{
	if (c == NULL) {
		return false;
	}
	return c->state == PENDANT_CAPTURE_MOMENT_REC ||
	       c->state == PENDANT_CAPTURE_AMBIENT_ARMED;
}

bool pendant_capture_is_visible(const struct pendant_capture *c)
{
	if (c == NULL) {
		return false;
	}
	return c->state != PENDANT_CAPTURE_IDLE;
}

const char *pendant_capture_state_name(enum pendant_capture_state state)
{
	switch (state) {
	case PENDANT_CAPTURE_IDLE:
		return "IDLE";
	case PENDANT_CAPTURE_MOMENT_REC:
		return "MOMENT_REC";
	case PENDANT_CAPTURE_AMBIENT_ARMED:
		return "AMBIENT_ARMED";
	case PENDANT_CAPTURE_PAUSED:
		return "PAUSED";
	case PENDANT_CAPTURE_FAULT:
		return "FAULT";
	default:
		return "?";
	}
}
