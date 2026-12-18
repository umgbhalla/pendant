/* SPDX-License-Identifier: Apache-2.0
 * Minimal one-shot READ-ONLY external SPI NAND ID probe for the moment profile.
 * Pin map per COREkunas RePendant hardware/driver authority:
 *   SPIM4 @ 0x5000a000: SCK P1.08(40), MOSI P1.09(41), MISO P1.10(42)
 *   aux P1.07(39): output HIGH only, never driven LOW
 *   CS array {P1.13(45), P1.15(47), P1.11(43), P1.12(44)} = chip 01..04
 * Only command emitted: READ ID 0x9F 00 00 00 on selected CS, 3 confirmations.
 * No WREN/WRDI/SET FEATURE/PROGRAM/LOAD/ERASE/ARRAY READ/RESET command exists.
 */
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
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
#define NAND_PROBE_EVENT_US 2000U
#define NAND_PROBE_POLL_LIMIT 4096U

BUILD_ASSERT(!IS_ENABLED(CONFIG_SPI) && !IS_ENABLED(CONFIG_NRFX_SPIM4),
	     "Read-only NAND probe requires direct dormant SPIM4 (no SPI driver)");

static NRF_SPIM_Type *const nand_spim = (NRF_SPIM_Type *)NAND_PROBE_SPIM_BASE;
static const uint32_t cs_pins[4] = { 45U, 47U, 43U, 44U };
static const uint32_t cs_pin_names[4] = { 13U, 15U, 11U, 12U }; /* P1.xx */
static const uint32_t bus_pins[3] = { NAND_PROBE_SCK, NAND_PROBE_MOSI,
				      NAND_PROBE_MISO };
static _Alignas(4) uint8_t tx_buf[4] = { 0x9f, 0x00, 0x00, 0x00 };
static _Alignas(4) uint8_t rx_buf[4];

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

static int transfer_read_id(uint8_t index, uint8_t out[4], bool *stopped)
{
	if (index >= 4U) {
		return -EINVAL;
	}
	memset(rx_buf, 0, sizeof(rx_buf));
	nrf_spim_event_clear(nand_spim, NRF_SPIM_EVENT_END);
	nrf_spim_event_clear(nand_spim, NRF_SPIM_EVENT_STOPPED);
	nrf_spim_tx_buffer_set(nand_spim, tx_buf, sizeof(tx_buf));
	nrf_spim_rx_buffer_set(nand_spim, rx_buf, sizeof(rx_buf));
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
		*stopped = false;
		return -EBUSY;
	}
	__DMB();
	*stopped = true;
	uint16_t tx_amount = nrf_spim_tx_amount_get(nand_spim);
	uint16_t rx_amount = nrf_spim_rx_amount_get(nand_spim);
	bool amounts = tx_amount == sizeof(tx_buf) &&
		       rx_amount == sizeof(rx_buf);
	if (!ended) {
		return -ETIMEDOUT;
	}
	if (!high || !amounts) {
		return -EIO;
	}
	memcpy(out, rx_buf, sizeof(rx_buf));
	return 0;
}

void nand_probe_run(struct nand_probe_result *out)
{
	if (out == NULL) {
		return;
	}
	memset(out, 0, sizeof(*out));
	if (probe_attempted) {
		out->rc = -EALREADY;
		return;
	}
	probe_attempted = true;

	if (!pins_idle()) {
		out->rc = -EPERM;
		return;
	}
	/* Configure all CS outputs only after preloading HIGH latches. */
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
	/* P1.07 auxiliary/rail: preload HIGH then output; never drive LOW. */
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
			int rc = transfer_read_id(i, got, &out->stopped);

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
		if (out->cs_rc[i] == 0) {
			out->cs_rc[i] = 0;
		}
		if (!consistent) {
			all_done = false;
		}
	}
	out->rc = all_done ? 0 : -EIO;
	/* If STOP never confirmed, leave pins/buffers intact and isolated. */
	if (!out->stopped) {
		goto cleanup;
	}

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
			volatile uint8_t *wipe = rx_buf;

			for (size_t i = 0; i < sizeof(rx_buf); i++) {
				wipe[i] = 0;
			}
		}
	}
	/* Keep CS high and P1.07 high; do not drive aux LOW or release it. */
	(void)all_cs_high();
	out->aux_high = observe_aux_high();
}

static int cmd_nandprobe(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	struct nand_probe_result r;

	shell_print(sh, "NANDPROBE_BEGIN mode=read_only cmd=0x9F only; no erase/program/feature-write/array-read; one-shot");
	nand_probe_run(&r);
	for (uint8_t i = 0; i < 4U; i++) {
		shell_print(sh,
			    "NANDPROBE cs=%u pin=P1.%u rc=%d id=%02x %02x %02x %02x consistent=%d matched_micron_2c35=%d",
			    i, cs_pin_names[i], r.cs_rc[i], r.rx[i][0],
			    r.rx[i][1], r.rx[i][2], r.rx[i][3],
			    r.consistent[i] ? 1 : 0, r.matched[i] ? 1 : 0);
	}
	shell_print(sh,
		    "NANDPROBE_DONE rc=%d entered_bus=%d stopped=%d aux_high=%d bus_released=%d one_shot=1",
		    r.rc, r.entered_bus ? 1 : 0, r.stopped ? 1 : 0,
		    r.aux_high ? 1 : 0, r.bus_released ? 1 : 0);
	return r.rc;
}

SHELL_CMD_REGISTER(nandprobe, NULL,
		   "One-shot READ-ONLY NAND ID probe (0x9F only; no writes/erase/program)",
		   cmd_nandprobe);
