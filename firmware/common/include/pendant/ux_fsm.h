/* SPDX-License-Identifier: Apache-2.0
 * User-facing feedback / LED policy (hardware-agnostic).
 *
 * Deterministic priority mapping from capture/power/storage/star/sync state to
 * a semantic LED pattern, plus button gesture classification (tap vs hold).
 * RGB mapping is a suggested default; profiles may adjust timing/brightness.
 */
#ifndef PENDANT_UX_FSM_H
#define PENDANT_UX_FSM_H

#include <stdbool.h>
#include <stdint.h>

#include "pendant/capture_fsm.h"
#include "pendant/power_fsm.h"

#define PENDANT_BUTTON_HOLD_MS 1500U

enum pendant_led_pattern {
	PENDANT_LED_OFF = 0,
	PENDANT_LED_MOMENT_GREEN_SOLID,
	PENDANT_LED_STAR_FLASH,
	PENDANT_LED_AMBIENT_BLUE_BREATH,
	PENDANT_LED_PAUSED_AMBER_SOLID,
	PENDANT_LED_CHARGING_WHITE_BREATH,
	PENDANT_LED_SYNC_CYAN_BLINK,
	PENDANT_LED_STORAGE_MAGENTA_BLINK,
	PENDANT_LED_LOW_BATTERY_AMBER_BLINK,
	PENDANT_LED_FAULT_RED_BLINK,
};

enum pendant_button_gesture {
	PENDANT_BUTTON_TAP = 0,
	PENDANT_BUTTON_HOLD,
};

struct pendant_ux_input {
	const struct pendant_capture *capture;
	enum pendant_power_state power;
	bool storage_full;
	bool storage_fault;
	bool syncing;
	bool star_flash;
	bool recovery_requested;
};

enum pendant_led_pattern pendant_ux_led(const struct pendant_ux_input *in);
void pendant_ux_led_rgb(enum pendant_led_pattern pattern, uint8_t out[3]);
const char *pendant_ux_led_name(enum pendant_led_pattern pattern);
enum pendant_button_gesture pendant_ux_classify_gesture(uint32_t held_ms);

#endif /* PENDANT_UX_FSM_H */
