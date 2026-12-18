/* SPDX-License-Identifier: Apache-2.0
 * Read-only hardware truth probe for the clean moment profile.
 * Button P1.05 is configured input with pull-up only (never driven output).
 * RGB readiness uses the board PWM0 nodes; no guessed IMU/NAND/haptic pins
 * are touched.
 */
#include <errno.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/pwm.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>

#include "hwprobe.h"
#include "led.h"

static const struct gpio_dt_spec button = GPIO_DT_SPEC_GET(DT_NODELABEL(pendant_button), gpios);
static bool button_ready;

int hwprobe_init(void)
{
	if (!device_is_ready(button.port)) {
		button_ready = false;
		printk("HWPROBE button: gpio device not ready\n");
		return -ENODEV;
	}
	int rc = gpio_pin_configure_dt(&button, GPIO_INPUT | GPIO_PULL_UP);

	if (rc != 0) {
		button_ready = false;
		printk("HWPROBE button: configure failed rc=%d\n", rc);
		return rc;
	}
	button_ready = true;
	bool active_low = (button.dt_flags & GPIO_ACTIVE_LOW) != 0U;
	printk("HWPROBE button: ready pin=%s port=%s pin=%u active_low=%d\n",
	       "P1.05", button.port->name, (unsigned)button.pin,
	       active_low ? 1 : 0);
	return 0;
}

int hwprobe_read_button(bool *pressed)
{
	if (pressed == NULL) {
		return -EINVAL;
	}
	if (!button_ready) {
		return -ENODEV;
	}
	int v = gpio_pin_get_dt(&button);

	if (v < 0) {
		return v;
	}
	*pressed = (v > 0);
	return 0;
}

void hwprobe_report(struct shell *sh)
{
	bool pressed = false;
	int rc = hwprobe_read_button(&pressed);
	bool pwm_ready = device_is_ready(DEVICE_DT_GET(DT_NODELABEL(pwm0)));
	uint8_t rgb[3];

	led_get(rgb);
	shell_print(sh,
		    "HWPROBE button pin=P1.05 ready=%d pressed=%d active_low=1 rc=%d",
		    button_ready ? 1 : 0, pressed ? 1 : 0, rc);
	shell_print(sh,
		    "HWPROBE rgb pwm0_ready=%d red=P0.26 green=P0.27 blue=P0.25 current=%u,%u,%u (led <r g b|off> tests channels)",
		    pwm_ready ? 1 : 0, rgb[0], rgb[1], rgb[2]);
	shell_print(sh,
		    "HWPROBE unverified imu=none nand=none haptic=none (read-only; no guessed pins driven)");
}
