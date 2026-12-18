/* SPDX-License-Identifier: Apache-2.0
 * Read-only BQ27427 fuel-gauge sampler for the power telemetry firmware.
 */
#ifndef PENDANT_POWER_BATTERY_H
#define PENDANT_POWER_BATTERY_H

#include <stdbool.h>
#include <stdint.h>

struct battery_sample {
	uint32_t seq;
	uint64_t uptime_ms;
	uint16_t mv;
	int16_t current_ma; /* positive = into battery/charging */
	uint16_t temp_0_1k; /* TI internal temp, 0.1 K */
	uint8_t soc;        /* percent */
	uint16_t gauge_flags;
	bool valid;
	bool charging;
	int rc;
	uint32_t errors;
};

void battery_init(void);
void battery_start(void);
int battery_poll(struct battery_sample *out);
void battery_get(struct battery_sample *out);

#endif /* PENDANT_POWER_BATTERY_H */
