/* SPDX-License-Identifier: Apache-2.0
 * Capture / recording state machine (hardware-agnostic).
 *
 * Explicit default: IDLE --tap--> MOMENT_REC. Tap during a session emits a
 * durable STAR request without pausing capture; hold saves/stops. Ambient is an
 * explicit opt-in event from IDLE only: slow visibly armed state, one hold to
 * pause/resume, or explicit disable to stop. Fault latches until recovery.
 */
#ifndef PENDANT_CAPTURE_FSM_H
#define PENDANT_CAPTURE_FSM_H

#include <stdbool.h>
#include <stdint.h>

enum pendant_capture_state {
	PENDANT_CAPTURE_IDLE = 0,
	PENDANT_CAPTURE_MOMENT_REC,
	PENDANT_CAPTURE_AMBIENT_ARMED,
	PENDANT_CAPTURE_PAUSED,
	PENDANT_CAPTURE_FAULT,
};

enum pendant_capture_event {
	PENDANT_CAP_EV_TAP = 1,
	PENDANT_CAP_EV_HOLD,
	PENDANT_CAP_EV_AMBIENT_ENABLE,
	PENDANT_CAP_EV_AMBIENT_DISABLE,
	PENDANT_CAP_EV_FAULT,
	PENDANT_CAP_EV_RECOVER_OK,
};

enum pendant_capture_action {
	PENDANT_CAP_ACT_NONE = 0,
	PENDANT_CAP_ACT_START_MOMENT,
	PENDANT_CAP_ACT_SAVE_MOMENT,
	PENDANT_CAP_ACT_WRITE_STAR,
	PENDANT_CAP_ACT_START_AMBIENT,
	PENDANT_CAP_ACT_PAUSE_AMBIENT,
	PENDANT_CAP_ACT_RESUME_AMBIENT,
	PENDANT_CAP_ACT_STOP_AMBIENT,
	PENDANT_CAP_ACT_FAULT_LATCH,
	PENDANT_CAP_ACT_RECOVER,
};

struct pendant_capture {
	enum pendant_capture_state state;
	uint32_t session_id;
	uint32_t star_count;
	uint32_t fault_count;
};

void pendant_capture_init(struct pendant_capture *c);
enum pendant_capture_action pendant_capture_event(struct pendant_capture *c,
						   enum pendant_capture_event ev);
bool pendant_capture_is_recording(const struct pendant_capture *c);
bool pendant_capture_is_visible(const struct pendant_capture *c);
const char *pendant_capture_state_name(enum pendant_capture_state state);

#endif /* PENDANT_CAPTURE_FSM_H */
