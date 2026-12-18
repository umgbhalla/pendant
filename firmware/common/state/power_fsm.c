/* SPDX-License-Identifier: Apache-2.0 */
#include <string.h>

#include "pendant/power_fsm.h"

static enum pendant_power_state classify(const struct pendant_power_sample *s)
{
	if (s->temp_c >= PENDANT_POWER_THERMAL_LIMIT_C) {
		return PENDANT_POWER_THERMAL_FAULT;
	}
	if (s->vbus && s->charging) {
		return PENDANT_POWER_CHARGING;
	}
	if (s->soc <= PENDANT_POWER_CRITICAL_SOC_PCT) {
		return PENDANT_POWER_CRITICAL_BATTERY;
	}
	if (s->soc <= PENDANT_POWER_LOW_SOC_PCT) {
		return PENDANT_POWER_LOW_BATTERY;
	}
	return PENDANT_POWER_BATTERY_OK;
}

void pendant_power_init(struct pendant_power *p)
{
	if (p == NULL) {
		return;
	}
	memset(p, 0, sizeof(*p));
	p->state = PENDANT_POWER_BATTERY_OK;
	p->soc = 100U;
}

enum pendant_power_action pendant_power_sample(struct pendant_power *p,
						const struct pendant_power_sample *s)
{
	if (p == NULL || s == NULL || !s->valid) {
		return PENDANT_POWER_ACT_NONE;
	}
	/* Always retain latest valid sample fields so wake/recover classify from
	 * current VBUS/SOC/temp rather than stale pre-standby/pre-fault values. */
	p->vbus = s->vbus;
	p->charging = s->charging;
	p->soc = s->soc;
	p->temp_c = s->temp_c;
	p->valid_samples++;

	if (p->state == PENDANT_POWER_THERMAL_FAULT) {
		/* Latched until explicit recover; latest cool sample is retained. */
		return PENDANT_POWER_ACT_NONE;
	}
	if (p->state == PENDANT_POWER_STANDBY) {
		if (s->temp_c >= PENDANT_POWER_THERMAL_LIMIT_C) {
			p->state = PENDANT_POWER_THERMAL_FAULT;
			return PENDANT_POWER_ACT_LATCH_THERMAL;
		}
		return PENDANT_POWER_ACT_NONE;
	}

	enum pendant_power_state old = p->state;
	enum pendant_power_state next = classify(s);

	if (next == PENDANT_POWER_THERMAL_FAULT) {
		p->state = PENDANT_POWER_THERMAL_FAULT;
		return PENDANT_POWER_ACT_LATCH_THERMAL;
	}
	p->state = next;
	if (next != old &&
	    (next == PENDANT_POWER_LOW_BATTERY ||
	     next == PENDANT_POWER_CRITICAL_BATTERY)) {
		return PENDANT_POWER_ACT_REQUEST_AUTO_SAVE;
	}
	return PENDANT_POWER_ACT_NONE;
}

enum pendant_power_action pendant_power_enter_standby(struct pendant_power *p)
{
	if (p == NULL || p->state == PENDANT_POWER_STANDBY ||
	    p->state == PENDANT_POWER_THERMAL_FAULT) {
		return PENDANT_POWER_ACT_NONE;
	}
	p->state = PENDANT_POWER_STANDBY;
	return PENDANT_POWER_ACT_ENTER_LOW_POWER;
}

static enum pendant_power_state classify_stored(const struct pendant_power *p)
{
	struct pendant_power_sample s = {
		.valid = true, .vbus = p->vbus, .charging = p->charging,
		.soc = p->soc, .temp_c = p->temp_c,
	};

	return classify(&s);
}

enum pendant_power_action pendant_power_wake(struct pendant_power *p)
{
	if (p == NULL || p->state != PENDANT_POWER_STANDBY) {
		return PENDANT_POWER_ACT_NONE;
	}
	enum pendant_power_state next = classify_stored(p);

	if (next == PENDANT_POWER_THERMAL_FAULT) {
		p->state = PENDANT_POWER_THERMAL_FAULT;
		return PENDANT_POWER_ACT_LATCH_THERMAL;
	}
	p->state = next;
	return PENDANT_POWER_ACT_WAKE;
}

enum pendant_power_action pendant_power_recover_thermal(struct pendant_power *p)
{
	if (p == NULL || p->state != PENDANT_POWER_THERMAL_FAULT) {
		return PENDANT_POWER_ACT_NONE;
	}
	enum pendant_power_state next = classify_stored(p);

	if (next == PENDANT_POWER_THERMAL_FAULT) {
		/* Latest valid sample is still at/above thermal limit: stay latched. */
		return PENDANT_POWER_ACT_NONE;
	}
	p->state = next;
	return PENDANT_POWER_ACT_RECOVER_THERMAL;
}

bool pendant_power_capture_allowed(const struct pendant_power *p)
{
	if (p == NULL) {
		return false;
	}
	switch (p->state) {
	case PENDANT_POWER_BATTERY_OK:
	case PENDANT_POWER_CHARGING:
	case PENDANT_POWER_LOW_BATTERY:
		return true;
	case PENDANT_POWER_CRITICAL_BATTERY:
	case PENDANT_POWER_THERMAL_FAULT:
	case PENDANT_POWER_STANDBY:
	default:
		return false;
	}
}

bool pendant_power_auto_save_required(const struct pendant_power *p)
{
	if (p == NULL) {
		return false;
	}
	return p->state == PENDANT_POWER_LOW_BATTERY ||
	       p->state == PENDANT_POWER_CRITICAL_BATTERY;
}

const char *pendant_power_state_name(enum pendant_power_state state)
{
	switch (state) {
	case PENDANT_POWER_BATTERY_OK:
		return "BATTERY_OK";
	case PENDANT_POWER_CHARGING:
		return "CHARGING";
	case PENDANT_POWER_LOW_BATTERY:
		return "LOW_BATTERY";
	case PENDANT_POWER_CRITICAL_BATTERY:
		return "CRITICAL_BATTERY";
	case PENDANT_POWER_THERMAL_FAULT:
		return "THERMAL_FAULT";
	case PENDANT_POWER_STANDBY:
		return "STANDBY";
	default:
		return "?";
	}
}
