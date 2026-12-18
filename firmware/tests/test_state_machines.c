/* SPDX-License-Identifier: Apache-2.0
 * Compact host check for pendant behavior state machines (no hardware).
 */
#include <stdio.h>
#include <stdlib.h>

#include "pendant/capture_fsm.h"
#include "pendant/features.h"
#include "pendant/power_fsm.h"
#include "pendant/storage_fsm.h"
#include "pendant/ux_fsm.h"

static int failures;

#define CHECK(cond) do { \
	if (!(cond)) { \
		fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
		failures++; \
	} \
} while (0)

static void test_capture(void)
{
	struct pendant_capture c;

	pendant_capture_init(&c);
	CHECK(c.state == PENDANT_CAPTURE_IDLE);
	CHECK(!pendant_capture_is_recording(&c));
	CHECK(!pendant_capture_is_visible(&c));

	CHECK(pendant_capture_event(&c, PENDANT_CAP_EV_TAP) == PENDANT_CAP_ACT_START_MOMENT);
	CHECK(c.state == PENDANT_CAPTURE_MOMENT_REC);
	CHECK(pendant_capture_is_recording(&c));
	CHECK(c.session_id == 1U);

	CHECK(pendant_capture_event(&c, PENDANT_CAP_EV_TAP) == PENDANT_CAP_ACT_WRITE_STAR);
	CHECK(c.state == PENDANT_CAPTURE_MOMENT_REC);
	CHECK(c.star_count == 1U);
	CHECK(pendant_capture_event(&c, PENDANT_CAP_EV_AMBIENT_ENABLE) == PENDANT_CAP_ACT_NONE);
	CHECK(c.state == PENDANT_CAPTURE_MOMENT_REC);
	CHECK(pendant_capture_event(&c, PENDANT_CAP_EV_HOLD) == PENDANT_CAP_ACT_SAVE_MOMENT);
	CHECK(c.state == PENDANT_CAPTURE_IDLE);

#if PENDANT_FEATURE_AMBIENT_CAPTURE
	CHECK(pendant_capture_event(&c, PENDANT_CAP_EV_AMBIENT_ENABLE) == PENDANT_CAP_ACT_START_AMBIENT);
	CHECK(c.state == PENDANT_CAPTURE_AMBIENT_ARMED);
	CHECK(pendant_capture_is_recording(&c) && pendant_capture_is_visible(&c));
	CHECK(pendant_capture_event(&c, PENDANT_CAP_EV_HOLD) == PENDANT_CAP_ACT_PAUSE_AMBIENT);
	CHECK(c.state == PENDANT_CAPTURE_PAUSED);
	CHECK(!pendant_capture_is_recording(&c) && pendant_capture_is_visible(&c));
	CHECK(pendant_capture_event(&c, PENDANT_CAP_EV_TAP) == PENDANT_CAP_ACT_NONE);
	CHECK(pendant_capture_event(&c, PENDANT_CAP_EV_HOLD) == PENDANT_CAP_ACT_RESUME_AMBIENT);
	CHECK(c.state == PENDANT_CAPTURE_AMBIENT_ARMED);
	CHECK(pendant_capture_event(&c, PENDANT_CAP_EV_AMBIENT_DISABLE) == PENDANT_CAP_ACT_STOP_AMBIENT);
	CHECK(c.state == PENDANT_CAPTURE_IDLE);
#else
	CHECK(pendant_capture_event(&c, PENDANT_CAP_EV_AMBIENT_ENABLE) == PENDANT_CAP_ACT_NONE);
	CHECK(c.state == PENDANT_CAPTURE_IDLE);
#endif

	CHECK(pendant_capture_event(&c, PENDANT_CAP_EV_FAULT) == PENDANT_CAP_ACT_FAULT_LATCH);
	CHECK(c.state == PENDANT_CAPTURE_FAULT);
	CHECK(!pendant_capture_is_recording(&c));
	CHECK(pendant_capture_event(&c, PENDANT_CAP_EV_TAP) == PENDANT_CAP_ACT_NONE);
	CHECK(pendant_capture_event(&c, PENDANT_CAP_EV_RECOVER_OK) == PENDANT_CAP_ACT_RECOVER);
	CHECK(c.state == PENDANT_CAPTURE_IDLE);
	CHECK(c.fault_count == 1U);
}

static void test_storage(void)
{
	struct pendant_storage s;

	pendant_storage_init(&s);
	CHECK(pendant_storage_event(&s, PENDANT_STORAGE_EV_BEGIN_SEGMENT) == PENDANT_STORAGE_ACT_NONE);
	CHECK(s.state == PENDANT_STORAGE_ACQUIRING && s.plaintext_present);
	CHECK(pendant_storage_event(&s, PENDANT_STORAGE_EV_ABORT) == PENDANT_STORAGE_ACT_DROP_PLAINTEXT);
	CHECK(s.state == PENDANT_STORAGE_IDLE && !s.plaintext_present && s.dropped_segments == 1U);

	CHECK(pendant_storage_event(&s, PENDANT_STORAGE_EV_BEGIN_SEGMENT) == PENDANT_STORAGE_ACT_NONE);
	CHECK(pendant_storage_event(&s, PENDANT_STORAGE_EV_SEGMENT_READY) == PENDANT_STORAGE_ACT_SEAL);
	CHECK(s.state == PENDANT_STORAGE_SEALING && s.plaintext_present);
	CHECK(pendant_storage_event(&s, PENDANT_STORAGE_EV_SEAL_OK) == PENDANT_STORAGE_ACT_COMMIT_SEALED);
	CHECK(s.state == PENDANT_STORAGE_COMMITTING);
	CHECK(!s.plaintext_present && pendant_storage_seal_before_commit_ok(&s));
	CHECK(pendant_storage_event(&s, PENDANT_STORAGE_EV_COMMIT_OK) == PENDANT_STORAGE_ACT_INDEX_SEALED);
	CHECK(s.state == PENDANT_STORAGE_IDLE && s.committed_segments == 1U);
	CHECK(!s.plaintext_committed && pendant_storage_seal_before_commit_ok(&s));

	CHECK(pendant_storage_event(&s, PENDANT_STORAGE_EV_BEGIN_SEGMENT) == PENDANT_STORAGE_ACT_NONE);
	CHECK(pendant_storage_event(&s, PENDANT_STORAGE_EV_SEGMENT_READY) == PENDANT_STORAGE_ACT_SEAL);
	CHECK(pendant_storage_event(&s, PENDANT_STORAGE_EV_SEAL_FAIL) == PENDANT_STORAGE_ACT_FAULT_LATCH);
	CHECK(s.state == PENDANT_STORAGE_FAULT && !s.plaintext_present && !s.plaintext_committed);
	CHECK(pendant_storage_event(&s, PENDANT_STORAGE_EV_COMMIT_OK) == PENDANT_STORAGE_ACT_NONE);
	CHECK(pendant_storage_event(&s, PENDANT_STORAGE_EV_RECOVER_OK) == PENDANT_STORAGE_ACT_RECOVER);
	CHECK(s.state == PENDANT_STORAGE_IDLE && s.committed_segments == 1U);
}

static void test_power_and_ux(void)
{
	struct pendant_power p;
	struct pendant_power_sample smp = {
		.valid = true, .vbus = false, .charging = false,
		.current_ma = 0, .soc = 80U, .temp_c = 25,
	};
	struct pendant_capture c;
	struct pendant_ux_input ux = {0};
	uint8_t rgb[3];

	pendant_power_init(&p);
	CHECK(pendant_power_capture_allowed(&p));
	CHECK(pendant_power_sample(&p, &smp) == PENDANT_POWER_ACT_NONE);
	CHECK(p.state == PENDANT_POWER_BATTERY_OK);
	smp.vbus = true; smp.charging = true; smp.current_ma = 90; smp.soc = 50U;
	CHECK(pendant_power_sample(&p, &smp) == PENDANT_POWER_ACT_NONE);
	CHECK(p.state == PENDANT_POWER_CHARGING);
	smp.vbus = false; smp.charging = false; smp.soc = 8U;
	CHECK(pendant_power_sample(&p, &smp) == PENDANT_POWER_ACT_REQUEST_AUTO_SAVE);
	CHECK(p.state == PENDANT_POWER_LOW_BATTERY && pendant_power_auto_save_required(&p));
	CHECK(pendant_power_capture_allowed(&p));
	smp.soc = 2U;
	CHECK(pendant_power_sample(&p, &smp) == PENDANT_POWER_ACT_REQUEST_AUTO_SAVE);
	CHECK(p.state == PENDANT_POWER_CRITICAL_BATTERY && !pendant_power_capture_allowed(&p));
	smp.temp_c = 50;
	CHECK(pendant_power_sample(&p, &smp) == PENDANT_POWER_ACT_LATCH_THERMAL);
	CHECK(p.state == PENDANT_POWER_THERMAL_FAULT && !pendant_power_capture_allowed(&p));
	smp.temp_c = 25; smp.soc = 80U;
	CHECK(pendant_power_sample(&p, &smp) == PENDANT_POWER_ACT_NONE);
	CHECK(p.state == PENDANT_POWER_THERMAL_FAULT);
	CHECK(pendant_power_recover_thermal(&p) == PENDANT_POWER_ACT_RECOVER_THERMAL);
	CHECK(pendant_power_enter_standby(&p) == PENDANT_POWER_ACT_ENTER_LOW_POWER);
	CHECK(pendant_power_wake(&p) == PENDANT_POWER_ACT_WAKE);

	pendant_capture_init(&c);
	ux.capture = &c;
	ux.power = PENDANT_POWER_BATTERY_OK;
	CHECK(pendant_ux_led(&ux) == PENDANT_LED_OFF);
	pendant_capture_event(&c, PENDANT_CAP_EV_TAP);
	CHECK(pendant_ux_led(&ux) == PENDANT_LED_MOMENT_GREEN_SOLID);
	ux.star_flash = true;
	CHECK(pendant_ux_led(&ux) == PENDANT_LED_STAR_FLASH);
	ux.star_flash = false;
	ux.storage_full = true;
	CHECK(pendant_ux_led(&ux) == PENDANT_LED_STORAGE_MAGENTA_BLINK);
	ux.storage_full = false;
	ux.power = PENDANT_POWER_LOW_BATTERY;
	CHECK(pendant_ux_led(&ux) == PENDANT_LED_LOW_BATTERY_AMBER_BLINK);
	ux.power = PENDANT_POWER_THERMAL_FAULT;
	CHECK(pendant_ux_led(&ux) == PENDANT_LED_FAULT_RED_BLINK);
	ux.power = PENDANT_POWER_CHARGING;
	pendant_capture_event(&c, PENDANT_CAP_EV_HOLD);
	CHECK(pendant_ux_led(&ux) == PENDANT_LED_CHARGING_WHITE_BREATH);
	ux.syncing = true;
	CHECK(pendant_ux_led(&ux) == PENDANT_LED_SYNC_CYAN_BLINK);
	ux.syncing = false;
	ux.capture = NULL;
	CHECK(pendant_ux_led(&ux) == PENDANT_LED_CHARGING_WHITE_BREATH);
	pendant_ux_led_rgb(PENDANT_LED_FAULT_RED_BLINK, rgb);
	CHECK(rgb[0] == 255U && rgb[1] == 0U && rgb[2] == 0U);
	CHECK(pendant_ux_classify_gesture(50U) == PENDANT_BUTTON_TAP);
	CHECK(pendant_ux_classify_gesture(1500U) == PENDANT_BUTTON_HOLD);
	CHECK(PENDANT_INVARIANT_NO_COVERT_AMBIENT == 1);
	CHECK(PENDANT_INVARIANT_LOADER_RECOVERY == 1);
#if PENDANT_FEATURE_AMBIENT_CAPTURE
	CHECK(PENDANT_FEATURE_AMBIENT_CAPTURE == 1);
#else
	CHECK(PENDANT_FEATURE_AMBIENT_CAPTURE == 0);
#endif
	CHECK(PENDANT_FEATURE_NAND_RING == 0);
	CHECK(PENDANT_FEATURE_OTA_SHIM == 0);
	CHECK(PENDANT_FEATURE_MACOS_VIRTUAL_MIC == 0);
}

int main(void)
{
	test_capture();
	test_storage();
	test_power_and_ux();
	if (failures != 0) {
		fprintf(stderr, "pendant state-machine checks: %d FAILED\n", failures);
		return EXIT_FAILURE;
	}
	printf("PENDANT_STATE_MACHINES_OK capture=ok storage=ok power=ok ux=ok\n");
	return EXIT_SUCCESS;
}
