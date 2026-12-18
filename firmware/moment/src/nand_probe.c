/* SPDX-License-Identifier: Apache-2.0
 * Minimal one-shot READ-ONLY external SPI NAND probe for the moment profile.
 * Pin map per COREkunas RePendant hardware/driver authority:
 *   SPIM4 @ 0x5000a000: SCK P1.08(40), MOSI P1.09(41), MISO P1.10(42)
 *   aux P1.07(39): output HIGH only, never driven LOW
 *   CS array {P1.17? no: P1.13(45), P1.15(47), P1.11(43), P1.12(44)} = chip 01..04
 *
 * Commands used: READ ID 0x9F, GET FEATURE 0x0F, SET FEATURE 0x1F (only to
 * switch feature B0 to OTP/unique-ID mode 0x40 and restore exact initial value
 * with readback verify), PAGE READ 0x13 to row 0, READ FROM CACHE 0x03.
 * NO WREN/WRDI/PROGRAM/LOAD/ERASE/ARRAY WRITE/RESET command exists.
 * Array content is never modified; no erase/program is issued.
 */
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <soc.h>
#include <hal/nrf_gpio.h>
#include <hal/nrf_spim.h>
#include <nrfx.h>
#include <zephyr/devicetree.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include "nand_probe.h"

#define NAND_PROBE_SPIM_BASE 0x5000a000UL
#define NAND_PROBE_SCK 40U
#define NAND_PROBE_MOSI 41U
#define NAND_PROBE_MISO 42U
#define NAND_PROBE_AUX 39U /* P1.07: HIGH only */
#define NAND_PROBE_AUX_SETTLE_US 5000U
#define NAND_PROBE_EVENT_US 500000U
#define NAND_PROBE_POLL_LIMIT 500000U
#define NAND_PROBE_UID_BYTES 512U
#define NAND_PROBE_RAW_BYTES 4352U
#define NAND_PROBE_XFER_MAX (4U + NAND_PROBE_RAW_BYTES)

BUILD_ASSERT(!IS_ENABLED(CONFIG_SPI) && !IS_ENABLED(CONFIG_NRFX_SPIM4),
	     "Read-only NAND probe requires direct dormant SPIM4 (no SPI driver)");

static NRF_SPIM_Type *const nand_spim = (NRF_SPIM_Type *)NAND_PROBE_SPIM_BASE;
static const uint32_t cs_pins[4] = { 45U, 47U, 43U, 44U };
static const uint32_t cs_pin_names[4] = { 13U, 15U, 11U, 12U }; /* P1.xx */
static const uint32_t bus_pins[3] = { NAND_PROBE_SCK, NAND_PROBE_MOSI,
				      NAND_PROBE_MISO };
static _Alignas(4) uint8_t xfer_tx[NAND_PROBE_XFER_MAX];
static _Alignas(4) uint8_t xfer_rx[NAND_PROBE_XFER_MAX];
static _Alignas(4) uint8_t raw_page[NAND_PROBE_RAW_BYTES];

static bool probe_attempted;

static void erratum135(bool enable)
{
	if (NRF_ERRATA_DYNAMIC_CHECK(53, 135)) {
		*(volatile uint32_t *)((uintptr_t)nand_spim + 0xc04U) =
			enable ? 1U : 0U;
	}
}

static bool wait_event(nrf_spim_event_t event)
{
	uint32_t begin = k_cycle_get_32();
	uint32_t limit = k_us_to_cyc_ceil32(NAND_PROBE_EVENT_US);

	for (uint32_t poll = 0; poll < NAND_PROBE_POLL_LIMIT; ++poll) {
		if ((uint32_t)(k_cycle_get_32() - begin) >= limit) {
			return false;
		}
		if (nrf_spim_event_check(nand_spim, event)) {
			return true;
		}
		k_busy_wait(1);
	}
	return false;
}

static bool all_cs_high(void)
{
	bool good = true;

	for (size_t i = 0; i < ARRAY_SIZE(cs_pins); i++) {
		nrf_gpio_pin_set(cs_pins[i]);
		good = good && (nrf_gpio_pin_out_read(cs_pins[i]) == 1U);
	}
	return good;
}

static bool observe_aux_high(void)
{
	return NRF_P1->PIN_CNF[NAND_PROBE_AUX - 32U] == 3U &&
	       nrf_gpio_pin_out_read(NAND_PROBE_AUX) == 1U;
}

static bool pins_idle(void)
{
	if (NRF_P1->PIN_CNF[NAND_PROBE_AUX - 32U] != 2U) {
		return false;
	}
	for (size_t i = 0; i < ARRAY_SIZE(bus_pins); i++) {
		if (NRF_P1->PIN_CNF[bus_pins[i] - 32U] != 2U) {
			return false;
		}
	}
	for (size_t i = 0; i < ARRAY_SIZE(cs_pins); i++) {
		if (NRF_P1->PIN_CNF[cs_pins[i] - 32U] != 2U) {
			return false;
		}
	}
	return true;
}

/* Full-duplex transfer using already-prepared xfer_tx[0..len) / xfer_rx.
 * Selected CS stays low for the complete frame, all CS high afterward. */
static int spi_xfer(uint8_t index, size_t len, bool *stopped)
{
	if (index >= 4U || len == 0U || len > sizeof(xfer_tx)) {
		return -EINVAL;
	}
	*stopped = false;
	nrf_spim_event_clear(nand_spim, NRF_SPIM_EVENT_END);
	nrf_spim_event_clear(nand_spim, NRF_SPIM_EVENT_STOPPED);
	nrf_spim_tx_buffer_set(nand_spim, xfer_tx, len);
	nrf_spim_rx_buffer_set(nand_spim, xfer_rx, len);
	if (!all_cs_high()) {
		return -EIO;
	}
	nrf_gpio_pin_clear(cs_pins[index]);
	k_busy_wait(2);
	__DMB();
	nrf_spim_task_trigger(nand_spim, NRF_SPIM_TASK_START);
	bool ended = wait_event(NRF_SPIM_EVENT_END);
	bool high = all_cs_high();
	nrf_spim_event_clear(nand_spim, NRF_SPIM_EVENT_STOPPED);
	nrf_spim_task_trigger(nand_spim, NRF_SPIM_TASK_STOP);
	if (!wait_event(NRF_SPIM_EVENT_STOPPED)) {
		return -EBUSY;
	}
	__DMB();
	*stopped = true;
	uint16_t tx_amount = nrf_spim_tx_amount_get(nand_spim);
	uint16_t rx_amount = nrf_spim_rx_amount_get(nand_spim);
	bool amounts = tx_amount == len && rx_amount == len;
	if (!ended) {
		return -ETIMEDOUT;
	}
	if (!high || !amounts) {
		return -EIO;
	}
	return 0;
}

static int read_id(uint8_t index, uint8_t out[4], bool *stopped)
{
	memset(xfer_tx, 0, 4);
	memset(xfer_rx, 0, 4);
	xfer_tx[0] = 0x9f;
	int rc = spi_xfer(index, 4, stopped);

	if (rc != 0) {
		return rc;
	}
	memcpy(out, xfer_rx, 4);
	return 0;
}

static int get_feature(uint8_t index, uint8_t addr, uint8_t *value,
		       bool *stopped)
{
	memset(xfer_tx, 0, 4);
	memset(xfer_rx, 0, 4);
	xfer_tx[0] = 0x0f;
	xfer_tx[1] = addr;
	int rc = spi_xfer(index, 3, stopped);

	if (rc != 0) {
		return rc;
	}
	*value = xfer_rx[2];
	return 0;
}

static int set_feature(uint8_t index, uint8_t addr, uint8_t value,
		       bool *stopped)
{
	memset(xfer_tx, 0, 4);
	memset(xfer_rx, 0, 4);
	xfer_tx[0] = 0x1f;
	xfer_tx[1] = addr;
	xfer_tx[2] = value;
	return spi_xfer(index, 3, stopped);
}

static int page_read_row0(uint8_t index, bool *stopped)
{
	memset(xfer_tx, 0, 4);
	memset(xfer_rx, 0, 4);
	xfer_tx[0] = 0x13; /* PAGE READ, address 0x000000 (unique-ID page) */
	return spi_xfer(index, 4, stopped);
}

static int wait_ready(uint8_t index, bool *stopped)
{
	for (int i = 0; i < 200; i++) {
		uint8_t status = 0xff;
		int rc = get_feature(index, 0xC0, &status, stopped);

		if (rc != 0) {
			return rc;
		}
		if ((status & 0x01U) == 0U) {
			return 0;
		}
		k_busy_wait(100);
	}
	return -ETIMEDOUT;
}

static int read_cache_512(uint8_t index, uint8_t out[512], bool *stopped)
{
	const size_t len = 4U + NAND_PROBE_UID_BYTES;

	memset(xfer_tx, 0, len);
	memset(xfer_rx, 0, len);
	xfer_tx[0] = 0x03; /* READ FROM CACHE, column 0, dummy byte, 512 data */
	int rc = spi_xfer(index, len, stopped);

	if (rc != 0) {
		return rc;
	}
	memcpy(out, xfer_rx + 4U, NAND_PROBE_UID_BYTES);
	return 0;
}

static int read_unique_id(uint8_t index, uint8_t uid[16], uint8_t *copy_out,
			  bool *restored, bool *stopped)
{
	static uint8_t cache[512];
	uint8_t original_b0 = 0;
	bool restore_needed = false;
	int rc = get_feature(index, 0xB0, &original_b0, stopped);

	*restored = false;
	if (rc != 0) {
		return rc;
	}
	rc = set_feature(index, 0xB0, 0x40, stopped); /* OTP unique-ID page */
	if (rc != 0) {
		return rc;
	}
	restore_needed = true;
	rc = page_read_row0(index, stopped);
	if (rc == 0) {
		rc = wait_ready(index, stopped);
	}
	if (rc == 0) {
		rc = read_cache_512(index, cache, stopped);
	}
	if (rc == 0) {
		bool found = false;

		for (uint8_t c = 0; c < 16U; c++) {
			const uint8_t *copy = cache + (size_t)c * 32U;
			bool complement_ok = true;

			for (size_t i = 0; i < 16U; i++) {
				if ((uint8_t)(copy[i] ^ copy[16U + i]) != 0xFFU) {
					complement_ok = false;
					break;
				}
			}
			if (complement_ok) {
				memcpy(uid, copy, 16U);
				*copy_out = c;
				found = true;
				break;
			}
		}
		if (!found) {
			rc = -EBADMSG;
		}
	}
	if (restore_needed) {
		/* Restore exact initial B0 value; verify by readback. Never leave
		 * OTP unique-ID mode active, including on error paths. */
		int rrc = set_feature(index, 0xB0, original_b0, stopped);

		if (rrc == 0) {
			uint8_t check = 0;

			rrc = get_feature(index, 0xB0, &check, stopped);
			if (rrc == 0 && check != original_b0) {
				rrc = -EIO;
			}
		}
		if (rrc == 0) {
			*restored = true;
		} else if (rc == 0) {
			rc = rrc;
		}
	}
	return rc;
}

void nand_probe_run(struct nand_probe_result *out)
{
	if (out == NULL) {
		return;
	}
	memset(out, 0, sizeof(*out));
	out->uid_distinct_cs1_cs3 = -1;
	if (probe_attempted) {
		out->rc = -EALREADY;
		return;
	}
	probe_attempted = true;

	if (!pins_idle()) {
		out->rc = -EPERM;
		return;
	}
	if (!all_cs_high()) {
		out->rc = -EIO;
		return;
	}
	for (size_t i = 0; i < ARRAY_SIZE(cs_pins); i++) {
		nrf_gpio_cfg_output(cs_pins[i]);
	}
	for (size_t i = 0; i < ARRAY_SIZE(cs_pins); i++) {
		if (nrf_gpio_pin_out_read(cs_pins[i]) != 1U) {
			out->rc = -EIO;
			return;
		}
	}
	nrf_gpio_pin_set(NAND_PROBE_AUX);
	if (nrf_gpio_pin_out_read(NAND_PROBE_AUX) != 1U) {
		out->rc = -EIO;
		return;
	}
	nrf_gpio_cfg_output(NAND_PROBE_AUX);
	if (!observe_aux_high()) {
		out->rc = -EIO;
		return;
	}
	out->aux_high = true;
	k_busy_wait(NAND_PROBE_AUX_SETTLE_US);

	nrf_gpio_pin_clear(NAND_PROBE_SCK);
	nrf_gpio_pin_clear(NAND_PROBE_MOSI);
	nrf_gpio_cfg_output(NAND_PROBE_SCK);
	nrf_gpio_cfg_output(NAND_PROBE_MOSI);
	nrf_gpio_cfg_input(NAND_PROBE_MISO, NRF_GPIO_PIN_NOPULL);

	nrf_spim_frequency_set(nand_spim, NRF_SPIM_FREQ_125K);
	nrf_spim_configure(nand_spim, NRF_SPIM_MODE_0,
			   NRF_SPIM_BIT_ORDER_MSB_FIRST);
	nrf_spim_orc_set(nand_spim, 0);
	nrf_spim_iftiming_set(nand_spim, 0);
	nrf_spim_pins_set(nand_spim, NAND_PROBE_SCK, NAND_PROBE_MOSI,
			  NAND_PROBE_MISO);
	if (nand_spim->FREQUENCY != (uint32_t)NRF_SPIM_FREQ_125K ||
	    nand_spim->PSEL.SCK != NAND_PROBE_SCK ||
	    nand_spim->PSEL.MOSI != NAND_PROBE_MOSI ||
	    nand_spim->PSEL.MISO != NAND_PROBE_MISO ||
	    NRF_P1->PIN_CNF[8] != 3U || NRF_P1->PIN_CNF[9] != 3U ||
	    NRF_P1->PIN_CNF[10] != 0U) {
		out->rc = -EIO;
		goto cleanup;
	}
	erratum135(true);
	nrf_spim_enable(nand_spim);
	if (!nrf_spim_enable_check(nand_spim)) {
		out->rc = -EIO;
		goto cleanup;
	}
	out->entered_bus = true;

	bool all_done = true;

	for (uint8_t i = 0; i < 4U; i++) {
		uint8_t first[4] = { 0 };
		bool consistent = true;

		for (uint8_t c = 0; c < 3U; c++) {
			uint8_t got[4];
			int rc = read_id(i, got, &out->stopped);

			if (rc != 0) {
				out->cs_rc[i] = rc;
				consistent = false;
				all_done = false;
				break;
			}
			if (c == 0U) {
				memcpy(first, got, sizeof(first));
			} else if (memcmp(first, got, sizeof(first)) != 0) {
				consistent = false;
			}
		}
		memcpy(out->rx[i], first, sizeof(first));
		out->consistent[i] = consistent;
		out->matched[i] = consistent && first[2] == 0x2CU &&
				  first[3] == 0x35U;
		if (!consistent) {
			all_done = false;
		}
	}
	if (all_done) {
		for (uint8_t i = 0; i < 4U; i++) {
			if (!out->matched[i]) {
				continue;
			}
			int urc = read_unique_id(i, out->uid[i], &out->uid_copy[i],
						 &out->uid_restored[i],
						 &out->stopped);
			out->uid_rc[i] = urc;
			out->uid_ok[i] = (urc == 0);
			if (!out->stopped) {
				all_done = false;
				break;
			}
		}
	}
	if (out->uid_ok[1] && out->uid_ok[3]) {
		out->uid_distinct_cs1_cs3 =
			(memcmp(out->uid[1], out->uid[3], 16U) != 0) ? 1 : 0;
	}
	out->rc = all_done ? 0 : (out->rc != 0 ? out->rc : -EIO);
	(void)all_cs_high();

cleanup:
	if (out->stopped) {
		nrf_spim_disable(nand_spim);
		if (nand_spim->ENABLE == 0U) {
			erratum135(false);
			nrf_spim_pins_set(nand_spim, NRF_SPIM_PIN_NOT_CONNECTED,
					  NRF_SPIM_PIN_NOT_CONNECTED,
					  NRF_SPIM_PIN_NOT_CONNECTED);
			nrf_spim_tx_buffer_set(nand_spim, NULL, 0);
			nrf_spim_rx_buffer_set(nand_spim, NULL, 0);
			for (size_t i = 0; i < ARRAY_SIZE(bus_pins); i++) {
				nrf_gpio_cfg_default(bus_pins[i]);
			}
			bool released = ((nand_spim->PSEL.SCK & BIT(31)) != 0U) &&
					((nand_spim->PSEL.MOSI & BIT(31)) != 0U) &&
					((nand_spim->PSEL.MISO & BIT(31)) != 0U);
			for (size_t i = 0; i < ARRAY_SIZE(bus_pins); i++) {
				released = released &&
					   NRF_P1->PIN_CNF[bus_pins[i] - 32U] == 2U;
			}
			out->bus_released = released;
			volatile uint8_t *wipe = xfer_rx;

			for (size_t i = 0; i < sizeof(xfer_rx); i++) {
				wipe[i] = 0;
			}
		}
	}
	(void)all_cs_high();
	out->aux_high = observe_aux_high();
}

static void print_hex16(const struct shell *sh, const uint8_t *p)
{
	char hex[33];

	for (size_t i = 0; i < 16U; i++) {
		static const char d[] = "0123456789abcdef";

		hex[i * 2U] = d[p[i] >> 4];
		hex[i * 2U + 1U] = d[p[i] & 0x0FU];
	}
	hex[32] = '\0';
	shell_print(sh, "%s", hex);
}

static int cmd_nandprobe(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	struct nand_probe_result r;

	shell_print(sh, "NANDPROBE_BEGIN mode=read_only id=0x9F unique_id_otp; no array erase/program/load/write; feature B0 restored+verified; one-shot");
	nand_probe_run(&r);
	for (uint8_t i = 0; i < 4U; i++) {
		shell_print(sh,
			    "NANDPROBE cs=%u pin=P1.%u rc=%d id=%02x %02x %02x %02x consistent=%d matched_micron_2c35=%d",
			    i, cs_pin_names[i], r.cs_rc[i], r.rx[i][0],
			    r.rx[i][1], r.rx[i][2], r.rx[i][3],
			    r.consistent[i] ? 1 : 0, r.matched[i] ? 1 : 0);
	}
	for (uint8_t i = 0; i < 4U; i++) {
		if (!r.matched[i] && r.uid_rc[i] == 0 && !r.uid_ok[i]) {
			continue;
		}
		shell_print(sh,
			    "NANDPROBE_UID cs=%u pin=P1.%u rc=%d copy=%u restored=%d uid=",
			    i, cs_pin_names[i], r.uid_rc[i], r.uid_copy[i],
			    r.uid_restored[i] ? 1 : 0);
		print_hex16(sh, r.uid[i]);
	}
	shell_print(sh,
		    "NANDPROBE_DONE rc=%d entered_bus=%d stopped=%d aux_high=%d bus_released=%d unique_distinct_cs1_cs3=%d one_shot=1",
		    r.rc, r.entered_bus ? 1 : 0, r.stopped ? 1 : 0,
		    r.aux_high ? 1 : 0, r.bus_released ? 1 : 0,
		    r.uid_distinct_cs1_cs3);
	return r.rc;
}

SHELL_CMD_REGISTER(nandprobe, NULL,
		   "One-shot READ-ONLY NAND probe: 0x9F ID + unique-ID page (B0 restored; no erase/program/array write)",
		   cmd_nandprobe);

/* ---- selected raw page read-only backup/verifier (repeatable commands) ---- */
static uint32_t crc32_ieee_local(const uint8_t *data, size_t len)
{
	uint32_t crc = 0xFFFFFFFFU;

	for (size_t i = 0; i < len; i++) {
		crc ^= data[i];
		for (int b = 0; b < 8; b++) {
			crc = (crc & 1U) ? ((crc >> 1) ^ 0xEDB88320U) : (crc >> 1);
		}
	}
	return ~crc;
}

static bool raw_bus_pins_released(void)
{
	for (size_t i = 0; i < ARRAY_SIZE(bus_pins); i++) {
		if (NRF_P1->PIN_CNF[bus_pins[i] - 32U] != 2U) {
			return false;
		}
	}
	return true;
}

static bool raw_cs_outputs_high(void)
{
	for (size_t i = 0; i < ARRAY_SIZE(cs_pins); i++) {
		if (NRF_P1->PIN_CNF[cs_pins[i] - 32U] != 3U ||
		    nrf_gpio_pin_out_read(cs_pins[i]) != 1U) {
			return false;
		}
	}
	return true;
}

/* Re-enter SPIM4 from either reset-idle pins or the safe state left by a prior
 * cleanup (CS/aux outputs high, bus pins default inputs). */
static int raw_bus_enter(bool *stopped)
{
	bool fresh = pins_idle();

	if (!fresh) {
		if (!raw_bus_pins_released() || !raw_cs_outputs_high() ||
		    !observe_aux_high()) {
			return -EPERM;
		}
	} else {
		if (!all_cs_high()) {
			return -EIO;
		}
		for (size_t i = 0; i < ARRAY_SIZE(cs_pins); i++) {
			nrf_gpio_cfg_output(cs_pins[i]);
		}
		for (size_t i = 0; i < ARRAY_SIZE(cs_pins); i++) {
			if (nrf_gpio_pin_out_read(cs_pins[i]) != 1U) {
				return -EIO;
			}
		}
		nrf_gpio_pin_set(NAND_PROBE_AUX);
		if (nrf_gpio_pin_out_read(NAND_PROBE_AUX) != 1U) {
			return -EIO;
		}
		nrf_gpio_cfg_output(NAND_PROBE_AUX);
		if (!observe_aux_high()) {
			return -EIO;
		}
		k_busy_wait(NAND_PROBE_AUX_SETTLE_US);
	}
	nrf_gpio_pin_clear(NAND_PROBE_SCK);
	nrf_gpio_pin_clear(NAND_PROBE_MOSI);
	nrf_gpio_cfg_output(NAND_PROBE_SCK);
	nrf_gpio_cfg_output(NAND_PROBE_MOSI);
	nrf_gpio_cfg_input(NAND_PROBE_MISO, NRF_GPIO_PIN_NOPULL);
	nrf_spim_frequency_set(nand_spim, NRF_SPIM_FREQ_125K);
	nrf_spim_configure(nand_spim, NRF_SPIM_MODE_0,
			   NRF_SPIM_BIT_ORDER_MSB_FIRST);
	nrf_spim_orc_set(nand_spim, 0);
	nrf_spim_iftiming_set(nand_spim, 0);
	nrf_spim_pins_set(nand_spim, NAND_PROBE_SCK, NAND_PROBE_MOSI,
			  NAND_PROBE_MISO);
	if (nand_spim->FREQUENCY != (uint32_t)NRF_SPIM_FREQ_125K ||
	    nand_spim->PSEL.SCK != NAND_PROBE_SCK ||
	    nand_spim->PSEL.MOSI != NAND_PROBE_MOSI ||
	    nand_spim->PSEL.MISO != NAND_PROBE_MISO ||
	    NRF_P1->PIN_CNF[8] != 3U || NRF_P1->PIN_CNF[9] != 3U ||
	    NRF_P1->PIN_CNF[10] != 0U) {
		return -EIO;
	}
	erratum135(true);
	nrf_spim_enable(nand_spim);
	if (!nrf_spim_enable_check(nand_spim)) {
		return -EIO;
	}
	*stopped = true;
	return 0;
}

static void raw_bus_leave(bool *stopped, bool *bus_released, bool *aux_high)
{
	if (*stopped) {
		nrf_spim_disable(nand_spim);
		if (nand_spim->ENABLE == 0U) {
			erratum135(false);
			nrf_spim_pins_set(nand_spim, NRF_SPIM_PIN_NOT_CONNECTED,
					  NRF_SPIM_PIN_NOT_CONNECTED,
					  NRF_SPIM_PIN_NOT_CONNECTED);
			nrf_spim_tx_buffer_set(nand_spim, NULL, 0);
			nrf_spim_rx_buffer_set(nand_spim, NULL, 0);
			for (size_t i = 0; i < ARRAY_SIZE(bus_pins); i++) {
				nrf_gpio_cfg_default(bus_pins[i]);
			}
			bool released = ((nand_spim->PSEL.SCK & BIT(31)) != 0U) &&
					((nand_spim->PSEL.MOSI & BIT(31)) != 0U) &&
					((nand_spim->PSEL.MISO & BIT(31)) != 0U);
			for (size_t i = 0; i < ARRAY_SIZE(bus_pins); i++) {
				released = released &&
					   NRF_P1->PIN_CNF[bus_pins[i] - 32U] == 2U;
			}
			*bus_released = released;
			volatile uint8_t *wipe = xfer_rx;

			for (size_t i = 0; i < sizeof(xfer_rx); i++) {
				wipe[i] = 0;
			}
		}
	}
	(void)all_cs_high();
	*aux_high = observe_aux_high();
}

static int wait_ready_status(uint8_t index, uint8_t *status_out,
			     uint8_t *ecc_out, bool *stopped)
{
	for (int i = 0; i < 200; i++) {
		uint8_t status = 0xff;
		int rc = get_feature(index, 0xC0, &status, stopped);

		if (rc != 0) {
			return rc;
		}
		if ((status & 0x01U) != 0U) {
			k_busy_wait(100);
			continue;
		}
		if ((status & 0x8EU) != 0U) {
			*status_out = status;
			return -EIO;
		}
		uint8_t ecc = (status >> 4) & 7U;

		*status_out = status;
		*ecc_out = ecc;
		if (ecc == 2U || ecc == 4U || ecc == 6U || ecc == 7U) {
			return -EIO;
		}
		return 0;
	}
	return -ETIMEDOUT;
}

/* Read a 4352-byte raw page (main 4096 + spare 256) from one Micron die.
 * Strictly read-only: no SET FEATURE, no array write/erase/program/load. */
static int raw_read_one_page(uint8_t index, uint32_t row, uint8_t out[4352],
			     uint8_t *status_out, uint8_t *ecc_out,
			     uint8_t *config_out, bool *clean_out)
{
	bool stopped = true;
	bool entered = false;
	bool bus_released = false;
	bool aux_high = false;
	int rc = raw_bus_enter(&stopped);

	*clean_out = false;
	*status_out = 0;
	*ecc_out = 0xFF;
	*config_out = 0;
	if (rc != 0) {
		return rc;
	}
	entered = true;
	uint8_t id[4] = { 0 };

	rc = read_id(index, id, &stopped);
	if (rc == 0 && (id[2] != 0x2CU || id[3] != 0x35U)) {
		rc = -ENODEV;
	}
	uint8_t config = 0;

	if (rc == 0) {
		rc = get_feature(index, 0xB0, &config, &stopped);
		*config_out = config;
		if (rc == 0 && config != 0x10U) {
			/* Do not alter features; unexpected config refuses read. */
			rc = -EPERM;
		}
	}
	if (rc == 0) {
		memset(xfer_tx, 0, 4);
		memset(xfer_rx, 0, 4);
		xfer_tx[0] = 0x13; /* PAGE READ: 3-byte big-endian row address */
		xfer_tx[1] = (uint8_t)(row >> 16);
		xfer_tx[2] = (uint8_t)(row >> 8);
		xfer_tx[3] = (uint8_t)row;
		rc = spi_xfer(index, 4, &stopped);
	}
	if (rc == 0) {
		rc = wait_ready_status(index, status_out, ecc_out, &stopped);
	}
	if (rc == 0) {
		const size_t len = 4U + NAND_PROBE_RAW_BYTES;

		memset(xfer_tx, 0, len);
		memset(xfer_rx, 0, len);
		xfer_tx[0] = 0x03; /* READ FROM CACHE column 0 + dummy, raw bytes */
		rc = spi_xfer(index, len, &stopped);
		if (rc == 0) {
			memcpy(out, xfer_rx + 4U, NAND_PROBE_RAW_BYTES);
		}
	}
	if (entered) {
		raw_bus_leave(&stopped, &bus_released, &aux_high);
		*clean_out = stopped && bus_released && aux_high;
	}
	return rc;
}

static int cmd_nandread(const struct shell *sh, size_t argc, char **argv)
{
	bool dump = false;

	if (argc < 3 || argc > 4 ||
	    (argc == 4 && strcmp(argv[3], "dump") != 0)) {
		shell_print(sh, "usage: nandread <cs 0..3> <row 0..131071> [dump]");
		return -EINVAL;
	}
	char *end = NULL;
	unsigned long cs = strtoul(argv[1], &end, 0);

	if (end == argv[1] || *end != '\0' || cs >= 4UL) {
		shell_error(sh, "invalid cs: %s", argv[1]);
		return -EINVAL;
	}
	end = NULL;
	unsigned long row = strtoul(argv[2], &end, 0);

	if (end == argv[2] || *end != '\0' || row >= 131072UL) {
		shell_error(sh, "invalid row (0..131071): %s", argv[2]);
		return -EINVAL;
	}
	dump = (argc == 4);
	uint8_t status = 0;
	uint8_t ecc = 0;
	uint8_t config = 0;
	bool clean = false;
	int rc = raw_read_one_page((uint8_t)cs, (uint32_t)row, raw_page,
				   &status, &ecc, &config, &clean);
	uint32_t crc = (rc == 0) ? crc32_ieee_local(raw_page, NAND_PROBE_RAW_BYTES) : 0U;

	shell_print(sh,
		    "NANDREAD_BEGIN cs=%lu pin=P1.%u row=%lu len=%u status=0x%02x ecc=%u config=0x%02x crc=%08x clean=%d rc=%d",
		    cs, cs_pin_names[cs], row, (unsigned)NAND_PROBE_RAW_BYTES,
		    status, ecc, config, crc, clean ? 1 : 0, rc);
	if (rc == 0 && dump) {
		static const char digits[] = "0123456789abcdef";
		char hex[32U * 2U + 1U];

		for (size_t off = 0; off < NAND_PROBE_RAW_BYTES; off += 32U) {
			for (size_t i = 0; i < 32U; i++) {
				hex[i * 2U] = digits[raw_page[off + i] >> 4];
				hex[i * 2U + 1U] = digits[raw_page[off + i] & 0x0FU];
			}
			hex[64] = '\0';
			shell_print(sh, "NANDREAD_CHUNK %lu %lu %u %s", cs, row,
				    (unsigned)off, hex);
		}
		shell_print(sh, "NANDREAD_DONE cs=%lu row=%lu len=%u crc=%08x clean=%d rc=0",
			    cs, row, (unsigned)NAND_PROBE_RAW_BYTES, crc,
			    clean ? 1 : 0);
	}
	volatile uint8_t *wipe = raw_page;

	for (size_t i = 0; i < sizeof(raw_page); i++) {
		wipe[i] = 0;
	}
	return rc;
}

SHELL_CMD_REGISTER(nandread, NULL,
		   "Read-only raw NAND page backup/verify: nandread <cs 0..3> <row 0..131071> [dump] (no erase/program/feature write)",
		   cmd_nandread);
