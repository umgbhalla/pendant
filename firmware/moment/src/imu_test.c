/* SPDX-License-Identifier: Apache-2.0
 * Compile-gated LSM6DSM/LSM6DSL-family IMU bring-up test commands.
 *
 * The IMU shares I2C1 with the BQ27427 fuel gauge (SDA P1.06 / SCL P1.14)
 * at 7-bit address 0x6A. All register accesses here are raw I2C, matching the
 * battery.c style: no Zephyr sensor driver, no config writes outside the IMU.
 * This file is only compiled into a test image (PENDANT_IMU_TEST=1).
 */
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/drivers/i2c.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/util.h>

#include "led.h"
#include "imu_test.h"
#ifdef PENDANT_UX_TEST
#include "ux_test.h"
#endif

/* LSM6DSM datasheet (DocID028165 Rev 7) register map. */
#define IMU_REG_FIFO_CTRL1       0x06
#define IMU_REG_FIFO_CTRL2       0x07
#define IMU_REG_FIFO_CTRL3       0x08
#define IMU_REG_FIFO_CTRL4       0x09
#define IMU_REG_FIFO_CTRL5       0x0A
#define IMU_REG_DRDY_PULSE_CFG   0x0B
#define IMU_REG_INT1_CTRL        0x0D
#define IMU_REG_INT2_CTRL        0x0E
#define IMU_REG_WHO_AM_I         0x0F
#define IMU_REG_CTRL1_XL         0x10
#define IMU_REG_CTRL2_G          0x11
#define IMU_REG_CTRL3_C          0x12
#define IMU_REG_CTRL4_C          0x13
#define IMU_REG_CTRL5_C          0x14
#define IMU_REG_CTRL6_C          0x15
#define IMU_REG_CTRL7_G          0x16
#define IMU_REG_CTRL8_XL         0x17
#define IMU_REG_CTRL9_XL         0x18
#define IMU_REG_CTRL10_C         0x19
#define IMU_REG_MASTER_CONFIG    0x1A
#define IMU_REG_WAKE_UP_SRC      0x1B
#define IMU_REG_TAP_SRC          0x1C
#define IMU_REG_D6D_SRC          0x1D
#define IMU_REG_STATUS_REG       0x1E
#define IMU_REG_OUT_TEMP_L       0x20
#define IMU_REG_OUTX_L_G         0x22
#define IMU_REG_OUTX_L_XL        0x28
#define IMU_REG_FIFO_STATUS1     0x3A
#define IMU_REG_FIFO_STATUS2     0x3B
#define IMU_REG_FIFO_STATUS3     0x3C
#define IMU_REG_FIFO_STATUS4     0x3D
#define IMU_REG_FIFO_DATA_OUT_L  0x3E
#define IMU_REG_FIFO_DATA_OUT_H  0x3F
#define IMU_REG_FUNC_SRC1        0x53
#define IMU_REG_FUNC_SRC2        0x54
#define IMU_REG_TAP_CFG          0x58
#define IMU_REG_TAP_THS_6D       0x59
#define IMU_REG_INT_DUR2         0x5A
#define IMU_REG_WAKE_UP_THS      0x5B
#define IMU_REG_WAKE_UP_DUR      0x5C
#define IMU_REG_FREE_FALL        0x5D
#define IMU_REG_MD1_CFG          0x5E
#define IMU_REG_MD2_CFG          0x5F

#define IMU_WHO_AM_I_VAL         0x6A

/* CTRL1_XL: ODR_XL = 0100 (104 Hz), FS_XL = 00 (+-2 g). */
#define IMU_CTRL1_XL_104HZ_2G    0x40
/* CTRL2_G: ODR_G = 0100 (104 Hz), FS_G = 00 (+-250 dps). */
#define IMU_CTRL2_G_104HZ_250    0x40
/* CTRL3_C: BDU + IF_INC. */
#define IMU_CTRL3_C_BDU_IF_INC   0x44

#define IMU_ACCEL_LSB_MG_X1000   61    /* 0.061 mg/LSB for +-2 g */
#define IMU_GYRO_LSB_MDPS_X100   875   /* 8.75 mdps/LSB for +-250 dps */

static const struct i2c_dt_spec imu = I2C_DT_SPEC_GET(DT_NODELABEL(pendant_imu));
static const struct device *const gpio_p0 =
	DEVICE_DT_GET(DT_NODELABEL(gpio0));
static const struct device *const gpio_p1 =
	DEVICE_DT_GET(DT_NODELABEL(gpio1));

extern bool pendant_moment_audio_busy(void);

#define IMU_REC_DRAIN_MS       100U
#define IMU_REC_BATCH_SAMPLES  10U

static int imu_rd(uint8_t reg, uint8_t *val)
{
	return i2c_write_read_dt(&imu, &reg, 1U, val, 1U);
}

static int imu_wr(uint8_t reg, uint8_t val)
{
	uint8_t buf[2] = { reg, val };

	return i2c_write_dt(&imu, buf, sizeof(buf));
}

static int imu_read_block(uint8_t reg, uint8_t *buf, size_t len)
{
	return i2c_write_read_dt(&imu, &reg, 1U, buf, len);
}

static int16_t le16s(const uint8_t *p)
{
	return (int16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static bool parse_u32(const char *s, uint32_t *out)
{
	char *end = NULL;
	unsigned long v = strtoul(s, &end, 0);

	if (end == s || *end != '\0') {
		return false;
	}
	*out = (uint32_t)v;
	return true;
}

static int imu_configure_default(void)
{
	int rc;

	rc = imu_wr(IMU_REG_CTRL3_C, IMU_CTRL3_C_BDU_IF_INC);
	if (rc == 0) {
		rc = imu_wr(IMU_REG_FIFO_CTRL5, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_DRDY_PULSE_CFG, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_CTRL10_C, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_CTRL6_C, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_CTRL7_G, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_CTRL9_XL, 0xE0);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_TAP_CFG, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_MD1_CFG, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_MD2_CFG, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_INT1_CTRL, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_INT2_CTRL, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_CTRL1_XL, IMU_CTRL1_XL_104HZ_2G);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_CTRL2_G, IMU_CTRL2_G_104HZ_250);
	}
	return rc;
}

static int imu_wait_ready(uint8_t mask, uint32_t timeout_ms, uint8_t *status)
{
	int64_t end = k_uptime_get() + timeout_ms;
	int rc;

	for (;;) {
		rc = imu_rd(IMU_REG_STATUS_REG, status);
		if (rc != 0) {
			return rc;
		}
		if ((*status & mask) == mask) {
			return 0;
		}
		if (k_uptime_get() >= end) {
			return -EAGAIN;
		}
		k_sleep(K_MSEC(1));
	}
}

static void imu_print_sample(const struct shell *sh, uint32_t seq,
			     uint8_t status, const uint8_t *buf)
{
	int16_t temp_raw = le16s(&buf[0]);
	int32_t temp_mc = 25000 + ((int32_t)temp_raw * 1000) / 256;
	int32_t temp_frac = (temp_mc < 0 ? -temp_mc : temp_mc) % 1000;
	/* OUT_TEMP_L at 0x20, gyro at 0x22, accel at 0x28. */
	int16_t gx = le16s(&buf[2]);
	int16_t gy = le16s(&buf[4]);
	int16_t gz = le16s(&buf[6]);
	int16_t ax = le16s(&buf[8]);
	int16_t ay = le16s(&buf[10]);
	int16_t az = le16s(&buf[12]);
	int32_t amg_x = ((int32_t)ax * IMU_ACCEL_LSB_MG_X1000) / 1000;
	int32_t amg_y = ((int32_t)ay * IMU_ACCEL_LSB_MG_X1000) / 1000;
	int32_t amg_z = ((int32_t)az * IMU_ACCEL_LSB_MG_X1000) / 1000;
	int32_t gmd_x = ((int32_t)gx * IMU_GYRO_LSB_MDPS_X100) / 100;
	int32_t gmd_y = ((int32_t)gy * IMU_GYRO_LSB_MDPS_X100) / 100;
	int32_t gmd_z = ((int32_t)gz * IMU_GYRO_LSB_MDPS_X100) / 100;

	shell_print(sh,
		    "IMU_READ seq=%u status=0x%02x t_c=%d.%03d ax_mg=%d ay_mg=%d az_mg=%d gx_mdps=%d gy_mdps=%d gz_mdps=%d",
		    seq, status, temp_mc / 1000, temp_frac,
		    amg_x, amg_y, amg_z, gmd_x, gmd_y, gmd_z);
}

static int imu_read_one(const struct shell *sh, uint32_t seq)
{
	uint8_t status = 0;
	uint8_t buf[14];
	int rc;

	rc = imu_wait_ready(0x03, 200, &status);
	if (rc != 0) {
		shell_error(sh, "IMU data not ready status=0x%02x rc=%d",
			    status, rc);
		return rc;
	}
	rc = imu_read_block(IMU_REG_OUT_TEMP_L, buf, sizeof(buf));
	if (rc != 0) {
		shell_error(sh, "IMU burst read failed rc=%d", rc);
		return rc;
	}
	imu_print_sample(sh, seq, status, buf);
	return 0;
}

static int imu_cmd_info(const struct shell *sh)
{
	static const struct {
		const char *name;
		uint8_t reg;
	} regs[] = {
		{ "WHO_AM_I", IMU_REG_WHO_AM_I },
		{ "CTRL1_XL", IMU_REG_CTRL1_XL },
		{ "CTRL2_G", IMU_REG_CTRL2_G },
		{ "CTRL3_C", IMU_REG_CTRL3_C },
		{ "CTRL6_C", IMU_REG_CTRL6_C },
		{ "CTRL7_G", IMU_REG_CTRL7_G },
		{ "CTRL9_XL", IMU_REG_CTRL9_XL },
		{ "CTRL10_C", IMU_REG_CTRL10_C },
		{ "STATUS_REG", IMU_REG_STATUS_REG },
		{ "TAP_CFG", IMU_REG_TAP_CFG },
		{ "TAP_THS_6D", IMU_REG_TAP_THS_6D },
		{ "INT_DUR2", IMU_REG_INT_DUR2 },
		{ "WAKE_UP_THS", IMU_REG_WAKE_UP_THS },
		{ "MD1_CFG", IMU_REG_MD1_CFG },
		{ "FIFO_CTRL5", IMU_REG_FIFO_CTRL5 },
		{ "FIFO_STATUS1", IMU_REG_FIFO_STATUS1 },
		{ "FIFO_STATUS2", IMU_REG_FIFO_STATUS2 },
	};
	uint8_t who = 0;
	int rc;

	if (!device_is_ready(gpio_p0) || !device_is_ready(gpio_p1)) {
		shell_error(sh, "GPIO port device not ready");
	}
	rc = imu_rd(IMU_REG_WHO_AM_I, &who);
	shell_print(sh,
		    "IMU_INFO bus_ready=%d addr=0x%02x who_am_i=0x%02x match=%d rc=%d",
		    device_is_ready(imu.bus) ? 1 : 0, imu.addr, who,
		    who == IMU_WHO_AM_I_VAL ? 1 : 0, rc);
	if (rc != 0) {
		return rc;
	}
	for (size_t i = 0; i < ARRAY_SIZE(regs); i++) {
		uint8_t v = 0;

		rc = imu_rd(regs[i].reg, &v);
		shell_print(sh, "IMU_REG %s reg=0x%02x val=0x%02x rc=%d",
			    regs[i].name, regs[i].reg, v, rc);
	}
	return 0;
}

static int imu_cmd_regs(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t start = 0;
	uint32_t len = 0x80;
	uint8_t buf[16];
	int rc;

	if (argc >= 3 && !parse_u32(argv[2], &start)) {
		shell_error(sh, "bad start register");
		return -EINVAL;
	}
	if (argc >= 4 && !parse_u32(argv[3], &len)) {
		shell_error(sh, "bad length");
		return -EINVAL;
	}
	if (start > 0xFF || len == 0 || len > 256 || start + len > 256) {
		shell_error(sh, "range must fit 0x00..0xFF");
		return -EINVAL;
	}
	for (uint32_t off = 0; off < len; off += sizeof(buf)) {
		size_t n = MIN(sizeof(buf), (size_t)(len - off));

		rc = imu_read_block((uint8_t)(start + off), buf, n);
		if (rc != 0) {
			shell_error(sh, "read failed at 0x%02x rc=%d",
				    (unsigned)(start + off), rc);
			return rc;
		}
		shell_fprintf(sh, SHELL_NORMAL, "IMU_REG %02X:", (unsigned)(start + off));
		for (size_t i = 0; i < n; i++) {
			shell_fprintf(sh, SHELL_NORMAL, " %02x", buf[i]);
		}
		shell_print(sh, "");
	}
	return 0;
}

static int imu_cmd_rr(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t reg, len = 1;
	uint8_t buf[32];
	int rc;

	if (argc < 3 || !parse_u32(argv[2], &reg) || reg > 0xFF) {
		shell_error(sh, "usage: imu rr <reg> [len]");
		return -EINVAL;
	}
	if (argc >= 4 && (!parse_u32(argv[3], &len) || len == 0 || len > sizeof(buf))) {
		shell_error(sh, "bad length (1..%u)", (unsigned)sizeof(buf));
		return -EINVAL;
	}
	rc = imu_read_block((uint8_t)reg, buf, len);
	if (rc != 0) {
		shell_error(sh, "read failed rc=%d", rc);
		return rc;
	}
	shell_fprintf(sh, SHELL_NORMAL, "IMU_RR %02X:", (unsigned)reg);
	for (uint32_t i = 0; i < len; i++) {
		shell_fprintf(sh, SHELL_NORMAL, " %02x", buf[i]);
	}
	shell_print(sh, " rc=0");
	return 0;
}

static int imu_cmd_wr(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t reg, val;
	uint8_t rb = 0;
	int rc;

	if (argc < 4 || !parse_u32(argv[2], &reg) || reg > 0xFF ||
	    !parse_u32(argv[3], &val) || val > 0xFF) {
		shell_error(sh, "usage: imu wr <reg> <val> (hex or decimal, 0..ff)");
		return -EINVAL;
	}
	rc = imu_wr((uint8_t)reg, (uint8_t)val);
	int rrc = imu_rd((uint8_t)reg, &rb);

	shell_print(sh, "IMU_WR reg=0x%02x val=0x%02x read=0x%02x rc=%d rrc=%d",
		    (unsigned)reg, (unsigned)val, rb, rc, rrc);
	return rc != 0 ? rc : rrc;
}

static int imu_cmd_reset(const struct shell *sh)
{
	uint8_t who = 0;
	int rc;

	rc = imu_wr(IMU_REG_CTRL3_C, 0x01);
	k_sleep(K_MSEC(60));
	int wrc = imu_rd(IMU_REG_WHO_AM_I, &who);

	shell_print(sh, "IMU_RESET write_rc=%d sleep_ms=60 who_am_i=0x%02x match=%d rc=%d",
		    rc, who, who == IMU_WHO_AM_I_VAL ? 1 : 0, wrc);
	return rc != 0 ? rc : wrc;
}

static int imu_cmd_on(const struct shell *sh)
{
	uint8_t c1 = 0, c2 = 0, c3 = 0, c6 = 0, c7 = 0;
	int rc = imu_configure_default();

	/* Read back individually to avoid assuming contiguous registers. */
	if (rc == 0) {
		rc = imu_rd(IMU_REG_CTRL1_XL, &c1);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_CTRL2_G, &c2);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_CTRL3_C, &c3);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_CTRL6_C, &c6);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_CTRL7_G, &c7);
	}
	k_sleep(K_MSEC(60));
	shell_print(sh,
		    "IMU_ON rc=%d ctrl1_xl=0x%02x ctrl2_g=0x%02x ctrl3_c=0x%02x ctrl6_c=0x%02x ctrl7_g=0x%02x",
		    rc, c1, c2, c3, c6, c7);
	return rc;
}

static int imu_cmd_off(const struct shell *sh)
{
	int rc = 0;
	uint8_t c1 = 0xFF, c2 = 0xFF, who = 0;

	rc = imu_wr(IMU_REG_CTRL1_XL, 0x00);
	if (rc == 0) {
		rc = imu_wr(IMU_REG_CTRL2_G, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_CTRL10_C, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_TAP_CFG, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_MD1_CFG, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_MD2_CFG, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_INT1_CTRL, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_INT2_CTRL, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_FIFO_CTRL5, 0x00);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_CTRL1_XL, &c1);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_CTRL2_G, &c2);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_WHO_AM_I, &who);
	}
	shell_print(sh, "IMU_OFF rc=%d ctrl1_xl=0x%02x ctrl2_g=0x%02x who_am_i=0x%02x",
		    rc, c1, c2, who);
	return rc;
}

static int imu_cmd_read(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t count = 1;
	uint32_t period_ms = 200;
	int rc;

	if (argc >= 3 && (!parse_u32(argv[2], &count) || count == 0 || count > 600)) {
		shell_error(sh, "count must be 1..600");
		return -EINVAL;
	}
	if (argc >= 4 && (!parse_u32(argv[3], &period_ms) ||
			  period_ms < 10 || period_ms > 10000)) {
		shell_error(sh, "period_ms must be 10..10000");
		return -EINVAL;
	}
	rc = imu_configure_default();
	if (rc != 0) {
		shell_error(sh, "IMU config failed rc=%d", rc);
		return rc;
	}
	k_sleep(K_MSEC(60)); /* gyro startup/settling */
	for (uint32_t i = 0; i < count; i++) {
		rc = imu_read_one(sh, i);
		if (rc != 0) {
			return rc;
		}
		if (i + 1 < count) {
			k_sleep(K_MSEC(period_ms));
		}
	}
	return 0;
}

static int imu_cmd_fifo(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t ms = 1000;
	uint8_t s1 = 0, s2 = 0, st = 0;
	uint32_t words_before;
	int rc;

	if (argc >= 3 && (!parse_u32(argv[2], &ms) || ms < 10 || ms > 6000)) {
		shell_error(sh, "ms must be 10..6000");
		return -EINVAL;
	}
	rc = imu_configure_default();
	if (rc != 0) {
		shell_error(sh, "IMU config failed rc=%d", rc);
		return rc;
	}
	/* Bypass resets FIFO, then set decimation: gyro no decim, accel no decim. */
	rc = imu_wr(IMU_REG_FIFO_CTRL5, 0x00);
	if (rc == 0) {
		rc = imu_wr(IMU_REG_FIFO_CTRL3, 0x09);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_FIFO_CTRL4, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_FIFO_CTRL1, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_FIFO_CTRL2, 0x00);
	}
	if (rc == 0) {
		/* ODR_FIFO=0100 (104 Hz), FIFO_MODE=110 (continuous). */
		rc = imu_wr(IMU_REG_FIFO_CTRL5, 0x26);
	}
	if (rc != 0) {
		shell_error(sh, "FIFO setup failed rc=%d", rc);
		return rc;
	}
	k_sleep(K_MSEC(ms));
	rc = imu_read_block(IMU_REG_FIFO_STATUS1, &s1, 1);
	if (rc == 0) {
		rc = imu_rd(IMU_REG_FIFO_STATUS2, &s2);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_STATUS_REG, &st);
	}
	if (rc != 0) {
		shell_error(sh, "FIFO status read failed rc=%d", rc);
		return rc;
	}
	words_before = ((uint32_t)(s2 & 0x07U) << 8) | s1;
	shell_print(sh,
		    "IMU_FIFO wait_ms=%u status1=0x%02x status2=0x%02x words=%u empty=%d overrun=%d waterm=%d",
		    ms, s1, s2, words_before,
		    (s2 & 0x10U) ? 1 : 0, (s2 & 0x40U) ? 1 : 0,
		    (s2 & 0x80U) ? 1 : 0);

	/* Each accel+gyro set is 6 words: GX,GY,GZ,AX,AY,AZ (LSB first). */
	uint32_t words_to_read = MIN(words_before, 1200U);
	uint32_t words_read = 0;
	uint32_t sets = 0;
	int16_t vals[6] = { 0 };
	uint8_t wbuf[2];

	while (words_read < words_to_read) {
		uint32_t idx = words_read % 6U;

		rc = imu_read_block(IMU_REG_FIFO_DATA_OUT_L, wbuf, 2);
		if (rc != 0) {
			shell_error(sh, "FIFO read failed at word %u rc=%d",
				    words_read, rc);
			break;
		}
		vals[idx] = le16s(wbuf);
		words_read++;
		if (idx == 5U) {
			if (sets < 3U || words_read >= words_to_read) {
				shell_print(sh,
					    "IMU_FIFO_SAMPLE set=%u gx=0x%04x gy=0x%04x gz=0x%04x ax=0x%04x ay=0x%04x az=0x%04x",
					    sets, (uint16_t)vals[0], (uint16_t)vals[1],
					    (uint16_t)vals[2], (uint16_t)vals[3],
					    (uint16_t)vals[4], (uint16_t)vals[5]);
			}
			sets++;
		}
	}
	rc = imu_wr(IMU_REG_FIFO_CTRL5, 0x00);
	k_sleep(K_MSEC(2));
	uint8_t e1 = 0, e2 = 0;

	(void)imu_read_block(IMU_REG_FIFO_STATUS1, &e1, 1);
	(void)imu_rd(IMU_REG_FIFO_STATUS2, &e2);
	shell_print(sh,
		    "IMU_FIFO_DONE words_before=%u words_read=%u sets=%u after_status1=0x%02x after_status2=0x%02x rc=%d",
		    words_before, words_read, sets, e1, e2, rc);
	return rc;
}

static int imu_clear_sources(void)
{
	uint8_t tmp[4];
	int rc = imu_read_block(IMU_REG_WAKE_UP_SRC, tmp, sizeof(tmp));
	uint8_t f1 = 0;

	if (rc == 0) {
		rc = imu_rd(IMU_REG_FUNC_SRC1, &f1);
	}
	(void)f1;
	return rc;
}

static int imu_cmd_tap(const struct shell *sh, size_t argc, char **argv)
{
	uint8_t tap_cfg = 0, tap_ths = 0, dur = 0, wake_ths = 0, md1 = 0;
	int rc;

	if (argc < 3) {
		shell_error(sh, "usage: imu tap single|double|off");
		return -EINVAL;
	}
	if (strcmp(argv[2], "off") == 0) {
		rc = imu_wr(IMU_REG_TAP_CFG, 0x00);
		if (rc == 0) {
			rc = imu_wr(IMU_REG_MD1_CFG, 0x00);
		}
		shell_print(sh, "IMU_TAP off rc=%d", rc);
		return rc;
	}
	bool dbl;

	if (strcmp(argv[2], "single") == 0) {
		dbl = false;
	} else if (strcmp(argv[2], "double") == 0) {
		dbl = true;
	} else {
		shell_error(sh, "mode must be single|double|off");
		return -EINVAL;
	}
	rc = imu_configure_default();
	if (rc == 0) {
		/* INTERRUPTS_ENABLE=1, X/Y/Z tap enabled (LSM6DSM TAP_CFG). */
		rc = imu_wr(IMU_REG_TAP_CFG, 0x8E);
	}
	if (rc == 0) {
		/* TAP_THS: 1 LSB = FS_XL/25 = 80 mg at +-2 g; 5 = 400 mg. */
		rc = imu_wr(IMU_REG_TAP_THS_6D, 0x05);
	}
	if (rc == 0) {
		/* DUR=1 (~307 ms max gap @104 Hz), QUIET=1, SHOCK=1. */
		rc = imu_wr(IMU_REG_INT_DUR2, 0x15);
	}
	if (rc == 0) {
		/* SINGLE_DOUBLE_TAP + WK_THS=2; double mode enables both. */
		rc = imu_wr(IMU_REG_WAKE_UP_THS, dbl ? 0x82 : 0x02);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_WAKE_UP_DUR, 0x00);
	}
	if (rc == 0) {
		/* Route single + double tap to INT1 as well as status flags. */
		rc = imu_wr(IMU_REG_MD1_CFG, 0x48);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_MD2_CFG, 0x00);
	}
	if (rc == 0) {
		(void)imu_clear_sources();
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_TAP_CFG, &tap_cfg);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_TAP_THS_6D, &tap_ths);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_INT_DUR2, &dur);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_WAKE_UP_THS, &wake_ths);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_MD1_CFG, &md1);
	}
	shell_print(sh,
		    "IMU_TAP on mode=%s rc=%d tap_cfg=0x%02x tap_ths=0x%02x int_dur2=0x%02x wake_ths=0x%02x md1=0x%02x",
		    dbl ? "double" : "single", rc, tap_cfg, tap_ths, dur,
		    wake_ths, md1);
	return rc;
}

static int imu_cmd_wake(const struct shell *sh, size_t argc, char **argv)
{
	int rc;
	uint8_t c1 = 0, c6 = 0, tap_cfg = 0, wake_ths = 0, md1 = 0;

	if (argc < 3) {
		shell_error(sh, "usage: imu wake on|off");
		return -EINVAL;
	}
	if (strcmp(argv[2], "off") == 0) {
		rc = imu_wr(IMU_REG_TAP_CFG, 0x00);
		if (rc == 0) {
			rc = imu_wr(IMU_REG_MD1_CFG, 0x00);
		}
		shell_print(sh, "IMU_WAKE off rc=%d", rc);
		return rc;
	}
	if (strcmp(argv[2], "on") != 0) {
		shell_error(sh, "usage: imu wake on|off");
		return -EINVAL;
	}
	rc = imu_configure_default();
	if (rc == 0) {
		/* XL_HM_MODE=1 (low power), accel 26 Hz, gyro power-down. */
		rc = imu_wr(IMU_REG_CTRL6_C, 0x10);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_CTRL1_XL, 0x20);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_CTRL2_G, 0x00);
	}
	if (rc == 0) {
		/* INTERRUPTS_ENABLE=1, slope filter for wake-up. */
		rc = imu_wr(IMU_REG_TAP_CFG, 0x80);
	}
	if (rc == 0) {
		/* WK_THS=4 (~308 mg at +-2 g). */
		rc = imu_wr(IMU_REG_WAKE_UP_THS, 0x04);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_WAKE_UP_DUR, 0x00);
	}
	if (rc == 0) {
		/* Route wake-up to INT1. */
		rc = imu_wr(IMU_REG_MD1_CFG, 0x20);
	}
	if (rc == 0) {
		(void)imu_clear_sources();
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_CTRL1_XL, &c1);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_CTRL6_C, &c6);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_TAP_CFG, &tap_cfg);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_WAKE_UP_THS, &wake_ths);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_MD1_CFG, &md1);
	}
	shell_print(sh,
		    "IMU_WAKE on rc=%d ctrl1_xl=0x%02x ctrl6_c=0x%02x tap_cfg=0x%02x wake_ths=0x%02x md1=0x%02x",
		    rc, c1, c6, tap_cfg, wake_ths, md1);
	return rc;
}

static int imu_cmd_d6d(const struct shell *sh, size_t argc, char **argv)
{
	int rc;
	uint8_t tap_cfg = 0, tap_ths = 0, md1 = 0;

	if (argc < 3) {
		shell_error(sh, "usage: imu d6d on|off");
		return -EINVAL;
	}
	if (strcmp(argv[2], "off") == 0) {
		rc = imu_wr(IMU_REG_MD1_CFG, 0x00);
		shell_print(sh, "IMU_D6D off rc=%d", rc);
		return rc;
	}
	if (strcmp(argv[2], "on") != 0) {
		shell_error(sh, "usage: imu d6d on|off");
		return -EINVAL;
	}
	rc = imu_configure_default();
	if (rc == 0) {
		rc = imu_wr(IMU_REG_TAP_CFG, 0x80);
	}
	if (rc == 0) {
		/* SIXD_THS=00 (80 deg), 6D mode (D4D_EN=0). */
		rc = imu_wr(IMU_REG_TAP_THS_6D, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_MD1_CFG, 0x04);
	}
	if (rc == 0) {
		(void)imu_clear_sources();
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_TAP_CFG, &tap_cfg);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_TAP_THS_6D, &tap_ths);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_MD1_CFG, &md1);
	}
	shell_print(sh, "IMU_D6D on rc=%d tap_cfg=0x%02x tap_ths=0x%02x md1=0x%02x",
		    rc, tap_cfg, tap_ths, md1);
	return rc;
}

static int imu_cmd_tilt(const struct shell *sh, size_t argc, char **argv)
{
	int rc;
	uint8_t ctrl10 = 0, md1 = 0;

	if (argc < 3) {
		shell_error(sh, "usage: imu tilt on|off");
		return -EINVAL;
	}
	if (strcmp(argv[2], "off") == 0) {
		rc = imu_wr(IMU_REG_CTRL10_C, 0x00);
		shell_print(sh, "IMU_TILT off rc=%d", rc);
		return rc;
	}
	if (strcmp(argv[2], "on") != 0) {
		shell_error(sh, "usage: imu tilt on|off");
		return -EINVAL;
	}
	rc = imu_configure_default();
	if (rc == 0) {
		rc = imu_wr(IMU_REG_TAP_CFG, 0x80);
	}
	if (rc == 0) {
		/* TILT_EN + FUNC_EN. */
		rc = imu_wr(IMU_REG_CTRL10_C, 0x0C);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_MD1_CFG, 0x02);
	}
	if (rc == 0) {
		(void)imu_clear_sources();
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_CTRL10_C, &ctrl10);
	}
	if (rc == 0) {
		rc = imu_rd(IMU_REG_MD1_CFG, &md1);
	}
	shell_print(sh, "IMU_TILT on rc=%d ctrl10_c=0x%02x md1=0x%02x",
		    rc, ctrl10, md1);
	return rc;
}

static int imu_cmd_monitor(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t sec = 10;
	uint32_t period_ms = 20;
	int64_t end;
	uint8_t last_tap = 0, last_wake = 0, last_d6d = 0, last_f1 = 0;
	uint32_t events = 0;
	int rc = 0;

	if (argc >= 3 && (!parse_u32(argv[2], &sec) || sec == 0 || sec > 180)) {
		shell_error(sh, "sec must be 1..180");
		return -EINVAL;
	}
	if (argc >= 4 && (!parse_u32(argv[3], &period_ms) || period_ms < 5 || period_ms > 1000)) {
		shell_error(sh, "period_ms must be 5..1000");
		return -EINVAL;
	}
	shell_print(sh, "IMU_MONITOR_START sec=%u period_ms=%u", sec, period_ms);
	end = k_uptime_get() + (int64_t)sec * 1000;
	while (k_uptime_get() < end) {
		uint8_t src[4] = { 0 };
		uint8_t f1 = 0;

		rc = imu_read_block(IMU_REG_WAKE_UP_SRC, src, sizeof(src));
		if (rc == 0) {
			rc = imu_rd(IMU_REG_FUNC_SRC1, &f1);
		}
		if (rc != 0) {
			shell_error(sh, "monitor read failed rc=%d", rc);
			return rc;
		}
		if (src[1] != last_tap || src[0] != last_wake ||
		    src[2] != last_d6d || f1 != last_f1) {
			shell_print(sh,
				    "IMU_EVENT t_ms=%lld wake=0x%02x tap=0x%02x d6d=0x%02x status=0x%02x func1=0x%02x",
				    (long long)k_uptime_get(), src[0], src[1], src[2],
				    src[3], f1);
			last_tap = src[1];
			last_wake = src[0];
			last_d6d = src[2];
			last_f1 = f1;
			events++;
		}
		k_sleep(K_MSEC(period_ms));
	}
	shell_print(sh, "IMU_MONITOR_DONE events=%u rc=%d", events, rc);
	return 0;
}

static int imu_cmd_pinscan(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t ms = 1000;
	uint8_t v = 0;
	int rc;
	uint32_t prev0 = 0, prev1 = 0;
	uint32_t changes[32] = { 0 };
	uint32_t changes1[16] = { 0 };
	int64_t end;
	uint32_t loops = 0;

	if (argc >= 3 && (!parse_u32(argv[2], &ms) || ms < 50 || ms > 5000)) {
		shell_error(sh, "ms must be 50..5000");
		return -EINVAL;
	}
	if (!device_is_ready(gpio_p0) || !device_is_ready(gpio_p1)) {
		shell_error(sh, "GPIO port device not ready");
		return -ENODEV;
	}
	rc = imu_configure_default();
	if (rc != 0) {
		shell_error(sh, "IMU config failed rc=%d", rc);
		return rc;
	}
	/* 75 us pulsed DRDY on INT1; nothing else touches the sensor. */
	rc = imu_wr(IMU_REG_DRDY_PULSE_CFG, 0x80);
	if (rc == 0) {
		rc = imu_wr(IMU_REG_INT1_CTRL, 0x01);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_INT2_CTRL, 0x00);
	}
	if (rc != 0) {
		shell_error(sh, "pinscan setup failed rc=%d", rc);
		return rc;
	}
	k_sleep(K_MSEC(30));
	shell_print(sh, "IMU_PINSCAN_START ms=%u drdy_pulse_cfg=0x80 int1_ctrl=0x01", ms);
	(void)gpio_port_get_raw(gpio_p0, &prev0);
	(void)gpio_port_get_raw(gpio_p1, &prev1);
	end = k_uptime_get() + ms;
	while (k_uptime_get() < end) {
		gpio_port_pins_t cur0 = 0, cur1 = 0;
		uint32_t d0, d1;

		(void)gpio_port_get_raw(gpio_p0, &cur0);
		(void)gpio_port_get_raw(gpio_p1, &cur1);
		d0 = cur0 ^ prev0;
		d1 = cur1 ^ prev1;
		while (d0 != 0U) {
			uint32_t bit = d0 & (0U - d0);

			changes[__builtin_ctz(bit)]++;
			d0 &= d0 - 1U;
		}
		while (d1 != 0U) {
			uint32_t bit = d1 & (0U - d1);

			changes1[__builtin_ctz(bit)]++;
			d1 &= d1 - 1U;
		}
		prev0 = cur0;
		prev1 = cur1;
		loops++;
		k_busy_wait(25);
	}
	for (uint32_t i = 0; i < 32; i++) {
		if (changes[i] != 0U) {
			shell_print(sh, "IMU_PINCOUNT port=0 pin=%u transitions=%u",
				    i, changes[i]);
		}
	}
	for (uint32_t i = 0; i < 16; i++) {
		if (changes1[i] != 0U) {
			shell_print(sh, "IMU_PINCOUNT port=1 pin=%u transitions=%u",
				    i, changes1[i]);
		}
	}
	(void)imu_wr(IMU_REG_DRDY_PULSE_CFG, 0x00);
	(void)imu_wr(IMU_REG_INT1_CTRL, 0x00);
	(void)imu_rd(IMU_REG_WHO_AM_I, &v);
	shell_print(sh, "IMU_PINSCAN_DONE ms=%u loops=%u who_am_i=0x%02x",
		    ms, loops, v);
	return 0;
}

struct imu_rec_stats {
	uint32_t seq;
	uint32_t overruns;
	uint32_t leftover_words;
	int32_t last_acc_mg[3];
};

static void imu_rec_flush_batch(const struct shell *sh, int16_t batch[][6],
				uint32_t n, uint32_t seq0)
{
	char line[384];
	int off = snprintf(line, sizeof(line), "IMU_BATCH seq0=%u n=%u",
			   seq0, n);

	if (off < 0) {
		return;
	}
	for (uint32_t i = 0; i < n && off < (int)sizeof(line); i++) {
		int w = snprintf(line + off, sizeof(line) - (size_t)off,
				 " %04x%04x%04x%04x%04x%04x",
				 (uint16_t)batch[i][0], (uint16_t)batch[i][1],
				 (uint16_t)batch[i][2], (uint16_t)batch[i][3],
				 (uint16_t)batch[i][4], (uint16_t)batch[i][5]);

		if (w < 0 || off + w >= (int)sizeof(line)) {
			break;
		}
		off += w;
	}
	shell_print(sh, "%s", line);
}

/* Drain all complete 6-word FIFO sets; order is gyro XYZ, accel XYZ. */
static int imu_rec_drain(const struct shell *sh, struct imu_rec_stats *st,
			 bool emit)
{
	uint8_t s1 = 0, s2 = 0;
	int rc;

	rc = imu_read_block(IMU_REG_FIFO_STATUS1, &s1, 1);
	if (rc == 0) {
		rc = imu_rd(IMU_REG_FIFO_STATUS2, &s2);
	}
	if (rc != 0) {
		return rc;
	}
	uint32_t words = ((uint32_t)(s2 & 0x07U) << 8) | s1;

	if ((s2 & 0x40U) != 0U) {
		st->overruns++;
	}
	st->leftover_words = words % 6U;
	uint32_t sets = words / 6U;
	int16_t batch[IMU_REC_BATCH_SAMPLES][6];
	uint32_t bn = 0;
	uint32_t bseq0 = 0;

	for (uint32_t s = 0; s < sets; s++) {
		uint8_t sample_buf[12];

		/* LSM6DSM FIFO_DATA_OUT multi-byte read yields 6 words:
		 * GX, GY, GZ, AX, AY, AZ (little-endian 16-bit each). */
		rc = imu_read_block(IMU_REG_FIFO_DATA_OUT_L, sample_buf,
				    sizeof(sample_buf));
		if (rc != 0) {
			return rc;
		}
		int16_t raw[6];

		for (uint32_t i = 0; i < 6U; i++) {
			raw[i] = le16s(&sample_buf[i * 2U]);
		}
		st->last_acc_mg[0] = ((int32_t)raw[3] * IMU_ACCEL_LSB_MG_X1000) / 1000;
		st->last_acc_mg[1] = ((int32_t)raw[4] * IMU_ACCEL_LSB_MG_X1000) / 1000;
		st->last_acc_mg[2] = ((int32_t)raw[5] * IMU_ACCEL_LSB_MG_X1000) / 1000;
		if (emit) {
			if (bn == 0U) {
				bseq0 = st->seq;
			}
			memcpy(batch[bn], raw, sizeof(raw));
			bn++;
			if (bn == IMU_REC_BATCH_SAMPLES) {
				imu_rec_flush_batch(sh, batch, bn, bseq0);
				bn = 0;
			}
		}
		st->seq++;
	}
	if (emit && bn != 0U) {
		imu_rec_flush_batch(sh, batch, bn, bseq0);
	}
	return 0;
}

static uint8_t imu_rgb_channel_from_mg(int32_t mg)
{
	if (mg < -1000) {
		mg = -1000;
	}
	if (mg > 1000) {
		mg = 1000;
	}
	return (uint8_t)(((mg + 1000) * 255 + 1000) / 2000);
}

static int imu_cmd_record(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t sec = 30;
	uint32_t ticks = 0;
	uint8_t orig_rgb[3];
	int rc = 0;

	if (argc >= 3 && (!parse_u32(argv[2], &sec) || sec == 0 || sec > 120)) {
		shell_error(sh, "sec must be 1..120");
		return -EINVAL;
	}
	if (pendant_moment_audio_busy()) {
		shell_error(sh, "audio session active; refusing IMU record (LED is visible/state-owned)");
		return -EBUSY;
	}
	led_get(orig_rgb);
	rc = imu_configure_default();
	if (rc == 0) {
		rc = imu_wr(IMU_REG_FIFO_CTRL5, 0x00);
	}
	if (rc == 0) {
		/* Gyro + accel no decimation. */
		rc = imu_wr(IMU_REG_FIFO_CTRL3, 0x09);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_FIFO_CTRL4, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_FIFO_CTRL1, 0x00);
	}
	if (rc == 0) {
		rc = imu_wr(IMU_REG_FIFO_CTRL2, 0x00);
	}
	if (rc == 0) {
		/* ODR_FIFO=0100 (104 Hz), FIFO_MODE=110 (continuous). */
		rc = imu_wr(IMU_REG_FIFO_CTRL5, 0x26);
	}
	if (rc != 0) {
		shell_error(sh, "IMU record setup failed rc=%d", rc);
		return rc;
	}
	/* Discard the first samples after entering FIFO continuous mode. */
	k_sleep(K_MSEC(30));
	struct imu_rec_stats st = { 0 };

	rc = imu_rec_drain(sh, &st, false);
	if (rc != 0) {
		(void)imu_wr(IMU_REG_FIFO_CTRL5, 0x00);
		shell_error(sh, "IMU discard drain failed rc=%d", rc);
		return rc;
	}
	memset(&st, 0, sizeof(st));
	int64_t start_ms = k_uptime_get();
	int64_t end_ms = start_ms + (int64_t)sec * 1000;
	int32_t ema[3] = { 0, 0, 1000 };
	bool ema_init = false;
	uint8_t rgb[3] = { 0, 0, 0 };

	shell_print(sh,
		    "IMU_REC_START sec=%u rate_hz=104 drain_ms=%u fifo_mode=continuous led_map=accel_xyz start_ms=%lld",
		    sec, IMU_REC_DRAIN_MS, (long long)start_ms);

	while (k_uptime_get() < end_ms) {
		int64_t cycle_start = k_uptime_get();

		rc = imu_rec_drain(sh, &st, true);
		if (rc != 0) {
			break;
		}
		if (!ema_init) {
			ema[0] = st.last_acc_mg[0];
			ema[1] = st.last_acc_mg[1];
			ema[2] = st.last_acc_mg[2];
			ema_init = true;
		} else {
			for (uint32_t a = 0; a < 3U; a++) {
				ema[a] = (ema[a] * 7 + st.last_acc_mg[a]) / 8;
			}
		}
		rgb[0] = imu_rgb_channel_from_mg(ema[0]);
		rgb[1] = imu_rgb_channel_from_mg(ema[1]);
		rgb[2] = imu_rgb_channel_from_mg(ema[2]);
		(void)led_set(rgb[0], rgb[1], rgb[2]);
		shell_print(sh,
			    "IMU_LED t_ms=%lld seq=%u r=%u g=%u b=%u ax_mg=%d ay_mg=%d az_mg=%d",
			    (long long)(k_uptime_get() - start_ms), st.seq,
			    rgb[0], rgb[1], rgb[2], st.last_acc_mg[0],
			    st.last_acc_mg[1], st.last_acc_mg[2]);
		ticks++;
		int64_t spent = k_uptime_get() - cycle_start;
		int64_t now = k_uptime_get();
		int64_t remain_end = end_ms - now;
		int64_t sleep_ms = (int64_t)IMU_REC_DRAIN_MS - spent;

		if (sleep_ms > remain_end) {
			sleep_ms = remain_end;
		}
		if (sleep_ms > 0) {
			k_sleep(K_MSEC(sleep_ms));
		}
	}
	if (rc == 0) {
		rc = imu_rec_drain(sh, &st, true);
	}
	int64_t elapsed = k_uptime_get() - start_ms;

	(void)imu_wr(IMU_REG_FIFO_CTRL5, 0x00);
	k_sleep(K_MSEC(2));
	uint8_t e1 = 0, e2 = 0;

	(void)imu_read_block(IMU_REG_FIFO_STATUS1, &e1, 1);
	(void)imu_rd(IMU_REG_FIFO_STATUS2, &e2);
	(void)led_set(orig_rgb[0], orig_rgb[1], orig_rgb[2]);
	shell_print(sh,
		    "IMU_REC_DONE sec=%u elapsed_ms=%lld samples=%u ticks=%u overrun=%u leftover_words=%u fifo_after=%02x/%02x led_restored=1 rc=%d",
		    sec, (long long)elapsed, st.seq, ticks, st.overruns,
		    st.leftover_words, e1, e2, rc);
	return rc;
}

static int32_t imu_abs32(int32_t v)
{
	return v < 0 ? -v : v;
}

static uint32_t imu_isqrt_u32(uint32_t n)
{
	uint32_t res = 0;
	uint32_t bit = 1u << 30;

	while (bit > n) {
		bit >>= 2;
	}
	while (bit != 0u) {
		if (n >= res + bit) {
			n -= res + bit;
			res = (res >> 1) + bit;
		} else {
			res >>= 1;
		}
		bit >>= 2;
	}
	return res;
}

/* Cheap atan2 returning tenths of a degree (0..3599). */
static int32_t imu_atan2_deg10(int32_t y, int32_t x)
{
	static const uint16_t tab[17] = {
		0, 36, 71, 106, 140, 174, 206, 236, 266,
		294, 320, 345, 369, 391, 412, 432, 450
	};
	int32_t ax = imu_abs32(x);
	int32_t ay = imu_abs32(y);
	uint32_t a;

	if (ax == 0 && ay == 0) {
		return 0;
	}
	if (ax >= ay) {
		uint32_t pos = (uint32_t)ay * 256u / (uint32_t)ax;
		uint32_t idx = pos >> 4;
		uint32_t frac = pos & 15u;

		if (idx >= 16u) {
			a = tab[16];
		} else {
			a = tab[idx] + ((uint32_t)(tab[idx + 1] - tab[idx]) * frac) / 16u;
		}
	} else {
		uint32_t pos = (uint32_t)ax * 256u / (uint32_t)ay;
		uint32_t idx = pos >> 4;
		uint32_t frac = pos & 15u;
		uint32_t b;

		if (idx >= 16u) {
			b = tab[16];
		} else {
			b = tab[idx] + ((uint32_t)(tab[idx + 1] - tab[idx]) * frac) / 16u;
		}
		a = 900u - b;
	}
	int32_t res = (int32_t)a;

	if (x < 0) {
		res = 1800 - res;
	}
	if (y < 0) {
		res = -res;
	}
	while (res < 0) {
		res += 3600;
	}
	while (res >= 3600) {
		res -= 3600;
	}
	return res;
}

static void imu_hsv_to_rgb(int32_t hue_deg10, uint8_t sat, uint8_t val,
			   uint8_t rgb[3])
{
	int32_t h = hue_deg10 % 3600;

	if (h < 0) {
		h += 3600;
	}
	int32_t sector = h / 600;
	int32_t f = h % 600;
	int32_t f255 = (int32_t)((uint32_t)f * 255u / 600u);
	int32_t v = val;
	int32_t s = sat;
	int32_t p = v * (255 - s) / 255;
	int32_t q = v * (255 - (s * f255) / 255) / 255;
	int32_t t = v * (255 - (s * (255 - f255)) / 255) / 255;
	int32_t r, g, b;

	switch (sector) {
	case 0: r = v; g = t; b = p; break;
	case 1: r = q; g = v; b = p; break;
	case 2: r = p; g = v; b = t; break;
	case 3: r = p; g = q; b = v; break;
	case 4: r = t; g = p; b = v; break;
	default: r = v; g = p; b = q; break;
	}
	rgb[0] = (uint8_t)r;
	rgb[1] = (uint8_t)g;
	rgb[2] = (uint8_t)b;
}

struct imu_grad_state {
	bool init;
	int32_t ax_mg;
	int32_t ay_mg;
	int32_t az_mg;
	uint32_t motion;
	int32_t hue;
	uint8_t sat;
	uint8_t val;
	uint8_t rgb[3];
};

static uint8_t imu_u8_clamp(int32_t v)
{
	if (v < 0) {
		return 0;
	}
	if (v > 255) {
		return 255;
	}
	return (uint8_t)v;
}

/* Gradient logic:
 *  - hue (color wheel) = tilt direction in the XY plane (atan2(ay, ax))
 *  - saturation/value = tilt magnitude (flat = soft white, tilted = bright color)
 *  - value boost = motion energy (accel magnitude deviation + gyro speed)
 *  - face-down dims brightness smoothly.
 * Both accel and motion are lightly low-pass filtered for gliding color changes.
 */
static void imu_gradient_update(struct imu_grad_state *g,
				int16_t ax_raw, int16_t ay_raw, int16_t az_raw,
				int16_t gx_raw, int16_t gy_raw, int16_t gz_raw)
{
	int32_t ax = ((int32_t)ax_raw * IMU_ACCEL_LSB_MG_X1000) / 1000;
	int32_t ay = ((int32_t)ay_raw * IMU_ACCEL_LSB_MG_X1000) / 1000;
	int32_t az = ((int32_t)az_raw * IMU_ACCEL_LSB_MG_X1000) / 1000;

	if (!g->init) {
		g->ax_mg = ax;
		g->ay_mg = ay;
		g->az_mg = az;
		g->motion = 0;
		g->init = true;
	} else {
		g->ax_mg = (g->ax_mg * 3 + ax) / 4;
		g->ay_mg = (g->ay_mg * 3 + ay) / 4;
		g->az_mg = (g->az_mg * 3 + az) / 4;
	}
	uint32_t amag = imu_isqrt_u32((uint32_t)(ax * ax + ay * ay + az * az));
	int32_t adev = imu_abs32((int32_t)amag - 1000);
	uint32_t gx_abs = (uint32_t)imu_abs32(gx_raw);
	uint32_t gy_abs = (uint32_t)imu_abs32(gy_raw);
	uint32_t gz_abs = (uint32_t)imu_abs32(gz_raw);
	uint32_t gmag = imu_isqrt_u32(gx_abs * gx_abs + gy_abs * gy_abs + gz_abs * gz_abs);
	uint32_t m_a = adev >= 1000 ? 255u : (uint32_t)adev * 255u / 1000u;
	uint32_t m_g = gmag >= 20000u ? 255u : gmag * 255u / 20000u;
	uint32_t m_raw = m_a > m_g ? m_a : m_g;

	g->motion = (g->motion * 3 + m_raw) / 4;
	uint32_t horiz = imu_isqrt_u32((uint32_t)(g->ax_mg * g->ax_mg +
						  g->ay_mg * g->ay_mg));
	uint32_t tilt255 = horiz >= 700u ? 255u : horiz * 255u / 700u;
	uint32_t sat = tilt255 * 2u;

	if (sat > 255u) {
		sat = 255u;
	}
	int32_t base = 24 + (int32_t)(190u * tilt255 / 255u);
	uint32_t face = 100u;

	if (g->az_mg < 0) {
		int32_t azc = g->az_mg < -1000 ? -1000 : g->az_mg;

		face = 40u + (uint32_t)((60 * (azc + 1000)) / 1000);
	}
	int32_t val = (base * (int32_t)face) / 100 + (int32_t)(80u * g->motion / 255u);

	g->hue = imu_atan2_deg10(g->ay_mg, g->ax_mg);
	g->sat = (uint8_t)sat;
	g->val = imu_u8_clamp(val);
	imu_hsv_to_rgb(g->hue, g->sat, g->val, g->rgb);
}

static int imu_cmd_gradient(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t sec = 60;
	uint8_t orig_rgb[3];
	int rc = 0;

	if (argc >= 3 && (!parse_u32(argv[2], &sec) || sec == 0 || sec > 300)) {
		shell_error(sh, "sec must be 1..300");
		return -EINVAL;
	}
	if (pendant_moment_audio_busy()) {
		shell_error(sh, "audio session active; refusing IMU gradient LED play");
		return -EBUSY;
	}
	led_get(orig_rgb);
	rc = imu_configure_default();
	if (rc != 0) {
		shell_error(sh, "IMU gradient setup failed rc=%d", rc);
		return rc;
	}
	k_sleep(K_MSEC(60));
	int64_t start_ms = k_uptime_get();
	int64_t end_ms = start_ms + (int64_t)sec * 1000;
	struct imu_grad_state gs = { 0 };
	uint32_t ticks = 0;
	uint32_t prints = 0;
	int64_t next_print = 0;

	shell_print(sh,
		    "IMU_GRAD_START sec=%u rate_hz=25 hue=tilt_dir sat_val=tilt+motion+direction start_ms=%lld",
		    sec, (long long)start_ms);
	while (k_uptime_get() < end_ms) {
		int64_t cycle_start = k_uptime_get();
		uint8_t buf[14];

		rc = imu_read_block(IMU_REG_OUT_TEMP_L, buf, sizeof(buf));
		if (rc != 0) {
			break;
		}
		imu_gradient_update(&gs,
				    le16s(&buf[8]), le16s(&buf[10]), le16s(&buf[12]),
				    le16s(&buf[2]), le16s(&buf[4]), le16s(&buf[6]));
		(void)led_set(gs.rgb[0], gs.rgb[1], gs.rgb[2]);
		ticks++;
		int64_t elapsed = k_uptime_get() - start_ms;

		if (elapsed >= next_print) {
			shell_print(sh,
				    "IMU_GRAD t_ms=%lld ax_mg=%d ay_mg=%d az_mg=%d motion=%u hue=%d sat=%u val=%u rgb=%u,%u,%u",
				    (long long)elapsed, gs.ax_mg, gs.ay_mg,
				    gs.az_mg, gs.motion, gs.hue, gs.sat, gs.val,
				    gs.rgb[0], gs.rgb[1], gs.rgb[2]);
			prints++;
			next_print += 200;
			if (next_print <= elapsed) {
				next_print = elapsed + 200;
			}
		}
		int64_t spent = k_uptime_get() - cycle_start;
		int64_t remain = end_ms - k_uptime_get();
		int64_t sleep_ms = 40 - spent;

		if (sleep_ms > remain) {
			sleep_ms = remain;
		}
		if (sleep_ms > 0) {
			k_sleep(K_MSEC(sleep_ms));
		}
	}
	(void)imu_wr(IMU_REG_CTRL1_XL, 0x00);
	(void)imu_wr(IMU_REG_CTRL2_G, 0x00);
	int64_t elapsed = k_uptime_get() - start_ms;

	(void)led_set(orig_rgb[0], orig_rgb[1], orig_rgb[2]);
	shell_print(sh,
		    "IMU_GRAD_DONE sec=%u elapsed_ms=%lld ticks=%u prints=%u led_restored=1 rc=%d",
		    sec, (long long)elapsed, ticks, prints, rc);
	return rc;
}

static K_THREAD_STACK_DEFINE(imu_grad_stack, 2048);
static struct k_thread imu_grad_thread_data;
static volatile bool g_grad_active;
static volatile bool g_grad_stop;
static volatile uint32_t g_grad_duration_ms;

static void imu_gradient_run_once(void)
{
	uint8_t orig_rgb[3];

	if (pendant_moment_audio_busy()) {
		printk("IMU_BTN_GRAD: audio session active; refusing\n");
		g_grad_active = false;
		return;
	}
	led_get(orig_rgb);
#ifdef PENDANT_UX_TEST
	ux_test_cancel_override();
#endif
	int rc = imu_configure_default();

	if (rc != 0) {
		printk("IMU_BTN_GRAD: setup failed rc=%d\n", rc);
		g_grad_active = false;
		return;
	}
	k_sleep(K_MSEC(60));
	int64_t start_ms = k_uptime_get();
	int64_t end_ms = start_ms + (int64_t)g_grad_duration_ms;
	struct imu_grad_state gs = { 0 };
	uint32_t ticks = 0;
	bool stopped_by_button = false;

	printk("IMU_BTN_GRAD_START duration_ms=%u rate_hz=25 hue=tilt_dir value=tilt+motion+face\n",
	       (unsigned)g_grad_duration_ms);
	while (g_grad_active && !g_grad_stop && k_uptime_get() < end_ms) {
		int64_t cycle_start = k_uptime_get();
		uint8_t buf[14];

		rc = imu_read_block(IMU_REG_OUT_TEMP_L, buf, sizeof(buf));
		if (rc != 0) {
			break;
		}
		imu_gradient_update(&gs,
				    le16s(&buf[8]), le16s(&buf[10]), le16s(&buf[12]),
				    le16s(&buf[2]), le16s(&buf[4]), le16s(&buf[6]));
		(void)led_set(gs.rgb[0], gs.rgb[1], gs.rgb[2]);
		ticks++;
		if ((ticks % 5U) == 0U) {
			printk("IMU_BTN_GRAD t_ms=%lld ax=%d ay=%d az=%d motion=%u hue=%d sat=%u val=%u rgb=%u,%u,%u\n",
			       (long long)(k_uptime_get() - start_ms),
			       gs.ax_mg, gs.ay_mg, gs.az_mg, gs.motion,
			       gs.hue, gs.sat, gs.val,
			       gs.rgb[0], gs.rgb[1], gs.rgb[2]);
		}
		int64_t spent = k_uptime_get() - cycle_start;
		int64_t remain = end_ms - k_uptime_get();
		int64_t sleep_ms = 40 - spent;

		if (sleep_ms > remain) {
			sleep_ms = remain;
		}
		if (sleep_ms > 0) {
			k_sleep(K_MSEC(sleep_ms));
		}
	}
	stopped_by_button = g_grad_stop;
	(void)imu_wr(IMU_REG_CTRL1_XL, 0x00);
	(void)imu_wr(IMU_REG_CTRL2_G, 0x00);
	(void)led_set(orig_rgb[0], orig_rgb[1], orig_rgb[2]);
	printk("IMU_BTN_GRAD_DONE elapsed_ms=%lld ticks=%u reason=%s led_restored=1 rc=%d\n",
	       (long long)(k_uptime_get() - start_ms), ticks,
	       stopped_by_button ? "button" : "timeout", rc);
	g_grad_stop = false;
	g_grad_active = false;
}

static void imu_gradient_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	for (;;) {
		if (!g_grad_active) {
			k_sleep(K_MSEC(20));
			continue;
		}
		imu_gradient_run_once();
	}
}

void imu_test_init(void)
{
	k_thread_create(&imu_grad_thread_data, imu_grad_stack,
			K_THREAD_STACK_SIZEOF(imu_grad_stack),
			imu_gradient_thread, NULL, NULL, NULL,
			13, 0, K_NO_WAIT);
	k_thread_name_set(&imu_grad_thread_data, "imu_gradient");
}

int imu_gradient_start(uint32_t duration_ms)
{
	if (duration_ms < 1000U) {
		duration_ms = 1000U;
	}
	if (duration_ms > 600000U) {
		duration_ms = 600000U;
	}
	if (g_grad_active) {
		return -EBUSY;
	}
	g_grad_duration_ms = duration_ms;
	g_grad_stop = false;
	g_grad_active = true;
	return 0;
}

void imu_gradient_stop(void)
{
	if (g_grad_active) {
		g_grad_stop = true;
	}
}

bool imu_gradient_active(void)
{
	return g_grad_active;
}

static void imu_usage(const struct shell *sh)
{
	shell_print(sh,
		    "usage: imu info | reset | on | off | read [count] [period_ms]");
	shell_print(sh,
		    "       imu regs [start] [len] | rr <reg> [len] | wr <reg> <val>");
	shell_print(sh, "       imu fifo [ms] | monitor [sec] [period_ms] | pinscan [ms]");
	shell_print(sh, "       imu tap single|double|off | wake on|off | d6d on|off | tilt on|off");
	shell_print(sh, "       imu record [sec]  (FIFO 104 Hz gyro+accel stream; LED maps accel XYZ to RGB)");
	shell_print(sh, "       imu gradient [sec]  (live LED gradient: tint dir→hue, tilt/motion→brightness; default 60 s)");
}

static int cmd_imu(const struct shell *sh, size_t argc, char **argv)
{
	if (argc < 2) {
		imu_usage(sh);
		return -EINVAL;
	}
	if (strcmp(argv[1], "info") == 0) {
		return imu_cmd_info(sh);
	}
	if (strcmp(argv[1], "reset") == 0) {
		return imu_cmd_reset(sh);
	}
	if (strcmp(argv[1], "on") == 0) {
		return imu_cmd_on(sh);
	}
	if (strcmp(argv[1], "off") == 0) {
		return imu_cmd_off(sh);
	}
	if (strcmp(argv[1], "read") == 0) {
		return imu_cmd_read(sh, argc, argv);
	}
	if (strcmp(argv[1], "regs") == 0) {
		return imu_cmd_regs(sh, argc, argv);
	}
	if (strcmp(argv[1], "rr") == 0) {
		return imu_cmd_rr(sh, argc, argv);
	}
	if (strcmp(argv[1], "wr") == 0) {
		return imu_cmd_wr(sh, argc, argv);
	}
	if (strcmp(argv[1], "fifo") == 0) {
		return imu_cmd_fifo(sh, argc, argv);
	}
	if (strcmp(argv[1], "record") == 0) {
		return imu_cmd_record(sh, argc, argv);
	}
	if (strcmp(argv[1], "gradient") == 0) {
		return imu_cmd_gradient(sh, argc, argv);
	}
	if (strcmp(argv[1], "tap") == 0) {
		return imu_cmd_tap(sh, argc, argv);
	}
	if (strcmp(argv[1], "wake") == 0) {
		return imu_cmd_wake(sh, argc, argv);
	}
	if (strcmp(argv[1], "d6d") == 0) {
		return imu_cmd_d6d(sh, argc, argv);
	}
	if (strcmp(argv[1], "tilt") == 0) {
		return imu_cmd_tilt(sh, argc, argv);
	}
	if (strcmp(argv[1], "monitor") == 0) {
		return imu_cmd_monitor(sh, argc, argv);
	}
	if (strcmp(argv[1], "pinscan") == 0) {
		return imu_cmd_pinscan(sh, argc, argv);
	}
	imu_usage(sh);
	return -EINVAL;
}

SHELL_CMD_REGISTER(imu, NULL,
		   "LSM6DSM IMU bring-up test (I2C1 0x6A, read/write/motion/fifo/tap/pinscan)",
		   cmd_imu);
