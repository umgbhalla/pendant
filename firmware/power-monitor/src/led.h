/* SPDX-License-Identifier: Apache-2.0 */
#ifndef PENDANT_POWER_LED_H
#define PENDANT_POWER_LED_H

#include <stdint.h>

void led_init(void);
int led_set(uint8_t red, uint8_t green, uint8_t blue);
void led_get(uint8_t rgb[3]);

#endif /* PENDANT_POWER_LED_H */
