/* SPDX-License-Identifier: Apache-2.0
 * Pendant power / battery telemetry firmware (clean BLE-only build).
 *
 * Diagnostics target for heat/power investigation:
 *   - no nRF7002 Wi-Fi / supplicant / RPU power at boot
 *   - no audio/Opus/HPKE stacks
 *   - read-only BQ27427 gauge sampling over I2C1
 *   - BLE GATT Battery Service + custom 32-byte telemetry notifications
 *   - CPU load permille + app uptime + net-core heartbeat in packet
 *   - USB CDC shell for local battery/telemetry/status inspection
 */
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/retention/bootmode.h>
#include <zephyr/usb/usb_device.h>

#include "battery.h"
#include "ble_telemetry.h"
#include "led.h"

extern void net_core_init(void);

static int cmd_recovery(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	int rc = bootmode_set(BOOT_MODE_TYPE_BOOTLOADER);

	if (rc != 0) {
		shell_error(sh, "bootmode_set failed: %d", rc);
		return rc;
	}
	shell_print(sh, "Boot mode set; rebooting into Pendant Bootloader recovery");
	k_sleep(K_MSEC(50));
	sys_reboot(SYS_REBOOT_COLD);
	return 0;
}

SHELL_CMD_REGISTER(recovery, NULL,
		   "Reboot into our loader USB serial recovery (2FE3:0110)",
		   cmd_recovery);

static int cmd_reboot(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	shell_print(sh, "Rebooting...");
	k_sleep(K_MSEC(50));
	sys_reboot(SYS_REBOOT_COLD);
	return 0;
}

SHELL_CMD_REGISTER(reboot, NULL, "Cold reboot the app core", cmd_reboot);

int main(void)
{
	printk("\nPENDANT_POWER_FW boot\n");
	led_init();
	battery_init();
	net_core_init();
	int ret = usb_enable(NULL);
	printk("PENDANT_POWER_FW: usb_enable=%d\n", ret);
	ble_telemetry_init();
	battery_start();
	for (;;) {
		k_sleep(K_SECONDS(5));
	}
	return 0;
}
