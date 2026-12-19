/* SPDX-License-Identifier: Apache-2.0
 * Test-only semantic LED pattern engine with real timer animation.
 * Compiled only when PENDANT_UX_TEST=1. Uses system workqueue + 50 ms ticks
 * for blink/alternating/breath patterns and auto-restores the base UX pattern
 * after a timed pattern/preview override.
 */
#ifdef PENDANT_UX_TEST

#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <soc.h>
#include <hal/nrf_reset.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/util.h>

#include "led.h"
#include "ux_test.h"

#define UX_TEST_TICK_MS 50U
#define UX_TEST_DEFAULT_PLAY_MS 5000U
#define UX_TEST_MIN_PLAY_MS 50U
#define UX_TEST_MAX_PLAY_MS 120000U

enum ux_test_theme {
	UX_THEME_OFFICIAL = 0,
	UX_THEME_LEGACY,
};

enum ux_pat_kind {
	PK_SOLID = 0,
	PK_BLINK,
	PK_BURST,
	PK_BREATH,
	PK_ALT,
};

enum ux_pat_id {
	UP_OFF = 0,
	UP_REC_WHITE,
	UP_REC_GREEN,
	UP_STAR_FLASH,
	UP_AMBIENT_BLUE_BREATH,
	UP_PAUSED_AMBER,
	UP_CHARGING_ORANGE,
	UP_CHARGING_LEGACY,
	UP_FULL_GREEN,
	UP_REC_CHARGING_ALT,
	UP_REC_FULL_ALT,
	UP_FAULT_3_BLINK,
	UP_FAULT_10_BLINK,
	UP_FAULT_4_BLINK,
	UP_FAULT_BREATH_RED,
	UP_FAULT_RAPID_RED,
	UP_RECOVERY_RED,
	UP_PAIR_BLUE,
	UP_RESET_PURPLE,
	UP_LOW_BATTERY_AMBER_BLINK,
	UP_STORAGE_MAGENTA_BLINK,
	UP_SYNC_CYAN_BLINK,
	UP_COUNT,
};

struct ux_pat_desc {
	const char *name;
	enum ux_pat_kind kind;
	uint8_t on[3];
	uint8_t off[3];
	uint16_t on_ms;
	uint16_t off_ms;
	uint16_t pause_ms;
	uint16_t period_ms;
	uint8_t burst;
};

static const struct ux_pat_desc pats[UP_COUNT] = {
	[UP_OFF] = {
		.name = "off", .kind = PK_SOLID,
		.on = { 0, 0, 0 },
	},
	[UP_REC_WHITE] = {
		.name = "rec_white", .kind = PK_SOLID,
		.on = { 255, 255, 255 },
	},
	[UP_REC_GREEN] = {
		.name = "rec_green", .kind = PK_SOLID,
		.on = { 0, 255, 0 },
	},
	[UP_STAR_FLASH] = {
		.name = "star_flash", .kind = PK_SOLID,
		.on = { 0, 255, 255 },
	},
	[UP_AMBIENT_BLUE_BREATH] = {
		.name = "ambient_blue_breath", .kind = PK_BREATH,
		.on = { 0, 0, 128 }, .period_ms = 2000,
	},
	[UP_PAUSED_AMBER] = {
		.name = "paused_amber", .kind = PK_SOLID,
		.on = { 255, 128, 0 },
	},
	[UP_CHARGING_ORANGE] = {
		.name = "charging_orange", .kind = PK_SOLID,
		.on = { 255, 96, 0 },
	},
	[UP_CHARGING_LEGACY] = {
		.name = "charging_legacy_white", .kind = PK_SOLID,
		.on = { 32, 32, 32 },
	},
	[UP_FULL_GREEN] = {
		.name = "full_green", .kind = PK_SOLID,
		.on = { 0, 255, 0 },
	},
	[UP_REC_CHARGING_ALT] = {
		.name = "rec_charging_alt", .kind = PK_ALT,
		.on = { 255, 255, 255 }, .off = { 255, 96, 0 },
		.on_ms = 500, .off_ms = 500,
	},
	[UP_REC_FULL_ALT] = {
		.name = "rec_full_alt", .kind = PK_ALT,
		.on = { 255, 255, 255 }, .off = { 0, 255, 0 },
		.on_ms = 500, .off_ms = 500,
	},
	[UP_FAULT_3_BLINK] = {
		.name = "fault_3_blink", .kind = PK_BURST,
		.on = { 255, 0, 0 }, .off = { 0, 0, 0 },
		.on_ms = 150, .off_ms = 150, .pause_ms = 2000, .burst = 3,
	},
	[UP_FAULT_10_BLINK] = {
		.name = "fault_10_blink", .kind = PK_BURST,
		.on = { 255, 0, 0 }, .off = { 0, 0, 0 },
		.on_ms = 150, .off_ms = 150, .pause_ms = 1000, .burst = 10,
	},
	[UP_FAULT_4_BLINK] = {
		.name = "fault_4_blink", .kind = PK_BURST,
		.on = { 255, 0, 0 }, .off = { 0, 0, 0 },
		.on_ms = 150, .off_ms = 150, .pause_ms = 5000, .burst = 4,
	},
	[UP_FAULT_BREATH_RED] = {
		.name = "fault_breath_red", .kind = PK_BREATH,
		.on = { 255, 0, 0 }, .period_ms = 2000,
	},
	[UP_FAULT_RAPID_RED] = {
		.name = "fault_rapid_red", .kind = PK_BLINK,
		.on = { 255, 0, 0 }, .off = { 0, 0, 0 },
		.on_ms = 100, .off_ms = 100,
	},
	[UP_RECOVERY_RED] = {
		.name = "recovery_red", .kind = PK_SOLID,
		.on = { 255, 0, 0 },
	},
	[UP_PAIR_BLUE] = {
		.name = "pair_blue", .kind = PK_SOLID,
		.on = { 0, 0, 255 },
	},
	[UP_RESET_PURPLE] = {
		.name = "reset_purple", .kind = PK_SOLID,
		.on = { 128, 0, 255 },
	},
	[UP_LOW_BATTERY_AMBER_BLINK] = {
		.name = "low_battery_amber_blink", .kind = PK_BLINK,
		.on = { 255, 64, 0 }, .off = { 0, 0, 0 },
		.on_ms = 300, .off_ms = 300,
	},
	[UP_STORAGE_MAGENTA_BLINK] = {
		.name = "storage_magenta_blink", .kind = PK_BLINK,
		.on = { 128, 0, 128 }, .off = { 0, 0, 0 },
		.on_ms = 300, .off_ms = 300,
	},
	[UP_SYNC_CYAN_BLINK] = {
		.name = "sync_cyan_blink", .kind = PK_BLINK,
		.on = { 0, 128, 128 }, .off = { 0, 0, 0 },
		.on_ms = 300, .off_ms = 300,
	},
};

static enum ux_test_theme theme = UX_THEME_OFFICIAL;
static enum pendant_led_pattern base_semantic = PENDANT_LED_OFF;
static enum ux_pat_id base_pat = UP_OFF;
static enum ux_pat_id active_pat = UP_OFF;
static int64_t active_start_ms;
static bool override_active;
static int64_t override_end_ms;
static uint8_t last_rgb[3];
static bool last_rgb_valid;
static bool ux_inited;
static struct k_work_delayable anim_work;

static bool eq_ci(const char *a, const char *b)
{
	if (a == NULL || b == NULL) {
		return false;
	}
	while (*a != '\0' && *b != '\0') {
		char ca = *a++;
		char cb = *b++;

		if (ca >= 'A' && ca <= 'Z') {
			ca = (char)(ca - 'A' + 'a');
		}
		if (cb >= 'A' && cb <= 'Z') {
			cb = (char)(cb - 'A' + 'a');
		}
		if (ca != cb) {
			return false;
		}
	}
	return *a == '\0' && *b == '\0';
}

static int find_pattern(const char *name)
{
	for (size_t i = 0; i < ARRAY_SIZE(pats); i++) {
		if (eq_ci(name, pats[i].name)) {
			return (int)i;
		}
	}
	return -1;
}

static bool pattern_animated(enum ux_pat_id id)
{
	return pats[id].kind != PK_SOLID;
}

static enum ux_pat_id semantic_to_pat(enum pendant_led_pattern pattern)
{
	switch (pattern) {
	case PENDANT_LED_MOMENT_GREEN_SOLID:
		return theme == UX_THEME_LEGACY ? UP_REC_GREEN : UP_REC_WHITE;
	case PENDANT_LED_STAR_FLASH:
		return UP_STAR_FLASH;
	case PENDANT_LED_AMBIENT_BLUE_BREATH:
		return UP_AMBIENT_BLUE_BREATH;
	case PENDANT_LED_PAUSED_AMBER_SOLID:
		return UP_PAUSED_AMBER;
	case PENDANT_LED_CHARGING_WHITE_BREATH:
		return theme == UX_THEME_LEGACY ? UP_CHARGING_LEGACY :
						        UP_CHARGING_ORANGE;
	case PENDANT_LED_SYNC_CYAN_BLINK:
		return UP_SYNC_CYAN_BLINK;
	case PENDANT_LED_STORAGE_MAGENTA_BLINK:
		return UP_STORAGE_MAGENTA_BLINK;
	case PENDANT_LED_LOW_BATTERY_AMBER_BLINK:
		return UP_LOW_BATTERY_AMBER_BLINK;
	case PENDANT_LED_FAULT_RED_BLINK:
		return UP_FAULT_3_BLINK;
	case PENDANT_LED_OFF:
	default:
		return UP_OFF;
	}
}

static void render_frame(enum ux_pat_id id, int64_t now)
{
	const struct ux_pat_desc *d = &pats[id];
	uint32_t t = (uint32_t)(now - active_start_ms);
	uint8_t rgb[3] = { d->on[0], d->on[1], d->on[2] };

	switch (d->kind) {
	case PK_SOLID:
		break;
	case PK_BLINK: {
		uint32_t on = d->on_ms ? d->on_ms : 1U;
		uint32_t off = d->off_ms ? d->off_ms : 1U;

		if ((t % (on + off)) >= on) {
			rgb[0] = d->off[0];
			rgb[1] = d->off[1];
			rgb[2] = d->off[2];
		}
		break;
	}
	case PK_BURST: {
		uint32_t on = d->on_ms ? d->on_ms : 1U;
		uint32_t off = d->off_ms ? d->off_ms : 1U;
		uint32_t burst_ms = (uint32_t)d->burst * (on + off);
		uint32_t cycle = burst_ms + (d->pause_ms ? d->pause_ms : 1U);
		uint32_t tc = t % cycle;

		if (tc >= burst_ms || (tc % (on + off)) >= on) {
			rgb[0] = d->off[0];
			rgb[1] = d->off[1];
			rgb[2] = d->off[2];
		}
		break;
	}
	case PK_BREATH: {
		uint32_t period = d->period_ms ? d->period_ms : 2000U;
		uint32_t half = period / 2U;
		uint32_t phase = t % period;
		uint32_t slope = phase < half ? phase : period - phase;

		if (half != 0U) {
			rgb[0] = (uint8_t)(((uint32_t)d->on[0] * slope) / half);
			rgb[1] = (uint8_t)(((uint32_t)d->on[1] * slope) / half);
			rgb[2] = (uint8_t)(((uint32_t)d->on[2] * slope) / half);
		}
		break;
	}
	case PK_ALT: {
		uint32_t on = d->on_ms ? d->on_ms : 1U;
		uint32_t off = d->off_ms ? d->off_ms : 1U;

		if ((t % (on + off)) >= on) {
			rgb[0] = d->off[0];
			rgb[1] = d->off[1];
			rgb[2] = d->off[2];
		}
		break;
	}
	}
	if (last_rgb_valid && rgb[0] == last_rgb[0] &&
	    rgb[1] == last_rgb[1] && rgb[2] == last_rgb[2]) {
		return;
	}
	int rc = led_set(rgb[0], rgb[1], rgb[2]);

	if (rc == 0) {
		last_rgb[0] = rgb[0];
		last_rgb[1] = rgb[1];
		last_rgb[2] = rgb[2];
		last_rgb_valid = true;
	}
}

static void anim_work_handler(struct k_work *work)
{
	ARG_UNUSED(work);
	int64_t now = k_uptime_get();

	if (override_active && now >= override_end_ms) {
		override_active = false;
		active_pat = base_pat;
		active_start_ms = now;
		printk("UXTEST_PATTERN: restored=%s base=%s theme=%s\n",
		       pats[active_pat].name, pendant_ux_led_name(base_semantic),
		       ux_test_theme_name());
	}
	render_frame(active_pat, now);
	if (override_active || pattern_animated(active_pat)) {
		(void)k_work_reschedule(&anim_work, K_MSEC(UX_TEST_TICK_MS));
	}
}

void ux_test_init(void)
{
	memset(last_rgb, 0, sizeof(last_rgb));
	last_rgb_valid = false;
	theme = UX_THEME_OFFICIAL;
	base_semantic = PENDANT_LED_OFF;
	base_pat = UP_OFF;
	active_pat = UP_OFF;
	active_start_ms = k_uptime_get();
	override_active = false;
	override_end_ms = 0;
	k_work_init_delayable(&anim_work, anim_work_handler);
	ux_inited = true;
	/* led_init() already turned the LED off; sync our cache. */
	last_rgb[0] = 0;
	last_rgb[1] = 0;
	last_rgb[2] = 0;
	last_rgb_valid = true;
	printk("UXTEST_RESET: raw=0x%08x (latched; uxtest reset [clear])\n",
	       nrf_reset_resetreas_get(NRF_RESET));
}

void ux_test_set_base_pattern(enum pendant_led_pattern pattern)
{
	base_semantic = pattern;
	base_pat = semantic_to_pat(pattern);
	if (!ux_inited) {
		return;
	}
	if (override_active) {
		/* Never let a test OFF override hide the LED when real state
		 * becomes non-OFF (e.g. recording starts while previewing off). */
		if (active_pat == UP_OFF && base_pat != UP_OFF) {
			override_active = false;
			active_pat = base_pat;
			active_start_ms = k_uptime_get();
			printk("UXTEST_PATTERN: override_cancelled_for_state=%s\n",
			       pats[base_pat].name);
			(void)k_work_reschedule(&anim_work, K_NO_WAIT);
		}
		return;
	}
	active_pat = base_pat;
	active_start_ms = k_uptime_get();
	(void)k_work_reschedule(&anim_work, K_NO_WAIT);
}

static void start_override(enum ux_pat_id id, uint32_t duration_ms)
{
	int64_t now = k_uptime_get();

	override_active = true;
	override_end_ms = now + (int64_t)duration_ms;
	active_pat = id;
	active_start_ms = now;
	printk("UXTEST_PATTERN: name=%s duration_ms=%u active=1\n",
	       pats[id].name, duration_ms);
	(void)k_work_reschedule(&anim_work, K_NO_WAIT);
}

int ux_test_play_named(const char *name, uint32_t duration_ms)
{
	int idx = find_pattern(name);

	if (idx < 0) {
		return -EINVAL;
	}
	if (duration_ms == 0U) {
		duration_ms = UX_TEST_DEFAULT_PLAY_MS;
	}
	if (duration_ms < UX_TEST_MIN_PLAY_MS ||
	    duration_ms > UX_TEST_MAX_PLAY_MS) {
		return -EINVAL;
	}
	start_override((enum ux_pat_id)idx, duration_ms);
	return 0;
}

int ux_test_play_semantic(enum pendant_led_pattern pattern,
			  uint32_t duration_ms)
{
	enum ux_pat_id id = semantic_to_pat(pattern);

	return ux_test_play_named(pats[id].name, duration_ms);
}

int ux_test_set_theme(const char *theme_name)
{
	if (eq_ci(theme_name, "official")) {
		theme = UX_THEME_OFFICIAL;
	} else if (eq_ci(theme_name, "legacy")) {
		theme = UX_THEME_LEGACY;
	} else {
		return -EINVAL;
	}
	base_pat = semantic_to_pat(base_semantic);
	if (!override_active) {
		active_pat = base_pat;
		active_start_ms = k_uptime_get();
		(void)k_work_reschedule(&anim_work, K_NO_WAIT);
	}
	printk("UXTEST_PATTERN: theme=%s base=%s active=%s override=%d\n",
	       ux_test_theme_name(), pats[base_pat].name, pats[active_pat].name,
	       override_active ? 1 : 0);
	return 0;
}

void ux_test_cancel_override(void)
{
	if (!override_active) {
		return;
	}
	override_active = false;
	active_pat = base_pat;
	active_start_ms = k_uptime_get();
	printk("UXTEST_PATTERN: override_cancelled restored=%s\n",
	       pats[active_pat].name);
	(void)k_work_reschedule(&anim_work, K_NO_WAIT);
}

const char *ux_test_theme_name(void)
{
	return theme == UX_THEME_LEGACY ? "legacy" : "official";
}

const char *ux_test_active_pattern_name(void)
{
	return pats[active_pat].name;
}

bool ux_test_override_active(void)
{
	return override_active;
}

bool ux_test_pattern_is_off_name(const char *name)
{
	return name != NULL && eq_ci(name, "off");
}

size_t ux_test_pattern_count(void)
{
	return ARRAY_SIZE(pats);
}

const char *ux_test_pattern_name_at(size_t index)
{
	return index < ARRAY_SIZE(pats) ? pats[index].name : "?";
}

#endif /* PENDANT_UX_TEST */
