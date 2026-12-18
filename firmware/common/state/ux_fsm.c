/* SPDX-License-Identifier: Apache-2.0 */
#include <stddef.h>

#include "pendant/ux_fsm.h"

enum pendant_led_pattern pendant_ux_led(const struct pendant_ux_input *in)
{
	if (in == NULL) {
		return PENDANT_LED_FAULT_RED_BLINK;
	}

	/* Safety/attention states outrank capture/status indicators. */
	if (in->recovery_requested || in->storage_fault ||
	    in->power == PENDANT_POWER_THERMAL_FAULT ||
	    (in->capture != NULL &&
	     in->capture->state == PENDANT_CAPTURE_FAULT)) {
		return PENDANT_LED_FAULT_RED_BLINK;
	}
	if (in->power == PENDANT_POWER_LOW_BATTERY ||
	    in->power == PENDANT_POWER_CRITICAL_BATTERY) {
		return PENDANT_LED_LOW_BATTERY_AMBER_BLINK;
	}
	if (in->storage_full) {
		return PENDANT_LED_STORAGE_MAGENTA_BLINK;
	}
	if (in->star_flash) {
		return PENDANT_LED_STAR_FLASH;
	}
	if (in->syncing) {
		return PENDANT_LED_SYNC_CYAN_BLINK;
	}

	if (in->capture != NULL) {
		switch (in->capture->state) {
		case PENDANT_CAPTURE_MOMENT_REC:
			return PENDANT_LED_MOMENT_GREEN_SOLID;
		case PENDANT_CAPTURE_AMBIENT_ARMED:
			return PENDANT_LED_AMBIENT_BLUE_BREATH;
		case PENDANT_CAPTURE_PAUSED:
			return PENDANT_LED_PAUSED_AMBER_SOLID;
		case PENDANT_CAPTURE_IDLE:
		case PENDANT_CAPTURE_FAULT:
		default:
			break;
		}
	}
	if (in->power == PENDANT_POWER_CHARGING) {
		return PENDANT_LED_CHARGING_WHITE_BREATH;
	}
	return PENDANT_LED_OFF;
}

void pendant_ux_led_rgb(enum pendant_led_pattern pattern, uint8_t out[3])
{
	if (out == NULL) {
		return;
	}
	switch (pattern) {
	case PENDANT_LED_MOMENT_GREEN_SOLID:
		out[0] = 0U; out[1] = 255U; out[2] = 0U;
		break;
	case PENDANT_LED_STAR_FLASH:
		out[0] = 255U; out[1] = 255U; out[2] = 255U;
		break;
	case PENDANT_LED_AMBIENT_BLUE_BREATH:
		out[0] = 0U; out[1] = 0U; out[2] = 64U;
		break;
	case PENDANT_LED_PAUSED_AMBER_SOLID:
		out[0] = 255U; out[1] = 128U; out[2] = 0U;
		break;
	case PENDANT_LED_CHARGING_WHITE_BREATH:
		out[0] = 32U; out[1] = 32U; out[2] = 32U;
		break;
	case PENDANT_LED_SYNC_CYAN_BLINK:
		out[0] = 0U; out[1] = 128U; out[2] = 128U;
		break;
	case PENDANT_LED_STORAGE_MAGENTA_BLINK:
		out[0] = 128U; out[1] = 0U; out[2] = 128U;
		break;
	case PENDANT_LED_LOW_BATTERY_AMBER_BLINK:
		out[0] = 255U; out[1] = 64U; out[2] = 0U;
		break;
	case PENDANT_LED_FAULT_RED_BLINK:
		out[0] = 255U; out[1] = 0U; out[2] = 0U;
		break;
	case PENDANT_LED_OFF:
	default:
		out[0] = 0U; out[1] = 0U; out[2] = 0U;
		break;
	}
}

const char *pendant_ux_led_name(enum pendant_led_pattern pattern)
{
	switch (pattern) {
	case PENDANT_LED_OFF:
		return "OFF";
	case PENDANT_LED_MOMENT_GREEN_SOLID:
		return "MOMENT_GREEN_SOLID";
	case PENDANT_LED_STAR_FLASH:
		return "STAR_FLASH";
	case PENDANT_LED_AMBIENT_BLUE_BREATH:
		return "AMBIENT_BLUE_BREATH";
	case PENDANT_LED_PAUSED_AMBER_SOLID:
		return "PAUSED_AMBER_SOLID";
	case PENDANT_LED_CHARGING_WHITE_BREATH:
		return "CHARGING_WHITE_BREATH";
	case PENDANT_LED_SYNC_CYAN_BLINK:
		return "SYNC_CYAN_BLINK";
	case PENDANT_LED_STORAGE_MAGENTA_BLINK:
		return "STORAGE_MAGENTA_BLINK";
	case PENDANT_LED_LOW_BATTERY_AMBER_BLINK:
		return "LOW_BATTERY_AMBER_BLINK";
	case PENDANT_LED_FAULT_RED_BLINK:
		return "FAULT_RED_BLINK";
	default:
		return "?";
	}
}

enum pendant_button_gesture pendant_ux_classify_gesture(uint32_t held_ms)
{
	return held_ms >= PENDANT_BUTTON_HOLD_MS ? PENDANT_BUTTON_HOLD
						 : PENDANT_BUTTON_TAP;
}
