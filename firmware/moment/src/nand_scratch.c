/* SPDX-License-Identifier: Apache-2.0
 * Compile-time-gated one-shot single-block NAND scratch diagnostic.
 *
 * Only compiled when CMake defines PENDANT_NAND_SCRATCH_CS (1 or 3) and
 * PENDANT_NAND_SCRATCH_BLOCK (0..2047). Uses the host-tested bounded driver
 * and the verified direct SPIM4 bus access pattern from nand_probe.c.
 *
 * Pin map (moment profile):
 *   SPIM4 @ 0x5000a000: SCK P1.08(40), MOSI P1.09(41), MISO P1.10(42)
 *   aux P1.07(39): output HIGH only, never driven LOW
 *   CS {P1.13(45), P1.15(47), P1.11(43), P1.12(44)} = indices 0..3
 *   Verified Micron 2C35 dies: CS1 (index 1 / P1.15), CS3 (index 3 / P1.12)
 *
 * Command: nandscratch info
 *          nandscratch run <confirmation-token>
 * Token must exactly equal CONFIRM-ERASE-CS<cs>-BLOCK<block>.
 * No feature writes; one shot; refusal happens before any SPI transfer.
 */
#if defined(PENDANT_NAND_SCRATCH_BLOCK) && defined(PENDANT_NAND_SCRATCH_CS)

#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include <soc.h>
#include <hal/nrf_gpio.h>
#include <hal/nrf_spim.h>
#include <nrfx.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/util.h>

#include "nand_bounded.h"
#include "nand_scratch.h"

/* Provided by main.c (edited separately) so scratch refuses active audio. */
extern bool pendant_moment_audio_busy(void);

#define NAND_SCRATCH_SPIM_BASE 0x5000a000UL
#define NAND_SCRATCH_SCK 40U
#define NAND_SCRATCH_MOSI 41U
#define NAND_SCRATCH_MISO 42U
#define NAND_SCRATCH_AUX 39U /* P1.07: HIGH only */
#define NAND_SCRATCH_AUX_SETTLE_US 5000U
#define NAND_SCRATCH_EVENT_US 500000U
#define NAND_SCRATCH_POLL_LIMIT 500000U
#define NAND_SCRATCH_XFER_MAX NAND_BOUNDED_CMD_BYTES

#define NAND_SCRATCH_CS ((uint8_t)PENDANT_NAND_SCRATCH_CS)
#define NAND_SCRATCH_BLOCK ((uint32_t)PENDANT_NAND_SCRATCH_BLOCK)

BUILD_ASSERT(!IS_ENABLED(CONFIG_SPI) && !IS_ENABLED(CONFIG_NRFX_SPIM4),
	     "NAND scratch requires direct dormant SPIM4 (no SPI driver)");
BUILD_ASSERT(PENDANT_NAND_SCRATCH_CS == 1 || PENDANT_NAND_SCRATCH_CS == 3,
	     "PENDANT_NAND_SCRATCH_CS must be 1 (P1.15) or 3 (P1.12)");
BUILD_ASSERT(PENDANT_NAND_SCRATCH_BLOCK < NAND_BOUNDED_BLOCKS_TOTAL,
	     "PENDANT_NAND_SCRATCH_BLOCK must be 0..2047");

static NRF_SPIM_Type *const nand_spim =
	(NRF_SPIM_Type *)NAND_SCRATCH_SPIM_BASE;
static const uint32_t cs_pins[4] = { 45U, 47U, 43U, 44U };
static const uint32_t cs_pin_names[4] = { 13U, 15U, 11U, 12U }; /* P1.xx */
static const uint32_t bus_pins[3] = { NAND_SCRATCH_SCK, NAND_SCRATCH_MOSI,
				      NAND_SCRATCH_MISO };

/* Small opcodes go through aligned 16-B staging; large program/read transfers
 * use the driver's already-aligned tx_work/rx_work buffers directly. */
#define NAND_SCRATCH_SMALL_BYTES 16U
static _Alignas(4) uint8_t small_tx[NAND_SCRATCH_SMALL_BYTES];
static _Alignas(4) uint8_t small_rx[NAND_SCRATCH_SMALL_BYTES];
static _Alignas(4) uint8_t tx_work[NAND_BOUNDED_CMD_BYTES];
static _Alignas(4) uint8_t rx_work[NAND_BOUNDED_CMD_BYTES];
static _Alignas(4) uint8_t page_pattern[NAND_BOUNDED_RAW_BYTES];
static _Alignas(4) uint8_t page_read[NAND_BOUNDED_RAW_BYTES];

static volatile bool scratch_active;
static bool bus_ready;
static bool bus_touched;
static bool stop_failed;

static void wipe_bytes(void *buf, size_t len)
{
	volatile uint8_t *p = (volatile uint8_t *)buf;

	for (size_t i = 0; i < len; i++) {
		p[i] = 0;
	}
}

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
	uint32_t limit = k_us_to_cyc_ceil32(NAND_SCRATCH_EVENT_US);

	for (uint32_t poll = 0; poll < NAND_SCRATCH_POLL_LIMIT; ++poll) {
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
	return NRF_P1->PIN_CNF[NAND_SCRATCH_AUX - 32U] == 3U &&
	       nrf_gpio_pin_out_read(NAND_SCRATCH_AUX) == 1U;
}

static bool pins_idle(void)
{
	if (NRF_P1->PIN_CNF[NAND_SCRATCH_AUX - 32U] != 2U) {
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

/* One full-duplex frame on the configured die. Selected CS stays low for the
 * complete frame, all CS high afterward; STOP is always attempted and the
 * STOPPED event/amounts are checked. Staging buffers are static and aligned
 * for EasyDMA regardless of caller stack alignment. */
static int raw_spi_xfer(uint8_t index, const uint8_t *tx, uint8_t *rx,
			size_t len, bool *stopped)
{
	if (index >= ARRAY_SIZE(cs_pins) || tx == NULL || rx == NULL ||
	    len == 0U || len > NAND_SCRATCH_XFER_MAX) {
		return -EINVAL;
	}
	if (!bus_ready) {
		return -EIO;
	}
	*stopped = false;
	nrf_spim_event_clear(nand_spim, NRF_SPIM_EVENT_END);
	nrf_spim_event_clear(nand_spim, NRF_SPIM_EVENT_STOPPED);
	nrf_spim_tx_buffer_set(nand_spim, tx, len);
	nrf_spim_rx_buffer_set(nand_spim, rx, len);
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
		stop_failed = true;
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

/* Enter direct SPIM4 from fresh idle pins or from the safe state left by a
 * prior cleanup (CS/aux outputs high, bus pins default/input). */
static int scratch_bus_enter(void)
{
	bool fresh = pins_idle();

	bus_touched = false;
	if (!fresh) {
		if (!raw_bus_pins_released() || !raw_cs_outputs_high() ||
		    !observe_aux_high()) {
			return -EPERM;
		}
		bus_touched = true;
	} else {
		bus_touched = true;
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
		nrf_gpio_pin_set(NAND_SCRATCH_AUX);
		if (nrf_gpio_pin_out_read(NAND_SCRATCH_AUX) != 1U) {
			return -EIO;
		}
		nrf_gpio_cfg_output(NAND_SCRATCH_AUX);
		if (!observe_aux_high()) {
			return -EIO;
		}
	}
	if (!observe_aux_high()) {
		return -EIO;
	}
	k_busy_wait(NAND_SCRATCH_AUX_SETTLE_US);

	nrf_gpio_pin_clear(NAND_SCRATCH_SCK);
	nrf_gpio_pin_clear(NAND_SCRATCH_MOSI);
	nrf_gpio_cfg_output(NAND_SCRATCH_SCK);
	nrf_gpio_cfg_output(NAND_SCRATCH_MOSI);
	nrf_gpio_cfg_input(NAND_SCRATCH_MISO, NRF_GPIO_PIN_NOPULL);

	nrf_spim_frequency_set(nand_spim, NRF_SPIM_FREQ_125K);
	nrf_spim_configure(nand_spim, NRF_SPIM_MODE_0,
			   NRF_SPIM_BIT_ORDER_MSB_FIRST);
	nrf_spim_orc_set(nand_spim, 0);
	nrf_spim_iftiming_set(nand_spim, 0);
	nrf_spim_pins_set(nand_spim, NAND_SCRATCH_SCK, NAND_SCRATCH_MOSI,
			  NAND_SCRATCH_MISO);
	if (nand_spim->FREQUENCY != (uint32_t)NRF_SPIM_FREQ_125K ||
	    nand_spim->PSEL.SCK != NAND_SCRATCH_SCK ||
	    nand_spim->PSEL.MOSI != NAND_SCRATCH_MOSI ||
	    nand_spim->PSEL.MISO != NAND_SCRATCH_MISO ||
	    NRF_P1->PIN_CNF[8] != 3U || NRF_P1->PIN_CNF[9] != 3U ||
	    NRF_P1->PIN_CNF[10] != 0U) {
		return -EIO;
	}
	erratum135(true);
	nrf_spim_enable(nand_spim);
	if (!nrf_spim_enable_check(nand_spim)) {
		return -EIO;
	}
	bus_ready = true;
	return 0;
}

struct scratch_cleanup {
	bool spim_stopped;
	bool spim_disabled;
	bool bus_released;
	bool aux_high;
	bool cs_high;
};

/* Safe leave on any exit path: disable SPIM, clear erratum135, disconnect
 * PSELs, null buffers, release bus pins to default inputs, keep CS/aux high,
 * wipe working buffers, and clear the active flag. */
static void scratch_bus_leave(struct scratch_cleanup *out)
{
	memset(out, 0, sizeof(*out));
	if (!bus_touched) {
		return;
	}
	nrf_spim_disable(nand_spim);
	out->spim_disabled = (nand_spim->ENABLE == 0U);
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

	for (size_t i = 0; i < ARRAY_SIZE(cs_pins); i++) {
		nrf_gpio_pin_set(cs_pins[i]);
		nrf_gpio_cfg_output(cs_pins[i]);
	}
	bool cs_high = true;

	for (size_t i = 0; i < ARRAY_SIZE(cs_pins); i++) {
		if (NRF_P1->PIN_CNF[cs_pins[i] - 32U] != 3U ||
		    nrf_gpio_pin_out_read(cs_pins[i]) != 1U) {
			cs_high = false;
		}
	}
	out->cs_high = cs_high;

	nrf_gpio_pin_set(NAND_SCRATCH_AUX);
	nrf_gpio_cfg_output(NAND_SCRATCH_AUX);
	out->aux_high = observe_aux_high();
	out->spim_stopped = !stop_failed;
	wipe_bytes(small_tx, sizeof(small_tx));
	wipe_bytes(small_rx, sizeof(small_rx));
	bus_ready = false;
	bus_touched = false;
}

/* nand_bounded_ops.xfer: cs must be the configured verified die; tx/rx sizes
 * are bounded by the driver before any bus access. */
static int nand_scratch_xfer(void *io, uint8_t cs, const uint8_t *tx,
			     uint8_t *rx, size_t len)
{
	ARG_UNUSED(io);

	if (cs != NAND_SCRATCH_CS || cs >= ARRAY_SIZE(cs_pins)) {
		return -EINVAL;
	}
	if (tx == NULL || rx == NULL || len == 0U ||
	    len > NAND_SCRATCH_XFER_MAX) {
		return -EINVAL;
	}
	bool stopped = false;

	if (len <= sizeof(small_tx)) {
		memcpy(small_tx, tx, len);
		memset(small_rx, 0, len);
		int rc = raw_spi_xfer(cs, small_tx, small_rx, len, &stopped);

		if (rc == 0) {
			memcpy(rx, small_rx, len);
		}
		return rc;
	}
	/* Large program/read transfers are the driver's aligned tx_work/rx_work
	 * buffers; EasyDMA requires word alignment, so refuse anything else. */
	if ((((uintptr_t)tx) & 3U) != 0U || (((uintptr_t)rx) & 3U) != 0U) {
		return -EINVAL;
	}
	return raw_spi_xfer(cs, tx, rx, len, &stopped);
}

static void nand_scratch_delay_us(void *io, uint32_t us)
{
	ARG_UNUSED(io);
	k_busy_wait(us);
}

static uint32_t crc32_update(uint32_t crc, const uint8_t *data, size_t len)
{
	for (size_t i = 0; i < len; i++) {
		crc ^= data[i];
		for (int b = 0; b < 8; b++) {
			crc = (crc & 1U) ?
				((crc >> 1) ^ 0xEDB88320U) : (crc >> 1);
		}
	}
	return crc;
}

static void fill_test_pattern(uint8_t *buf, uint32_t page)
{
	for (size_t i = 0; i < NAND_BOUNDED_RAW_BYTES; i++) {
		buf[i] = (uint8_t)(0x5AU ^ (uint8_t)(page * 7U) ^
				   (uint8_t)(i * 13U));
	}
}

struct erase_verify {
	uint32_t erased_pages;
	uint32_t non_ff_pages;
	uint32_t status_nonzero;
	int read_rc;
	int rc;
	bool verified;
};

static void verify_block_erased(struct nand_bounded *drv, uint32_t block,
				struct erase_verify *out)
{
	memset(out, 0, sizeof(*out));
	for (uint32_t page = 0; page < NAND_BOUNDED_PAGES_PER_BLOCK;
	     page++) {
		uint8_t status = 0;
		int rc = nand_bounded_read_page(drv, block, page, page_read,
						&status);

		if (status != 0U) {
			out->status_nonzero++;
		}
		if (rc != 0) {
			if (out->read_rc == 0) {
				out->read_rc = rc;
			}
			continue;
		}
		bool all_ff = true;

		for (size_t i = 0; i < NAND_BOUNDED_RAW_BYTES; i++) {
			if (page_read[i] != 0xFFU) {
				all_ff = false;
				break;
			}
		}
		if (!all_ff) {
			out->non_ff_pages++;
		}
		if (status == 0U && all_ff) {
			out->erased_pages++;
		}
	}
	if (out->read_rc != 0) {
		out->rc = out->read_rc;
	} else if (out->status_nonzero != 0U) {
		out->rc = -EIO;
	} else if (out->non_ff_pages != 0U) {
		out->rc = -EBADMSG;
	} else if (out->erased_pages != NAND_BOUNDED_PAGES_PER_BLOCK) {
		out->rc = -EIO;
	} else {
		out->rc = 0;
	}
	out->verified = (out->rc == 0);
}

static int append_lit(char *buf, size_t cap, size_t *off, const char *lit)
{
	size_t len = strlen(lit);

	if (*off + len >= cap) {
		return -ENOSPC;
	}
	memcpy(buf + *off, lit, len);
	*off += len;
	return 0;
}

static int append_uint_dec(char *buf, size_t cap, size_t *off,
			   unsigned int value)
{
	char digits[10];
	size_t n = 0;

	if (value == 0U) {
		digits[n++] = '0';
	} else {
		while (value != 0U) {
			digits[n++] = (char)('0' + (value % 10U));
			value /= 10U;
		}
	}
	if (*off + n >= cap) {
		return -ENOSPC;
	}
	while (n > 0U) {
		buf[(*off)++] = digits[--n];
	}
	return 0;
}

static int build_confirm_token(char *buf, size_t cap)
{
	size_t off = 0;
	int rc = append_lit(buf, cap, &off, "CONFIRM-ERASE-CS");

	if (rc == 0) {
		rc = append_uint_dec(buf, cap, &off,
				     (unsigned int)PENDANT_NAND_SCRATCH_CS);
	}
	if (rc == 0) {
		rc = append_lit(buf, cap, &off, "-BLOCK");
	}
	if (rc == 0) {
		rc = append_uint_dec(buf, cap, &off,
				     (unsigned int)PENDANT_NAND_SCRATCH_BLOCK);
	}
	if (rc != 0) {
		return rc;
	}
	buf[off] = '\0';
	return 0;
}

bool pendant_nand_scratch_active(void)
{
	return scratch_active;
}

static void print_usage(const struct shell *sh)
{
	shell_print(sh,
		    "usage: nandscratch info | nandscratch run <confirmation-token>");
}

static int run_scratch(const struct shell *sh)
{
	struct nand_bounded drv;
	int erase_rc = -EAGAIN;
	int program_rc = -EAGAIN;
	int readback_rc = -EAGAIN;
	int final_erase_rc = -EAGAIN;
	int erase_verify_rc = -EAGAIN;
	int final_verify_rc = -EAGAIN;
	bool erase_verified = false;
	bool final_verified = false;
	uint32_t programmed = 0;
	uint32_t readback_matched = 0;

	memset(&drv, 0, sizeof(drv));
	stop_failed = false;
	uint32_t block = NAND_SCRATCH_BLOCK;
	uint8_t cs = NAND_SCRATCH_CS;
	int enter_rc = scratch_bus_enter();
	int init_rc = enter_rc;
	bool initialized = false;

	if (enter_rc == 0) {
		struct nand_bounded_cfg cfg;

		memset(&cfg, 0, sizeof(cfg));
		cfg.ops.io = NULL;
		cfg.ops.xfer = nand_scratch_xfer;
		cfg.ops.delay_us = nand_scratch_delay_us;
		cfg.ops.is_bad_block = NULL;
		cfg.cs = cs;
		cfg.scratch_block = block;
		cfg.tx_work = tx_work;
		cfg.rx_work = rx_work;
		cfg.work_len = sizeof(tx_work);
		init_rc = nand_bounded_init(&drv, &cfg);
		initialized = (init_rc == 0);
	}
	shell_print(sh, "NANDSCRATCH_INIT rc=%d initialized=%d", init_rc,
		    initialized ? 1 : 0);

	if (initialized) {
		shell_print(sh,
			    "NANDSCRATCH_PRECOND mode=single_block_scratch one_shot=1 cs=%u pin=P1.%u block=%u first_row=%u pages=%u feature_writes=0",
			    (unsigned)cs, (unsigned)cs_pin_names[cs],
			    (unsigned)block,
			    (unsigned)(block *
				       NAND_BOUNDED_PAGES_PER_BLOCK),
			    (unsigned)NAND_BOUNDED_PAGES_PER_BLOCK);

		erase_rc = nand_bounded_erase_block(&drv, block);
		shell_print(sh, "NANDSCRATCH_ERASE block=%u rc=%d",
			    (unsigned)block, erase_rc);

		struct erase_verify ev;

		verify_block_erased(&drv, block, &ev);
		erase_verify_rc = ev.rc;
		erase_verified = (erase_rc == 0 && ev.verified);
		shell_print(sh,
			    "NANDSCRATCH_VERIFY pages=%u erased_pages=%u non_ff_pages=%u read_rc=%d status_nonzero=%u verified=%d rc=%d",
			    (unsigned)NAND_BOUNDED_PAGES_PER_BLOCK,
			    (unsigned)ev.erased_pages,
			    (unsigned)ev.non_ff_pages, ev.read_rc,
			    (unsigned)ev.status_nonzero,
			    ev.verified ? 1 : 0, ev.rc);

		program_rc = 0;
		uint32_t failed = 0;
		uint32_t pattern_crc = 0xFFFFFFFFU;

		for (uint32_t page = 0;
		     page < NAND_BOUNDED_PAGES_PER_BLOCK; page++) {
			fill_test_pattern(page_pattern, page);
			pattern_crc = crc32_update(pattern_crc,
						   page_pattern,
						   NAND_BOUNDED_RAW_BYTES);
			int rc = nand_bounded_program_page(
				&drv, block, page, page_pattern,
				NAND_BOUNDED_RAW_BYTES);

			if (rc == 0) {
				programmed++;
			} else {
				failed++;
				if (program_rc == 0) {
					program_rc = rc;
				}
			}
		}
		pattern_crc = ~pattern_crc;
		if (failed != 0U && program_rc == 0) {
			program_rc = -EIO;
		}
		shell_print(sh,
			    "NANDSCRATCH_PROGRAM pages=%u programmed=%u failed=%u pattern_crc=%08x rc=%d",
			    (unsigned)NAND_BOUNDED_PAGES_PER_BLOCK,
			    (unsigned)programmed, (unsigned)failed,
			    (unsigned)pattern_crc, program_rc);

		uint32_t status_nonzero = 0;
		uint32_t matched = 0;
		uint32_t read_crc = 0xFFFFFFFFU;
		int read_rc = 0;

		for (uint32_t page = 0;
		     page < NAND_BOUNDED_PAGES_PER_BLOCK; page++) {
			uint8_t status = 0;

			memset(page_read, 0, sizeof(page_read));
			int rc = nand_bounded_read_page(&drv, block, page,
						       page_read, &status);

			if (rc != 0 && read_rc == 0) {
				read_rc = rc;
			}
			if (status != 0U) {
				status_nonzero++;
			}
			read_crc = crc32_update(read_crc, page_read,
						NAND_BOUNDED_RAW_BYTES);
			fill_test_pattern(page_pattern, page);
			if (rc == 0 && status == 0U &&
			    memcmp(page_read, page_pattern,
				   NAND_BOUNDED_RAW_BYTES) == 0) {
				matched++;
			}
		}
		read_crc = ~read_crc;
		readback_matched = matched;
		readback_rc = read_rc;
		if (readback_rc == 0 && status_nonzero != 0U) {
			readback_rc = -EIO;
		}
		if (readback_rc == 0 &&
		    matched != NAND_BOUNDED_PAGES_PER_BLOCK) {
			readback_rc = -EBADMSG;
		}
		shell_print(sh,
			    "NANDSCRATCH_READBACK pages=%u matched_pages=%u crc=%08x status_nonzero=%u rc=%d",
			    (unsigned)NAND_BOUNDED_PAGES_PER_BLOCK,
			    (unsigned)matched, (unsigned)read_crc,
			    (unsigned)status_nonzero, readback_rc);

		final_erase_rc = nand_bounded_erase_block(&drv, block);
		shell_print(sh, "NANDSCRATCH_FINAL_ERASE rc=%d",
			    final_erase_rc);

		struct erase_verify fv;

		verify_block_erased(&drv, block, &fv);
		final_verify_rc = fv.rc;
		final_verified = (final_erase_rc == 0 && fv.verified);
		shell_print(sh,
			    "NANDSCRATCH_FINAL_VERIFY erased_pages=%u non_ff_pages=%u read_rc=%d status_nonzero=%u verified=%d rc=%d",
			    (unsigned)fv.erased_pages,
			    (unsigned)fv.non_ff_pages, fv.read_rc,
			    (unsigned)fv.status_nonzero,
			    fv.verified ? 1 : 0, fv.rc);
	}

	struct scratch_cleanup cleanup;

	scratch_bus_leave(&cleanup);
	wipe_bytes(tx_work, sizeof(tx_work));
	wipe_bytes(rx_work, sizeof(rx_work));
	wipe_bytes(page_pattern, sizeof(page_pattern));
	wipe_bytes(page_read, sizeof(page_read));
	scratch_active = false;

	bool cleanup_ok = cleanup.spim_stopped &&
			  cleanup.spim_disabled &&
			  cleanup.bus_released &&
			  cleanup.aux_high &&
			  cleanup.cs_high;

	int overall_rc = 0;

	if (enter_rc != 0) {
		overall_rc = enter_rc;
	} else if (!initialized) {
		overall_rc = (init_rc != 0) ? init_rc : -EIO;
	} else if (erase_rc != 0) {
		overall_rc = erase_rc;
	} else if (!erase_verified) {
		overall_rc = (erase_verify_rc != 0) ?
			     erase_verify_rc : -EIO;
	} else if (program_rc != 0) {
		overall_rc = program_rc;
	} else if (programmed != NAND_BOUNDED_PAGES_PER_BLOCK) {
		overall_rc = -EIO;
	} else if (readback_rc != 0) {
		overall_rc = readback_rc;
	} else if (readback_matched != NAND_BOUNDED_PAGES_PER_BLOCK) {
		overall_rc = -EIO;
	} else if (final_erase_rc != 0) {
		overall_rc = final_erase_rc;
	} else if (!final_verified) {
		overall_rc = (final_verify_rc != 0) ?
			     final_verify_rc : -EIO;
	}
	if (overall_rc == 0 && !cleanup_ok) {
		overall_rc = -EIO;
	}

	shell_print(sh,
		    "NANDSCRATCH_CLEANUP spim_stopped=%d spim_disabled=%d bus_released=%d aux_high=%d cs_high=%d cleanup_ok=%d",
		    cleanup.spim_stopped ? 1 : 0,
		    cleanup.spim_disabled ? 1 : 0,
		    cleanup.bus_released ? 1 : 0,
		    cleanup.aux_high ? 1 : 0,
		    cleanup.cs_high ? 1 : 0,
		    cleanup_ok ? 1 : 0);
	shell_print(sh,
		    "NANDSCRATCH_DONE overall_rc=%d initialized=%d erase_rc=%d erase_verified=%d program_rc=%d readback_rc=%d readback_matched=%u final_erase_rc=%d final_verified=%d cleanup_ok=%d aux_high=%d cs_high=%d bus_released=%d feature_writes=0 one_shot=1 token_ok=1",
		    overall_rc, initialized ? 1 : 0, erase_rc,
		    erase_verified ? 1 : 0, program_rc, readback_rc,
		    (unsigned)readback_matched, final_erase_rc,
		    final_verified ? 1 : 0, cleanup_ok ? 1 : 0,
		    cleanup.aux_high ? 1 : 0, cleanup.cs_high ? 1 : 0,
		    cleanup.bus_released ? 1 : 0);
	return overall_rc;
}

static int cmd_nandscratch(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 2 && strcmp(argv[1], "info") == 0) {
		char token[48];

		int trc = build_confirm_token(token, sizeof(token));

		if (trc != 0) {
			shell_error(sh, "token format error rc=%d", trc);
			return trc;
		}
		shell_print(sh,
			    "NANDSCRATCH_INFO enabled=1 cs=%u pin=P1.%u block=%u pages=64 page_bytes=%u token_format=CONFIRM-ERASE-CS%u-BLOCK%u token_required=1 token=%s",
			    (unsigned)NAND_SCRATCH_CS,
			    (unsigned)cs_pin_names[NAND_SCRATCH_CS],
			    (unsigned)NAND_SCRATCH_BLOCK,
			    (unsigned)NAND_BOUNDED_RAW_BYTES,
			    (unsigned)NAND_SCRATCH_CS,
			    (unsigned)NAND_SCRATCH_BLOCK, token);
		wipe_bytes(token, sizeof(token));
		return 0;
	}

	if (argc < 2 || strcmp(argv[1], "run") != 0) {
		print_usage(sh);
		return -EINVAL;
	}

	char token[48];

	if (build_confirm_token(token, sizeof(token)) != 0) {
		wipe_bytes(token, sizeof(token));
		print_usage(sh);
		return -EINVAL;
	}
	if (argc != 3 || strcmp(argv[2], token) != 0) {
		wipe_bytes(token, sizeof(token));
		print_usage(sh);
		shell_error(sh,
			    "nandscratch run requires exact confirmation token; refused before bus access");
		return -EINVAL;
	}
	wipe_bytes(token, sizeof(token));

	if (pendant_nand_scratch_active()) {
		shell_error(sh,
			    "NAND scratch already active; refused before bus access");
		return -EBUSY;
	}
	/* Set the gate before the audio-busy check so a concurrent capture start
	 * either observes active and is refused in main.c, or is already marked
	 * busy here and rejects this command. */
	scratch_active = true;
	if (pendant_moment_audio_busy()) {
		scratch_active = false;
		shell_error(sh,
			    "audio session active; NAND scratch refused before bus access");
		return -EBUSY;
	}
	return run_scratch(sh);
}

SHELL_CMD_REGISTER(nandscratch, NULL,
		   "Compile-time-gated one-shot single-block NAND scratch: info | run <confirmation-token>",
		   cmd_nandscratch);

#endif /* PENDANT_NAND_SCRATCH_BLOCK && PENDANT_NAND_SCRATCH_CS */
