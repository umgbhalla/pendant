/* SPDX-License-Identifier: Apache-2.0
 * Power / battery / thermal policy state machine (hardware-agnostic).
 *
 * Inputs are validated battery-gauge samples. Policy:
 *   - charging over VBUS while cool -> CHARGING
 *   - on-battery SOC <= 10% -> LOW_BATTERY (auto-save required, capture allowed)
 *   - on-battery SOC <= 3%  -> CRITICAL_BATTERY (auto-save required, stop capture)
 *   - temperature >= 45 C  -> THERMAL_FAULT (latched until recover_thermal)
 *   - explicit standby / wake transitions; thermal fault blocks standby
 */
#ifndef PENDANT_POWER_FSM_H
#define PENDANT_POWER_FSM_H

#include <stdbool.h>
#include <stdint.h>

#define PENDANT_POWER_LOW_SOC_PCT       10U
#define PENDANT_POWER_CRITICAL_SOC_PCT  3U
#define PENDANT_POWER_THERMAL_LIMIT_C   45

enum pendant_power_state {
	PENDANT_POWER_BATTERY_OK = 0,
	PENDANT_POWER_CHARGING,
	PENDANT_POWER_LOW_BATTERY,
	PENDANT_POWER_CRITICAL_BATTERY,
	PENDANT_POWER_THERMAL_FAULT,
	PENDANT_POWER_STANDBY,
};

struct pendant_power_sample {
	bool valid;
	bool vbus;
	bool charging;
	int16_t current_ma;
	uint8_t soc;
	int16_t temp_c;
};

enum pendant_power_action {
	PENDANT_POWER_ACT_NONE = 0,
	PENDANT_POWER_ACT_ENTER_LOW_POWER,
	PENDANT_POWER_ACT_WAKE,
	PENDANT_POWER_ACT_LATCH_THERMAL,
	PENDANT_POWER_ACT_RECOVER_THERMAL,
	PENDANT_POWER_ACT_REQUEST_AUTO_SAVE,
};

struct pendant_power {
	enum pendant_power_state state;
	bool vbus;
	bool charging;
	uint8_t soc;
	int16_t temp_c;
	uint32_t valid_samples;
};

void pendant_power_init(struct pendant_power *p);
enum pendant_power_action pendant_power_sample(struct pendant_power *p,
						const struct pendant_power_sample *s);
enum pendant_power_action pendant_power_enter_standby(struct pendant_power *p);
enum pendant_power_action pendant_power_wake(struct pendant_power *p);
enum pendant_power_action pendant_power_recover_thermal(struct pendant_power *p);
bool pendant_power_capture_allowed(const struct pendant_power *p);
bool pendant_power_auto_save_required(const struct pendant_power *p);
const char *pendant_power_state_name(enum pendant_power_state state);

#endif /* PENDANT_POWER_FSM_H */
