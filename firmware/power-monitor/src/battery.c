/* SPDX-License-Identifier: Apache-2.0
 * Read-only BQ27427 battery telemetry on TWIM1 (SDA P1.06 / SCL P1.14,
 * address 0x55). No gauge configuration/seal/control writes.
 *
 * Register map (TI SLUUCD5B):
 *   0x04 Voltage             mV
 *   0x06 Flags               bit3 BAT_DET; error/POR bits invalidate sample
 *   0x10 AverageCurrent      signed mA, positive into battery
 *   0x1C StateOfCharge       %
 *   0x1E InternalTemperature 0.1 K
 * All multi-byte registers are little-endian on the I2C bus.
 */
#include <errno.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>

#include "battery.h"
#include "ble_telemetry.h"

#define REG_VOLTAGE   0x04U
#define REG_FLAGS     0x06U
#define REG_CURRENT   0x10U
#define REG_SOC       0x1CU
#define REG_TEMP      0x1EU

#define BATTERY_POLL_MS 2000U

static const struct i2c_dt_spec gauge = I2C_DT_SPEC_GET(DT_NODELABEL(bq27427));
static struct battery_sample last_sample;
static K_MUTEX_DEFINE(sample_lock);
static K_THREAD_STACK_DEFINE(battery_stack, 1536);
static struct k_thread battery_thread_data;
static bool battery_started;
static bool battery_ready;
static uint32_t sequence;
static uint32_t error_count;

static int read_u16(uint8_t reg, uint16_t *out)
{
	uint8_t buf[2] = {0};
	int rc = i2c_write_read_dt(&gauge, &reg, 1U, buf, sizeof(buf));

	if (rc < 0) {
		return rc;
	}
	*out = (uint16_t)buf[0] | ((uint16_t)buf[1] << 8);
	return 0;
}

static bool flags_valid(uint16_t f)
{
	/* BAT_DET set, and no POR/CFGUPDATE/thermal/error flags. */
	return (f & 0x0008U) != 0U && (f & 0xFC10U) == 0U;
}

int battery_poll(struct battery_sample *out)
{
	struct battery_sample s;
	uint16_t flags_a = 0U, flags_b = 0U, mv = 0U, temp = 0U, soc = 0U, cur = 0U;
	int rc;

	memset(&s, 0, sizeof(s));
	rc = read_u16(REG_FLAGS, &flags_a);
	if (rc == 0) {
		rc = read_u16(REG_VOLTAGE, &mv);
	}
	if (rc == 0) {
		rc = read_u16(REG_TEMP, &temp);
	}
	if (rc == 0) {
		rc = read_u16(REG_SOC, &soc);
	}
	if (rc == 0) {
		rc = read_u16(REG_CURRENT, &cur);
	}
	if (rc == 0) {
		rc = read_u16(REG_FLAGS, &flags_b);
	}
	s.uptime_ms = (uint64_t)k_uptime_get();
	s.seq = ++sequence;
	s.mv = mv;
	s.current_ma = (int16_t)cur;
	s.temp_0_1k = temp;
	s.soc = soc > 100U ? 100U : (uint8_t)soc;
	s.gauge_flags = flags_b;
	s.rc = rc;
	s.valid = rc == 0 && flags_valid(flags_a) && flags_valid(flags_b) &&
		  mv > 0U && mv <= 6000U && soc <= 100U &&
		  temp >= 2300U && temp <= 3700U;
	/* RePendant battery_power.c classification: valid, not full/discharging,
	 * average current in the expected charge window. */
	s.charging = s.valid && !(s.gauge_flags & 0x0201U) &&
		     s.current_ma >= 5 && s.current_ma <= 1000;
	if (rc != 0) {
		error_count++;
	}
	s.errors = error_count;

	k_mutex_lock(&sample_lock, K_FOREVER);
	last_sample = s;
	k_mutex_unlock(&sample_lock);

	if (out != NULL) {
		*out = s;
	}
	return rc;
}

void battery_get(struct battery_sample *out)
{
	if (out == NULL) {
		return;
	}
	k_mutex_lock(&sample_lock, K_FOREVER);
	*out = last_sample;
	k_mutex_unlock(&sample_lock);
}

void battery_init(void)
{
	memset(&last_sample, 0, sizeof(last_sample));
	battery_ready = device_is_ready(gauge.bus);
	if (!battery_ready) {
		printk("PENDANT_POWER: I2C bus not ready\n");
	} else {
		printk("PENDANT_POWER: BQ27427 read-only sampler on I2C %s addr=0x%02x\n",
		       gauge.bus->name, gauge.addr);
	}
}

static void battery_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	k_sleep(K_MSEC(500));
	for (;;) {
		struct battery_sample s;

		if (battery_ready) {
			(void)battery_poll(&s);
			ble_telemetry_on_battery(&s);
		}
		k_sleep(K_MSEC(BATTERY_POLL_MS));
	}
}

void battery_start(void)
{
	if (battery_started) {
		return;
	}
	k_thread_create(&battery_thread_data, battery_stack,
			K_THREAD_STACK_SIZEOF(battery_stack), battery_thread,
			NULL, NULL, NULL, 12, 0, K_NO_WAIT);
	k_thread_name_set(&battery_thread_data, "battery");
	battery_started = true;
}

static int cmd_battery(const struct shell *sh, size_t argc, char **argv)
{
	bool force = false;

	if (argc > 2 || (argc == 2 && strcmp(argv[1], "read") != 0)) {
		shell_print(sh, "usage: battery [read]");
		return -EINVAL;
	}
	force = argc == 2;
	if (force) {
		(void)battery_poll(NULL);
	}
	struct battery_sample s;

	battery_get(&s);
	shell_print(sh,
		    "BATTERY seq=%u uptime_ms=%llu valid=%d charging=%d rc=%d mv=%u current_ma=%d temp_0_1k=%u temp_c=%d soc=%u flags=0x%04x errors=%u",
		    s.seq, (unsigned long long)s.uptime_ms, s.valid, s.charging,
		    s.rc, s.mv, s.current_ma, s.temp_0_1k,
		    (int)((int)s.temp_0_1k / 10 - 273), s.soc,
		    s.gauge_flags, s.errors);
	return 0;
}

SHELL_CMD_REGISTER(battery, NULL,
		   "Show read-only BQ27427 battery telemetry: battery [read]",
		   cmd_battery);
