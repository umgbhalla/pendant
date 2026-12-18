/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PENDANT_POWER_BLE_TELEMETRY_H
#define PENDANT_POWER_BLE_TELEMETRY_H

#include <stdbool.h>
#include <stdint.h>

#include "battery.h"

void ble_telemetry_init(void);
bool ble_telemetry_ready(void);
void ble_telemetry_on_battery(const struct battery_sample *s);

/* Packed telemetry packet (little-endian, 32 bytes) shared with host logger. */
#define PENDANT_TELEMETRY_PKT_LEN 32U
void ble_telemetry_pack(const struct battery_sample *s, uint8_t out[PENDANT_TELEMETRY_PKT_LEN]);

#endif /* PENDANT_POWER_BLE_TELEMETRY_H */
