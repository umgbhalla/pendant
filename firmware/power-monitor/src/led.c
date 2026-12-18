/* SPDX-License-Identifier: Apache-2.0
 * RGB LED PWM control for the clean power-monitor firmware.
 * Board PWM0: CH0=red P0.26, CH1=green P0.27, CH2=blue P0.25 (500 us period).
 */
#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/pwm.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>

#include "led.h"

static const struct pwm_dt_spec led_red = PWM_DT_SPEC_GET(DT_NODELABEL(pendant_red));
static const struct pwm_dt_spec led_green = PWM_DT_SPEC_GET(DT_NODELABEL(pendant_green));
static const struct pwm_dt_spec led_blue = PWM_DT_SPEC_GET(DT_NODELABEL(pendant_blue));
static bool led_ready;
static uint8_t current_rgb[3];

static int set_channel(const struct pwm_dt_spec *spec, uint8_t level)
{
	uint32_t pulse = (uint32_t)(((uint64_t)spec->period * level) / 255U);

	return pwm_set_pulse_dt(spec, pulse);
}

void led_init(void)
{
	bool ok = device_is_ready(led_red.dev) && device_is_ready(led_green.dev) &&
		  device_is_ready(led_blue.dev);

	if (!ok) {
		printk("PENDANT_POWER: LED PWM devices not ready\n");
		led_ready = false;
		return;
	}
	led_ready = true;
	(void)led_set(0, 0, 0);
	printk("PENDANT_POWER: RGB LED PWM ready (red P0.26/green P0.27/blue P0.25)\n");
}

int led_set(uint8_t red, uint8_t green, uint8_t blue)
{
	int rc;

	if (!led_ready) {
		return -ENODEV;
	}
	rc = set_channel(&led_red, red);
	if (rc != 0) {
		return rc;
	}
	rc = set_channel(&led_green, green);
	if (rc != 0) {
		return rc;
	}
	rc = set_channel(&led_blue, blue);
	if (rc != 0) {
		return rc;
	}
	current_rgb[0] = red;
	current_rgb[1] = green;
	current_rgb[2] = blue;
	return 0;
}

void led_get(uint8_t rgb[3])
{
	if (rgb == NULL) {
		return;
	}
	rgb[0] = current_rgb[0];
	rgb[1] = current_rgb[1];
	rgb[2] = current_rgb[2];
}

static bool parse_level(const char *s, uint8_t *out)
{
	char *end = NULL;
	unsigned long v = strtoul(s, &end, 10);

	if (end == s || *end != '\0' || v > 255UL) {
		return false;
	}
	*out = (uint8_t)v;
	return true;
}

static int cmd_led(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 1) {
		uint8_t rgb[3];

		led_get(rgb);
		shell_print(sh, "LED r=%u g=%u b=%u ready=%d",
			    rgb[0], rgb[1], rgb[2], led_ready);
		return 0;
	}
	if (argc == 2 && strcmp(argv[1], "off") == 0) {
		int rc = led_set(0, 0, 0);

		shell_print(sh, "LED off rc=%d", rc);
		return rc;
	}
	if (argc != 4) {
		shell_print(sh, "usage: led [r g b | off]  (0..255)");
		return -EINVAL;
	}
	uint8_t r, g, b;

	if (!parse_level(argv[1], &r) || !parse_level(argv[2], &g) ||
	    !parse_level(argv[3], &b)) {
		shell_error(sh, "led: levels must be 0..255");
		return -EINVAL;
	}
	int rc = led_set(r, g, b);

	shell_print(sh, "LED r=%u g=%u b=%u rc=%d", r, g, b, rc);
	return rc;
}

SHELL_CMD_REGISTER(led, NULL,
		   "Control RGB LED: led [r g b | off] (0..255)", cmd_led);
