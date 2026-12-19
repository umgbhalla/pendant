/* SPDX-License-Identifier: Apache-2.0
 * Clean moment-profile firmware: wires the shared capture, storage/seal,
 * power and UX state machines to the real button (P1.05 input only), read-only
 * battery gauge, RGB LED, shell and USB CDC. No audio/Wi-Fi/BLE stack yet;
 * loader recovery and net-core recovery remain available.
 */
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/kernel.h>
#include <zephyr/retention/bootmode.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/usb/usb_device.h>

#ifdef PENDANT_UX_TEST
#include <soc.h>
#include <hal/nrf_reset.h>
#endif

#include "battery.h"
#include "hwprobe.h"
#include "led.h"
#include "moment_audio.h"
#include "nand_scratch.h"
#include "star_marks.h"
#include "ux_test.h"
#ifdef PENDANT_IMU_TEST
#include "imu_test.h"
#endif
#include "pendant/capture_fsm.h"
#include "pendant/power_fsm.h"
#include "pendant/storage_fsm.h"
#include "pendant/ux_fsm.h"

extern void net_core_init(void);

static struct pendant_capture g_cap;
static struct pendant_storage g_storage;
static struct pendant_power g_power;
static K_MUTEX_DEFINE(g_lock);
static enum pendant_led_pattern g_last_pattern = PENDANT_LED_OFF;
static bool g_star_flash;
static bool g_audio_busy;
static volatile bool g_audio_stop;
static uint32_t g_audio_segments;
static int64_t g_session_start_ms;
static atomic_t g_audio_queue_error = ATOMIC_INIT(0);
static K_SEM_DEFINE(g_audio_start_sem, 0, 1);

#ifdef PENDANT_UX_TEST
#define MOMENT_STAR_FLASH_MS 300
#else
#define MOMENT_STAR_FLASH_MS 120
#endif

/* Feature-gated NAND scratch module refuses while audio session is active. */
bool pendant_moment_audio_busy(void)
{
	return g_audio_busy;
}

static void update_ux_locked(void);
static enum pendant_capture_action
apply_capture_event_locked(enum pendant_capture_event ev);
static enum pendant_storage_action
apply_storage_event_locked(enum pendant_storage_event ev);

/* battery.c calls this on each poll; this profile has no BLE telemetry stack. */
void ble_telemetry_on_battery(const struct battery_sample *s)
{
	ARG_UNUSED(s);
}

static void star_done_handler(struct k_work *work)
{
	ARG_UNUSED(work);

	k_mutex_lock(&g_lock, K_FOREVER);
	g_star_flash = false;
	update_ux_locked();
	k_mutex_unlock(&g_lock);
}

static K_WORK_DELAYABLE_DEFINE(star_done_work, star_done_handler);

static enum pendant_led_pattern resolve_pattern_locked(void)
{
	struct pendant_ux_input in = {
		.capture = &g_cap,
		.power = g_power.state,
		.storage_full = false,
		.storage_fault = (g_storage.state == PENDANT_STORAGE_FAULT),
		.syncing = false,
		.star_flash = g_star_flash,
		.recovery_requested = false,
	};

	return pendant_ux_led(&in);
}

static void update_ux_locked(void)
{
	enum pendant_led_pattern pat = resolve_pattern_locked();

	if (pat == g_last_pattern) {
		return;
	}
#ifdef PENDANT_UX_TEST
	ux_test_set_base_pattern(pat);
	g_last_pattern = pat;
	printk("MOMENT_UX: pattern=%s theme=%s test=1\n",
	       pendant_ux_led_name(pat), ux_test_theme_name());
#else
	uint8_t rgb[3];

	pendant_ux_led_rgb(pat, rgb);
	int rc = led_set(rgb[0], rgb[1], rgb[2]);

	g_last_pattern = pat;
	printk("MOMENT_UX: pattern=%s rgb=%u,%u,%u rc=%d\n",
	       pendant_ux_led_name(pat), rgb[0], rgb[1], rgb[2], rc);
#endif
}

static enum pendant_capture_action
apply_capture_event_locked(enum pendant_capture_event ev)
{
#if defined(PENDANT_NAND_SCRATCH_BLOCK) && defined(PENDANT_NAND_SCRATCH_CS)
	if (pendant_nand_scratch_active()) {
		printk("MOMENT_FSM: capture ev=%d ignored; NAND scratch active\n",
		       (int)ev);
		return PENDANT_CAP_ACT_NONE;
	}
#endif
	if (ev == PENDANT_CAP_EV_TAP && g_audio_busy &&
	    g_cap.state == PENDANT_CAPTURE_IDLE) {
		printk("MOMENT_AUDIO: previous session still finalizing; tap ignored\n");
		return PENDANT_CAP_ACT_NONE;
	}
	enum pendant_capture_action act = pendant_capture_event(&g_cap, ev);

	printk("MOMENT_FSM: capture ev=%d act=%d state=%s stars=%u session=%u\n",
	       (int)ev, (int)act, pendant_capture_state_name(g_cap.state),
	       g_cap.star_count, g_cap.session_id);

	switch (act) {
	case PENDANT_CAP_ACT_START_MOMENT:
		if (g_audio_busy) {
			printk("MOMENT_AUDIO: busy; start ignored\n");
		} else {
			g_audio_stop = false;
			g_audio_busy = true;
			g_session_start_ms = k_uptime_get();
			k_sem_give(&g_audio_start_sem);
			printk("MOMENT_AUDIO: session start requested\n");
		}
		break;
	case PENDANT_CAP_ACT_START_AMBIENT:
		if (!g_audio_busy) {
			g_audio_stop = false;
			g_audio_busy = true;
			g_session_start_ms = k_uptime_get();
			k_sem_give(&g_audio_start_sem);
			printk("MOMENT_AUDIO: ambient session start requested\n");
		}
		break;
	case PENDANT_CAP_ACT_SAVE_MOMENT:
	case PENDANT_CAP_ACT_STOP_AMBIENT:
	case PENDANT_CAP_ACT_PAUSE_AMBIENT:
		if (g_audio_busy) {
			g_audio_stop = true;
			printk("MOMENT_AUDIO: stop/pause requested; finalizing segment\n");
		}
		break;
	case PENDANT_CAP_ACT_RESUME_AMBIENT:
		if (!g_audio_busy) {
			g_audio_stop = false;
			g_audio_busy = true;
			k_sem_give(&g_audio_start_sem);
			printk("MOMENT_AUDIO: ambient session resume requested\n");
		}
		break;
	case PENDANT_CAP_ACT_WRITE_STAR: {
		int64_t elapsed_ms = k_uptime_get() - g_session_start_ms;

		if (elapsed_ms < 0) {
			elapsed_ms = 0;
		}
		uint32_t frame_index = (uint32_t)(elapsed_ms / 20);
		uint32_t nearest_seq = g_storage.committed_segments;
		struct star_mark mark;
		int mrc = star_marks_record(g_cap.session_id, g_cap.star_count,
					    frame_index, nearest_seq, &mark);

		if (mrc == 0) {
			printk("MOMENT_MARK: marker_seq=%llu session=%u star=%u frame=%u uptime_ms=%llu nearest_seq=%u rc=0\n",
			       (unsigned long long)mark.marker_seq,
			       mark.session_id, mark.star_index,
			       mark.frame_index,
			       (unsigned long long)mark.uptime_ms,
			       mark.nearest_seq);
			g_star_flash = true;
			k_work_reschedule(&star_done_work,
					  K_MSEC(MOMENT_STAR_FLASH_MS));
		} else {
			/* No optimistic star flash when durable marker write failed. */
			printk("MOMENT_MARK: record failed rc=%d\n", mrc);
		}
		printk("MOMENT_STAR: count=%u session=%u\n",
		       g_cap.star_count, g_cap.session_id);
		break;
	}
	case PENDANT_CAP_ACT_FAULT_LATCH:
		if (g_audio_busy) {
			g_audio_stop = true;
		}
		(void)apply_storage_event_locked(PENDANT_STORAGE_EV_FAULT);
		break;
	case PENDANT_CAP_ACT_RECOVER:
		if (g_storage.state == PENDANT_STORAGE_FAULT) {
			(void)apply_storage_event_locked(PENDANT_STORAGE_EV_RECOVER_OK);
		}
		break;
	default:
		break;
	}
	update_ux_locked();
	return act;
}

static enum pendant_storage_action
apply_storage_event_locked(enum pendant_storage_event ev)
{
	enum pendant_storage_action act = pendant_storage_event(&g_storage, ev);

	printk("MOMENT_FSM: storage ev=%d act=%d state=%s committed=%u dropped=%u plaintext=%d sealed=%d inv_ok=%d\n",
	       (int)ev, (int)act, pendant_storage_state_name(g_storage.state),
	       g_storage.committed_segments, g_storage.dropped_segments,
	       g_storage.plaintext_present ? 1 : 0,
	       g_storage.sealed_present ? 1 : 0,
	       pendant_storage_seal_before_commit_ok(&g_storage) ? 1 : 0);
	if (!pendant_storage_seal_before_commit_ok(&g_storage)) {
		printk("MOMENT_FSM: ERROR seal-before-commit invariant violated\n");
	}
	update_ux_locked();
	return act;
}

#ifdef PENDANT_UX_TEST
enum moment_test_gesture {
	MOMENT_GESTURE_TAP = 0,
	MOMENT_GESTURE_DOUBLE_TAP,
	MOMENT_GESTURE_HOLD,
	MOMENT_GESTURE_VERY_LONG,
	MOMENT_GESTURE_TAP_THEN_HOLD,
};

enum moment_synth_kind {
	SYNTH_NONE = 0,
	SYNTH_TAP,
	SYNTH_HOLD,
	SYNTH_DOUBLE,
	SYNTH_TAP_HOLD,
	SYNTH_VERY_LONG,
};

#define UXTEST_TAP_MAX_MS       500U
#define UXTEST_HOLD_MIN_MS      1500U
#define UXTEST_VERY_LONG_MS     10000U
#define UXTEST_TAP_CONFIRM_MS   350U
#define UXTEST_DOUBLE_P1_MS     120U
#define UXTEST_DOUBLE_GAP_MS    100U
#define UXTEST_DOUBLE_P2_MS     120U
#define UXTEST_TAP_HOLD_P1_MS   120U
#define UXTEST_TAP_HOLD_GAP_MS  100U

static K_MUTEX_DEFINE(synth_lock);
static enum moment_synth_kind synth_kind = SYNTH_NONE;
static int64_t synth_start_ms;
static uint32_t synth_param_ms;
static uint32_t synth_total_ms;
static bool g_button_trace;

static const char *moment_test_gesture_name(enum moment_test_gesture g)
{
	switch (g) {
	case MOMENT_GESTURE_TAP:
		return "TAP";
	case MOMENT_GESTURE_DOUBLE_TAP:
		return "DOUBLE_TAP";
	case MOMENT_GESTURE_HOLD:
		return "HOLD";
	case MOMENT_GESTURE_VERY_LONG:
		return "VERY_LONG";
	case MOMENT_GESTURE_TAP_THEN_HOLD:
		return "TAP_THEN_HOLD";
	default:
		return "?";
	}
}

static uint32_t synth_calc_total(enum moment_synth_kind kind, uint32_t param)
{
	switch (kind) {
	case SYNTH_TAP:
		return param ? param : 150U;
	case SYNTH_HOLD:
		return param ? param : 1600U;
	case SYNTH_DOUBLE:
		return UXTEST_DOUBLE_P1_MS + UXTEST_DOUBLE_GAP_MS +
		       UXTEST_DOUBLE_P2_MS;
	case SYNTH_TAP_HOLD:
		return UXTEST_TAP_HOLD_P1_MS + UXTEST_TAP_HOLD_GAP_MS +
		       (param ? param : 1700U);
	case SYNTH_VERY_LONG:
		return param ? param : 10050U;
	case SYNTH_NONE:
	default:
		return 0U;
	}
}

static int synth_queue(enum moment_synth_kind kind, bool has_ms,
		       uint32_t param_ms)
{
	if (has_ms && (param_ms < 20U || param_ms > 50000U)) {
		return -EINVAL;
	}
	k_mutex_lock(&synth_lock, K_FOREVER);
	if (synth_kind != SYNTH_NONE) {
		k_mutex_unlock(&synth_lock);
		return -EBUSY;
	}
	synth_kind = kind;
	synth_param_ms = has_ms ? param_ms : 0U;
	synth_total_ms = synth_calc_total(kind, synth_param_ms);
	synth_start_ms = k_uptime_get();
	k_mutex_unlock(&synth_lock);
	return 0;
}

static bool synth_level_at(int64_t now)
{
	bool level = false;

	k_mutex_lock(&synth_lock, K_FOREVER);
	if (synth_kind != SYNTH_NONE) {
		uint32_t t = (uint32_t)(now - synth_start_ms);

		if (t >= synth_total_ms) {
			synth_kind = SYNTH_NONE;
			level = false;
		} else {
			switch (synth_kind) {
			case SYNTH_TAP:
			case SYNTH_HOLD:
			case SYNTH_VERY_LONG:
				level = true;
				break;
			case SYNTH_DOUBLE:
				level = (t < UXTEST_DOUBLE_P1_MS) ||
					(t >= UXTEST_DOUBLE_P1_MS +
					      UXTEST_DOUBLE_GAP_MS &&
					 t < synth_total_ms);
				break;
			case SYNTH_TAP_HOLD: {
				uint32_t hold2 = synth_param_ms ?
							 synth_param_ms : 1700U;
				uint32_t second = UXTEST_TAP_HOLD_P1_MS +
						  UXTEST_TAP_HOLD_GAP_MS;

				level = (t < UXTEST_TAP_HOLD_P1_MS) ||
					(t >= second &&
					 t < second + hold2);
				break;
			}
			default:
				break;
			}
		}
	}
	k_mutex_unlock(&synth_lock);
	return level;
}

static int moment_apply_gesture_locked(enum moment_test_gesture g)
{
#ifdef PENDANT_IMU_TEST
	if (imu_gradient_active()) {
		printk("MOMENT_IMU: gesture=%s exits gradient mode\n",
		       moment_test_gesture_name(g));
		imu_gradient_stop();
		return 0;
	}
#endif
	switch (g) {
	case MOMENT_GESTURE_TAP:
#ifdef PENDANT_IMU_TEST
		if (g_cap.state == PENDANT_CAPTURE_IDLE && !g_audio_busy) {
			int grc = imu_gradient_start(120000U);

			if (grc == 0) {
				printk("MOMENT_IMU: single_tap gradient_mode=1 duration_ms=%u\n",
				       120000U);
				return 0;
			}
			printk("MOMENT_IMU: gradient start failed rc=%d\n", grc);
		}
#endif
		return (int)apply_capture_event_locked(PENDANT_CAP_EV_TAP);
	case MOMENT_GESTURE_HOLD:
		if (g_cap.state == PENDANT_CAPTURE_FAULT) {
			printk("MOMENT_UXTEST: hold_in_fault recover=1\n");
			return (int)apply_capture_event_locked(
				PENDANT_CAP_EV_RECOVER_OK);
		}
		return (int)apply_capture_event_locked(PENDANT_CAP_EV_HOLD);
	case MOMENT_GESTURE_DOUBLE_TAP:
		printk("MOMENT_UXTEST: double_tap preview_only=1 no_capture_change=1\n");
		(void)ux_test_play_named("sync_cyan_blink", 1000U);
		return 0;
	case MOMENT_GESTURE_TAP_THEN_HOLD:
		printk("MOMENT_UXTEST: tap_then_hold dry_run=1 no_erase_no_unpair=1\n");
		(void)ux_test_play_named("reset_purple", 2000U);
		return 0;
	case MOMENT_GESTURE_VERY_LONG:
		if (g_cap.state == PENDANT_CAPTURE_FAULT) {
			printk("MOMENT_UXTEST: very_long recover=1\n");
			return (int)apply_capture_event_locked(
				PENDANT_CAP_EV_RECOVER_OK);
		}
		printk("MOMENT_UXTEST: very_long test_only noop state=%s\n",
		       pendant_capture_state_name(g_cap.state));
		return 0;
	default:
		return 0;
	}
}

static void moment_handle_gesture(enum moment_test_gesture g,
				  uint32_t held_ms, bool synthetic)
{
	k_mutex_lock(&g_lock, K_FOREVER);
	printk("MOMENT_BUTTON: released held_ms=%u gesture=%s synthetic=%d\n",
	       held_ms, moment_test_gesture_name(g), synthetic ? 1 : 0);
	(void)moment_apply_gesture_locked(g);
	k_mutex_unlock(&g_lock);
}

static void button_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	bool was_pressed = false;
	bool pending_tap = false;
	bool second_press = false;
	bool press_synthetic = false;
	bool pending_synthetic = false;
	int64_t press_ms = 0;
	int64_t pending_deadline = 0;
	uint32_t pending_held = 0;

	for (;;) {
		int64_t now = k_uptime_get();

		if (pending_tap && !was_pressed && now >= pending_deadline) {
			pending_tap = false;
			moment_handle_gesture(MOMENT_GESTURE_TAP,
					      pending_held, pending_synthetic);
		}
		bool phys_pressed = false;
		int rc = hwprobe_read_button(&phys_pressed);

		if (rc != 0) {
			phys_pressed = false;
		}
		bool synth_pressed = synth_level_at(now);
		bool pressed = phys_pressed || synth_pressed;
		bool this_synthetic = synth_pressed && !phys_pressed;

		if (pressed && !was_pressed) {
			if (g_button_trace) {
				printk("MOMENT_BUTTON: press_down synthetic=%d pending=%d\n",
				       this_synthetic ? 1 : 0,
				       pending_tap ? 1 : 0);
			}
			if (pending_tap) {
				pending_tap = false;
				second_press = true;
			} else {
				second_press = false;
			}
			press_ms = now;
			press_synthetic = this_synthetic;
			was_pressed = true;
		} else if (!pressed && was_pressed) {
			uint32_t held_ms = (uint32_t)(now - press_ms);
			bool syn = press_synthetic;

			was_pressed = false;
			if (second_press) {
				second_press = false;
				if (held_ms >= UXTEST_VERY_LONG_MS) {
					moment_handle_gesture(
						MOMENT_GESTURE_VERY_LONG,
						held_ms, syn);
				} else if (held_ms >= UXTEST_HOLD_MIN_MS) {
					moment_handle_gesture(
						MOMENT_GESTURE_TAP_THEN_HOLD,
						held_ms, syn);
				} else if (held_ms < UXTEST_TAP_MAX_MS) {
					moment_handle_gesture(
						MOMENT_GESTURE_DOUBLE_TAP,
						held_ms, syn);
				} else {
					printk("MOMENT_BUTTON: combo_ignored held_ms=%u synthetic=%d\n",
					       held_ms, syn ? 1 : 0);
				}
			} else if (held_ms >= UXTEST_VERY_LONG_MS) {
				moment_handle_gesture(MOMENT_GESTURE_VERY_LONG,
						      held_ms, syn);
			} else if (held_ms >= UXTEST_HOLD_MIN_MS) {
				moment_handle_gesture(MOMENT_GESTURE_HOLD,
						      held_ms, syn);
			} else if (held_ms < UXTEST_TAP_MAX_MS) {
				pending_tap = true;
				pending_held = held_ms;
				pending_synthetic = syn;
				pending_deadline = now + UXTEST_TAP_CONFIRM_MS;
			} else {
				/* 500..1499 ms remains TAP to preserve the
				 * verified existing behavior. */
				moment_handle_gesture(MOMENT_GESTURE_TAP,
						      held_ms, syn);
			}
		}
		k_sleep(K_MSEC(20));
	}
}
#else /* !PENDANT_UX_TEST */
static void button_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	bool was_pressed = false;
	int64_t press_ms = 0;

	for (;;) {
		bool pressed = false;
		int rc = hwprobe_read_button(&pressed);

		if (rc == 0) {
			if (pressed && !was_pressed) {
				press_ms = k_uptime_get();
				was_pressed = true;
			} else if (!pressed && was_pressed) {
				uint32_t held_ms = (uint32_t)(k_uptime_get() - press_ms);
				enum pendant_button_gesture gesture =
					pendant_ux_classify_gesture(held_ms);
				enum pendant_capture_event ev =
					(gesture == PENDANT_BUTTON_HOLD) ?
						PENDANT_CAP_EV_HOLD :
						PENDANT_CAP_EV_TAP;

				k_mutex_lock(&g_lock, K_FOREVER);
				printk("MOMENT_BUTTON: released held_ms=%u gesture=%s\n",
				       held_ms, gesture == PENDANT_BUTTON_HOLD ? "HOLD" : "TAP");
				(void)apply_capture_event_locked(ev);
				k_mutex_unlock(&g_lock);
				was_pressed = false;
			}
		}
		k_sleep(K_MSEC(20));
	}
}
#endif /* PENDANT_UX_TEST */

static int on_session_segment(void *user,
			      const struct micaudio_opus_segment_info *info,
			      const uint8_t *payload, size_t len)
{
	ARG_UNUSED(user);

	int rc = pendant_audio_slot_put(payload, len, info);

	if (rc != 0) {
		printk("MOMENT_AUDIO: slot handoff failed rc=%d\n", rc);
		atomic_set(&g_audio_queue_error, 1);
	}
	return rc;
}

static void audio_capture_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	for (;;) {
		k_sem_take(&g_audio_start_sem, K_FOREVER);
		pendant_audio_reset_slots();
		atomic_set(&g_audio_queue_error, 0);
		printk("MOMENT_AUDIO: continuous session start segment_ms=%u\n",
		       (unsigned)PENDANT_AUDIO_SEGMENT_MS);
		int src = micaudio_opus_session_start(&g_audio_stop,
						      on_session_segment, NULL);

		if (src != 0) {
			printk("MOMENT_AUDIO: session start failed rc=%d\n", src);
			k_mutex_lock(&g_lock, K_FOREVER);
			(void)apply_capture_event_locked(PENDANT_CAP_EV_FAULT);
			k_mutex_unlock(&g_lock);
			g_audio_busy = false;
			g_audio_stop = false;
			continue;
		}
		bool faulted = false;
		uint32_t session_segments = 0U;

		for (;;) {
			int slot = pendant_audio_slot_wait(20U);

			if (slot >= 0) {
				k_mutex_lock(&g_lock, K_FOREVER);
				if (g_storage.state == PENDANT_STORAGE_IDLE) {
					(void)apply_storage_event_locked(
						PENDANT_STORAGE_EV_BEGIN_SEGMENT);
				}
				if (g_storage.state == PENDANT_STORAGE_ACQUIRING) {
					(void)apply_storage_event_locked(
						PENDANT_STORAGE_EV_SEGMENT_READY);
				}
				k_mutex_unlock(&g_lock);
				struct segment_store_meta meta;
				size_t stored_len = 0U;
				uint32_t container_len = 0U;
				int64_t seal_t0 = k_uptime_get();
				int sealrc = pendant_audio_slot_seal(
					slot, &meta, &stored_len, &container_len);
				int64_t seal_t1 = k_uptime_get();

				if (sealrc != 0) {
					printk("MOMENT_AUDIO: seal failed rc=%d\n", sealrc);
					k_mutex_lock(&g_lock, K_FOREVER);
					(void)apply_storage_event_locked(
						PENDANT_STORAGE_EV_SEAL_FAIL);
					(void)apply_capture_event_locked(
						PENDANT_CAP_EV_FAULT);
					g_audio_stop = true;
					k_mutex_unlock(&g_lock);
					pendant_audio_slot_abort(slot);
					faulted = true;
					break;
				}
				k_mutex_lock(&g_lock, K_FOREVER);
				(void)apply_storage_event_locked(
					PENDANT_STORAGE_EV_SEAL_OK);
				struct segment_store_receipt rec;
				/* Hold g_lock across flash commit so star marker writes
				 * serialize with audio flash I/O. */
				int64_t commit_t0 = k_uptime_get();
				int arc = pendant_audio_slot_commit(
					slot, stored_len, &meta, &rec);
				int64_t commit_t1 = k_uptime_get();

				if (arc != 0) {
					printk("MOMENT_AUDIO: commit failed rc=%d\n", arc);
					(void)apply_storage_event_locked(
						PENDANT_STORAGE_EV_COMMIT_FAIL);
					(void)apply_capture_event_locked(
						PENDANT_CAP_EV_FAULT);
					g_audio_stop = true;
					k_mutex_unlock(&g_lock);
					faulted = true;
					break;
				}
				(void)apply_storage_event_locked(
					PENDANT_STORAGE_EV_COMMIT_OK);
				g_audio_segments++;
				session_segments++;
				k_mutex_unlock(&g_lock);
				printk("MOMENT_AUDIO: sealed seq=%u stored_len=%u container_len=%u frames=%u packets=%u samples=%u flash_verify=%d seal_ms=%lld commit_ms=%lld rc=0\n",
				       rec.seq, (unsigned)stored_len,
				       container_len, meta.captured_frames,
				       meta.packet_count, meta.captured_samples,
				       rec.verified ? 1 : 0,
				       (long long)(seal_t1 - seal_t0),
				       (long long)(commit_t1 - commit_t0));
				continue;
			}
			if (slot == -EAGAIN) {
				if (micaudio_opus_session_done()) {
					if (atomic_get(&g_audio_queue_error)) {
						k_mutex_lock(&g_lock, K_FOREVER);
						(void)apply_capture_event_locked(
							PENDANT_CAP_EV_FAULT);
						g_audio_stop = true;
						k_mutex_unlock(&g_lock);
						faulted = true;
					}
					break;
				}
				continue;
			}
			faulted = true;
			g_audio_stop = true;
			break;
		}
		struct micaudio_opus_session_info sinfo;
		int jrc = micaudio_opus_session_join(&sinfo);

		if (jrc != 0 || sinfo.err != 0 || sinfo.faulted ||
		    sinfo.cleanup_err != 0) {
			printk("MOMENT_AUDIO: session error jrc=%d err=%d cleanup=%d codec_rc=%d frames=%u segments=%u faulted=%d\n",
			       jrc, sinfo.err, sinfo.cleanup_err, sinfo.codec_rc,
			       sinfo.frames, sinfo.segments,
			       sinfo.faulted ? 1 : 0);
			if (!faulted) {
				k_mutex_lock(&g_lock, K_FOREVER);
				if (g_cap.state != PENDANT_CAPTURE_FAULT) {
					(void)apply_capture_event_locked(
						PENDANT_CAP_EV_FAULT);
				}
				g_audio_stop = true;
				k_mutex_unlock(&g_lock);
				faulted = true;
			}
		}
		pendant_audio_reset_slots();
		k_mutex_lock(&g_lock, K_FOREVER);
		g_audio_busy = false;
		g_audio_stop = false;
		k_mutex_unlock(&g_lock);
		printk("MOMENT_AUDIO: session stopped segments=%u session_err=%d fault=%d boundary_ms_max=%u boundary_count=%u enc_ms_total=%u enc_ms_max=%u frames=%u wall_ms=%u audio_ms=%u cap_start=%u first=%u last=%u cap_end=%u gap_count=%u gap_ms_total=%u gap_ms_max=%u\n",
		       session_segments, jrc, faulted ? 1 : 0,
		       sinfo.boundary_ms_max, sinfo.boundary_count,
		       (unsigned)(sinfo.enc_cycles_total * 1000ULL / 32768ULL),
		       (unsigned)(sinfo.enc_cycles_max * 1000ULL / 32768ULL),
		       sinfo.frames, sinfo.wall_ms,
		       sinfo.frames * 20U,
		       sinfo.capture_start_uptime_ms,
		       sinfo.first_frame_uptime_ms,
		       sinfo.last_frame_uptime_ms,
		       sinfo.capture_end_uptime_ms,
		       sinfo.gap_count, sinfo.gap_ms_total, sinfo.gap_ms_max);
	}
}

static void power_thread(void *p1, void *p2, void *p3)
{
	ARG_UNUSED(p1);
	ARG_UNUSED(p2);
	ARG_UNUSED(p3);

	enum pendant_power_state last_state = PENDANT_POWER_BATTERY_OK;
	bool first = true;

	k_sleep(K_MSEC(500));
	for (;;) {
		struct battery_sample s;
		int rc = battery_poll(&s);
		struct pendant_power_sample ps = {
			.valid = (rc == 0 && s.valid),
			.vbus = s.charging,
			.charging = s.charging,
			.current_ma = s.current_ma,
			.soc = s.soc,
			.temp_c = (int16_t)((int)s.temp_0_1k / 10 - 273),
		};

		k_mutex_lock(&g_lock, K_FOREVER);
		enum pendant_power_action act = pendant_power_sample(&g_power, &ps);
		bool policy_stop = (act == PENDANT_POWER_ACT_REQUEST_AUTO_SAVE) ||
				   !pendant_power_capture_allowed(&g_power);

		if (policy_stop && g_audio_busy &&
		    (g_cap.state == PENDANT_CAPTURE_MOMENT_REC ||
		     g_cap.state == PENDANT_CAPTURE_AMBIENT_ARMED)) {
			/* Low/critical/thermal/standby guardrail: auto-save/stop active
			 * capture through the same capture FSM event path. */
			printk("MOMENT_POWER: policy stop capture (state=%s action=%d)\n",
			       pendant_power_state_name(g_power.state), (int)act);
			(void)apply_capture_event_locked(PENDANT_CAP_EV_HOLD);
		}
		if (first || act != PENDANT_POWER_ACT_NONE ||
		    g_power.state != last_state) {
			printk("MOMENT_POWER: state=%s valid=%d mv=%u current_ma=%d soc=%u temp_c=%d charging=%d action=%d capture_allowed=%d auto_save=%d errors=%u\n",
			       pendant_power_state_name(g_power.state), ps.valid ? 1 : 0,
			       s.mv, s.current_ma, s.soc, ps.temp_c,
			       s.charging ? 1 : 0, (int)act,
			       pendant_power_capture_allowed(&g_power) ? 1 : 0,
			       pendant_power_auto_save_required(&g_power) ? 1 : 0,
			       s.errors);
			last_state = g_power.state;
			first = false;
		}
		update_ux_locked();
		k_mutex_unlock(&g_lock);
		k_sleep(K_MSEC(2000));
	}
}

static void print_state_locked(const struct shell *sh)
{
	shell_print(sh,
		    "STATE capture=%s storage=%s power=%s ux=%s stars=%u session=%u dropped=%u committed=%u fault=%u plaintext=%d sealed=%d plaintext_committed=%d capture_allowed=%d auto_save=%d audio_busy=%d audio_segments=%u",
		    pendant_capture_state_name(g_cap.state),
		    pendant_storage_state_name(g_storage.state),
		    pendant_power_state_name(g_power.state),
		    pendant_ux_led_name(resolve_pattern_locked()),
		    g_cap.star_count, g_cap.session_id,
		    g_storage.dropped_segments, g_storage.committed_segments,
		    g_storage.fault_count,
		    g_storage.plaintext_present ? 1 : 0,
		    g_storage.sealed_present ? 1 : 0,
		    g_storage.plaintext_committed ? 1 : 0,
		    pendant_power_capture_allowed(&g_power) ? 1 : 0,
		    pendant_power_auto_save_required(&g_power) ? 1 : 0,
		    g_audio_busy ? 1 : 0, g_audio_segments);
}

static int cmd_state(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	k_mutex_lock(&g_lock, K_FOREVER);
	print_state_locked(sh);
	k_mutex_unlock(&g_lock);
	return 0;
}

SHELL_CMD_REGISTER(state, NULL, "Show behavior state machines and LED pattern", cmd_state);

static int cmd_hwprobe(const struct shell *sh, size_t argc, char **argv)
{
	ARG_UNUSED(argc);
	ARG_UNUSED(argv);

	hwprobe_report(sh);
	return 0;
}

SHELL_CMD_REGISTER(hwprobe, NULL,
		   "Read-only hardware probe: button P1.05, RGB readiness, unverified pins",
		   cmd_hwprobe);

static bool parse_storage_event(const char *name, enum pendant_storage_event *out)
{
	static const struct {
		const char *name;
		enum pendant_storage_event ev;
	} map[] = {
		{ "begin", PENDANT_STORAGE_EV_BEGIN_SEGMENT },
		{ "ready", PENDANT_STORAGE_EV_SEGMENT_READY },
		{ "seal_ok", PENDANT_STORAGE_EV_SEAL_OK },
		{ "seal_fail", PENDANT_STORAGE_EV_SEAL_FAIL },
		{ "commit_ok", PENDANT_STORAGE_EV_COMMIT_OK },
		{ "commit_fail", PENDANT_STORAGE_EV_COMMIT_FAIL },
		{ "abort", PENDANT_STORAGE_EV_ABORT },
		{ "fault", PENDANT_STORAGE_EV_FAULT },
		{ "recover", PENDANT_STORAGE_EV_RECOVER_OK },
	};

	for (size_t i = 0; i < ARRAY_SIZE(map); i++) {
		if (strcmp(name, map[i].name) == 0) {
			*out = map[i].ev;
			return true;
		}
	}
	return false;
}

static int cmd_fsm(const struct shell *sh, size_t argc, char **argv)
{
	if (argc == 1) {
		return cmd_state(sh, argc, argv);
	}
	if (argc == 2 && (strcmp(argv[1], "tap") == 0 ||
			  strcmp(argv[1], "hold") == 0)) {
		enum pendant_capture_event ev = strcmp(argv[1], "tap") == 0 ?
			PENDANT_CAP_EV_TAP : PENDANT_CAP_EV_HOLD;

		k_mutex_lock(&g_lock, K_FOREVER);
		enum pendant_capture_action act = apply_capture_event_locked(ev);
		k_mutex_unlock(&g_lock);
		shell_print(sh, "FSM capture action=%d", (int)act);
		return 0;
	}
	if (argc == 2 && strcmp(argv[1], "fault") == 0) {
		k_mutex_lock(&g_lock, K_FOREVER);
		enum pendant_capture_action act =
			apply_capture_event_locked(PENDANT_CAP_EV_FAULT);
		k_mutex_unlock(&g_lock);
		shell_print(sh, "FSM capture fault action=%d", (int)act);
		return 0;
	}
	if (argc == 2 && strcmp(argv[1], "recover") == 0) {
		k_mutex_lock(&g_lock, K_FOREVER);
		enum pendant_capture_action act =
			apply_capture_event_locked(PENDANT_CAP_EV_RECOVER_OK);
		k_mutex_unlock(&g_lock);
		shell_print(sh, "FSM capture recover action=%d", (int)act);
		return 0;
	}
	if (argc == 3 && strcmp(argv[1], "storage") == 0) {
		enum pendant_storage_event ev;

		if (!parse_storage_event(argv[2], &ev)) {
			shell_error(sh, "unknown storage event: %s", argv[2]);
			return -EINVAL;
		}
		k_mutex_lock(&g_lock, K_FOREVER);
		if (g_audio_busy) {
			k_mutex_unlock(&g_lock);
			shell_error(sh, "audio session active; storage is driven by capture worker");
			return -EBUSY;
		}
		enum pendant_storage_action act = apply_storage_event_locked(ev);
		k_mutex_unlock(&g_lock);
		shell_print(sh, "FSM storage action=%d", (int)act);
		return 0;
	}
	shell_print(sh, "usage: fsm | fsm tap|hold|fault|recover | fsm storage <begin|ready|seal_ok|seal_fail|commit_ok|commit_fail|abort|fault|recover>");
	return -EINVAL;
}

SHELL_CMD_REGISTER(fsm, NULL, "Drive/inspect capture/storage/UX state machines", cmd_fsm);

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

#ifdef PENDANT_UX_TEST
static bool uxtest_eq_ci(const char *a, const char *b)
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

static bool uxtest_parse_capture(const char *s,
				 enum pendant_capture_state *out)
{
	static const struct {
		const char *name;
		enum pendant_capture_state state;
	} map[] = {
		{ "idle", PENDANT_CAPTURE_IDLE },
		{ "moment_rec", PENDANT_CAPTURE_MOMENT_REC },
		{ "ambient_armed", PENDANT_CAPTURE_AMBIENT_ARMED },
		{ "paused", PENDANT_CAPTURE_PAUSED },
		{ "fault", PENDANT_CAPTURE_FAULT },
	};

	for (size_t i = 0; i < ARRAY_SIZE(map); i++) {
		if (uxtest_eq_ci(s, map[i].name)) {
			*out = map[i].state;
			return true;
		}
	}
	return false;
}

static bool uxtest_parse_power(const char *s, enum pendant_power_state *out)
{
	static const struct {
		const char *name;
		enum pendant_power_state state;
	} map[] = {
		{ "battery_ok", PENDANT_POWER_BATTERY_OK },
		{ "charging", PENDANT_POWER_CHARGING },
		{ "low_battery", PENDANT_POWER_LOW_BATTERY },
		{ "critical_battery", PENDANT_POWER_CRITICAL_BATTERY },
		{ "thermal_fault", PENDANT_POWER_THERMAL_FAULT },
		{ "standby", PENDANT_POWER_STANDBY },
	};

	for (size_t i = 0; i < ARRAY_SIZE(map); i++) {
		if (uxtest_eq_ci(s, map[i].name)) {
			*out = map[i].state;
			return true;
		}
	}
	return false;
}

static bool uxtest_parse_ms(const char *s, uint32_t *out)
{
	char *end = NULL;
	unsigned long v = strtoul(s, &end, 10);

	if (end == s || *end != '\0' || v == 0UL || v > 50000UL) {
		return false;
	}
	*out = (uint32_t)v;
	return true;
}

static void uxtest_usage(const struct shell *sh)
{
	shell_print(sh,
		    "usage: uxtest info | button trace on|off | button push tap|double|hold|very-long|tap-hold [ms]");
	shell_print(sh,
		    "       uxtest ambient enable|disable | preview <capture> <power> [flags...]");
	shell_print(sh,
		    "       uxtest pattern <name> [ms] | theme official|legacy | reset [clear]");
}

static int uxtest_cmd_reset(const struct shell *sh, bool clear)
{
	uint32_t raw = nrf_reset_resetreas_get(NRF_RESET);

	shell_print(sh,
		    "UXTEST_RESET raw=0x%08x resetpin=%d dog0=%d dog1=%d sreq=%d lockup=%d off=%d lpcomp=%d dif=%d nfc=%d vbus=%d ctrlap=%d",
		    raw,
		    (raw & NRF_RESET_RESETREAS_RESETPIN_MASK) ? 1 : 0,
		    (raw & NRF_RESET_RESETREAS_DOG0_MASK) ? 1 : 0,
		    (raw & NRF_RESET_RESETREAS_DOG1_MASK) ? 1 : 0,
		    (raw & NRF_RESET_RESETREAS_SREQ_MASK) ? 1 : 0,
		    (raw & NRF_RESET_RESETREAS_LOCKUP_MASK) ? 1 : 0,
		    (raw & NRF_RESET_RESETREAS_OFF_MASK) ? 1 : 0,
		    (raw & NRF_RESET_RESETREAS_LPCOMP_MASK) ? 1 : 0,
		    (raw & NRF_RESET_RESETREAS_DIF_MASK) ? 1 : 0,
		    (raw & NRF_RESET_RESETREAS_NFC_MASK) ? 1 : 0,
		    (raw & NRF_RESET_RESETREAS_VBUS_MASK) ? 1 : 0,
		    (raw & NRF_RESET_RESETREAS_CTRLAP_MASK) ? 1 : 0);
	if (clear) {
		nrf_reset_resetreas_clear(NRF_RESET, raw);
		shell_print(sh, "UXTEST_RESET cleared=0x%08x", raw);
	}
	return 0;
}

static int cmd_uxtest(const struct shell *sh, size_t argc, char **argv)
{
	if (argc < 2) {
		uxtest_usage(sh);
		return -EINVAL;
	}
	if (strcmp(argv[1], "info") == 0 && argc == 2) {
		shell_print(sh,
			    "UXTEST_INFO firmware=ux-test tap_max_ms=%u hold_min_ms=%u very_long_ms=%u tap_confirm_ms=%u",
			    UXTEST_TAP_MAX_MS, UXTEST_HOLD_MIN_MS,
			    UXTEST_VERY_LONG_MS, UXTEST_TAP_CONFIRM_MS);
		shell_print(sh,
			    "UXTEST_INFO theme=%s active_pattern=%s override=%d ux=%s",
			    ux_test_theme_name(), ux_test_active_pattern_name(),
			    ux_test_override_active() ? 1 : 0,
			    pendant_ux_led_name(g_last_pattern));
		size_t count = ux_test_pattern_count();

		for (size_t i = 0; i < count; i++) {
			shell_print(sh, "UXTEST_PATTERN_NAME idx=%u name=%s",
				    (unsigned)i, ux_test_pattern_name_at(i));
		}
		return 0;
	}
	if (strcmp(argv[1], "reset") == 0 &&
	    (argc == 2 || (argc == 3 && strcmp(argv[2], "clear") == 0))) {
		return uxtest_cmd_reset(sh, argc == 3);
	}
	if (strcmp(argv[1], "theme") == 0 && argc == 3) {
		int rc = ux_test_set_theme(argv[2]);

		if (rc != 0) {
			shell_error(sh, "theme must be official or legacy");
			return rc;
		}
		shell_print(sh, "UXTEST_THEME theme=%s rc=0",
			    ux_test_theme_name());
		return 0;
	}
	if (strcmp(argv[1], "pattern") == 0 && (argc == 3 || argc == 4)) {
		uint32_t ms = 5000U;

		if (argc == 4 && !uxtest_parse_ms(argv[3], &ms)) {
			shell_error(sh, "bad duration_ms (1..50000): %s", argv[3]);
			return -EINVAL;
		}
		k_mutex_lock(&g_lock, K_FOREVER);
		bool rec = pendant_capture_is_recording(&g_cap);
		k_mutex_unlock(&g_lock);
		if (rec && ux_test_pattern_is_off_name(argv[2])) {
			shell_error(sh,
				    "refusing pattern off while capture is recording");
			return -EPERM;
		}
		int rc = ux_test_play_named(argv[2], ms);

		if (rc != 0) {
			shell_error(sh, "unknown pattern: %s", argv[2]);
			return rc;
		}
		shell_print(sh,
			    "UXTEST_PATTERN_CMD name=%s duration_ms=%u active=%s rc=0",
			    argv[2], ms, ux_test_active_pattern_name());
		return 0;
	}
	if (strcmp(argv[1], "preview") == 0 && argc >= 4) {
		enum pendant_capture_state cs;
		enum pendant_power_state ps;

		if (!uxtest_parse_capture(argv[2], &cs)) {
			shell_error(sh, "bad capture state: %s", argv[2]);
			return -EINVAL;
		}
		if (!uxtest_parse_power(argv[3], &ps)) {
			shell_error(sh, "bad power state: %s", argv[3]);
			return -EINVAL;
		}
		struct pendant_capture cap = {
			.state = cs,
		};
		struct pendant_ux_input in = {
			.capture = &cap,
			.power = ps,
		};

		for (size_t i = 4; i < argc; i++) {
			if (strcmp(argv[i], "storage_full") == 0) {
				in.storage_full = true;
			} else if (strcmp(argv[i], "storage_fault") == 0) {
				in.storage_fault = true;
			} else if (strcmp(argv[i], "syncing") == 0) {
				in.syncing = true;
			} else if (strcmp(argv[i], "star_flash") == 0) {
				in.star_flash = true;
			} else if (strcmp(argv[i], "recovery") == 0) {
				in.recovery_requested = true;
			} else {
				shell_error(sh, "unknown preview flag: %s",
					    argv[i]);
				return -EINVAL;
			}
		}
		enum pendant_led_pattern pat = pendant_ux_led(&in);

		k_mutex_lock(&g_lock, K_FOREVER);
		bool rec = pendant_capture_is_recording(&g_cap);
		k_mutex_unlock(&g_lock);
		if (rec && pat == PENDANT_LED_OFF) {
			shell_error(sh,
				    "refusing preview OFF while capture is recording");
			return -EPERM;
		}
		int rc = ux_test_play_semantic(pat, 3000U);

		if (rc != 0) {
			shell_error(sh, "preview play failed: %d", rc);
			return rc;
		}
		shell_print(sh,
			    "UXTEST_PREVIEW capture=%s power=%s pattern=%s active=%s duration_ms=3000 rc=0",
			    pendant_capture_state_name(cs),
			    pendant_power_state_name(ps),
			    pendant_ux_led_name(pat),
			    ux_test_active_pattern_name());
		return 0;
	}
	if (strcmp(argv[1], "ambient") == 0 && argc == 3) {
		enum pendant_capture_event ev;

		if (uxtest_eq_ci(argv[2], "enable") ||
		    uxtest_eq_ci(argv[2], "on")) {
			ev = PENDANT_CAP_EV_AMBIENT_ENABLE;
		} else if (uxtest_eq_ci(argv[2], "disable") ||
			   uxtest_eq_ci(argv[2], "off")) {
			ev = PENDANT_CAP_EV_AMBIENT_DISABLE;
		} else {
			shell_error(sh, "ambient must be enable|disable");
			return -EINVAL;
		}
		k_mutex_lock(&g_lock, K_FOREVER);
		enum pendant_capture_action act = apply_capture_event_locked(ev);
		enum pendant_capture_state st = g_cap.state;

		k_mutex_unlock(&g_lock);
		shell_print(sh,
			    "UXTEST_AMBIENT cmd=%s action=%d state=%s rc=0",
			    argv[2], (int)act, pendant_capture_state_name(st));
		return 0;
	}
	if (strcmp(argv[1], "button") == 0 && argc >= 4) {
		if (strcmp(argv[2], "trace") == 0 && argc == 4) {
			if (uxtest_eq_ci(argv[3], "on")) {
				g_button_trace = true;
			} else if (uxtest_eq_ci(argv[3], "off")) {
				g_button_trace = false;
			} else {
				shell_error(sh, "trace must be on|off");
				return -EINVAL;
			}
			shell_print(sh, "UXTEST_BUTTON_TRACE trace=%d",
				    g_button_trace ? 1 : 0);
			return 0;
		}
		if (strcmp(argv[2], "push") == 0 &&
		    (argc == 4 || argc == 5)) {
			enum moment_synth_kind kind;
			const char *g = argv[3];

			if (uxtest_eq_ci(g, "tap")) {
				kind = SYNTH_TAP;
			} else if (uxtest_eq_ci(g, "double") ||
				   uxtest_eq_ci(g, "double_tap") ||
				   uxtest_eq_ci(g, "double-tap")) {
				kind = SYNTH_DOUBLE;
			} else if (uxtest_eq_ci(g, "hold") ||
				   uxtest_eq_ci(g, "long")) {
				kind = SYNTH_HOLD;
			} else if (uxtest_eq_ci(g, "very-long") ||
				   uxtest_eq_ci(g, "very_long") ||
				   uxtest_eq_ci(g, "verylong")) {
				kind = SYNTH_VERY_LONG;
			} else if (uxtest_eq_ci(g, "tap-hold") ||
				   uxtest_eq_ci(g, "tap_hold") ||
				   uxtest_eq_ci(g, "tap-then-hold") ||
				   uxtest_eq_ci(g, "tap_then_hold")) {
				kind = SYNTH_TAP_HOLD;
			} else {
				shell_error(sh, "unknown synthetic gesture: %s",
					    g);
				return -EINVAL;
			}
			bool has_ms = (argc == 5);
			uint32_t ms = 0;

			if (has_ms && !uxtest_parse_ms(argv[4], &ms)) {
				shell_error(sh, "bad ms (1..50000): %s",
					    argv[4]);
				return -EINVAL;
			}
			int rc = synth_queue(kind, has_ms, ms);

			if (rc != 0) {
				shell_error(sh,
					    "synthetic gesture queue failed rc=%d",
					    rc);
				return rc;
			}
			shell_print(sh,
				    "UXTEST_BUTTON queued=1 synthetic=1 gesture=%s ms=%u rc=0",
				    g, has_ms ? ms : synth_total_ms);
			return 0;
		}
	}
	uxtest_usage(sh);
	return -EINVAL;
}

SHELL_CMD_REGISTER(uxtest, NULL,
		   "UX test firmware: synthetic button/ambient/preview/RGB pattern controls",
		   cmd_uxtest);
#endif /* PENDANT_UX_TEST */

K_THREAD_STACK_DEFINE(button_stack, 1536);
static struct k_thread button_thread_data;
K_THREAD_STACK_DEFINE(power_stack, 2048);
static struct k_thread power_thread_data;
K_THREAD_STACK_DEFINE(audio_stack, 16384);
static struct k_thread audio_thread_data;

int main(void)
{
	printk("\nPENDANT_MOMENT_FW boot\n");
	led_init();
#ifdef PENDANT_UX_TEST
	ux_test_init();
#endif
	battery_init();
	pendant_audio_init();
	int mrc = star_marks_init();

	printk("PENDANT_MOMENT_FW: star_marks_init=%d\n", mrc);

	k_mutex_lock(&g_lock, K_FOREVER);
	pendant_capture_init(&g_cap);
	pendant_storage_init(&g_storage);
	pendant_power_init(&g_power);
	update_ux_locked();
	k_mutex_unlock(&g_lock);

	int hrc = hwprobe_init();

#ifdef PENDANT_IMU_TEST
	imu_test_init();
#endif
	net_core_init();
	int ret = usb_enable(NULL);
	printk("PENDANT_MOMENT_FW: usb_enable=%d hwprobe=%d audio_key=%d\n",
	       ret, hrc, pendant_audio_owner_key_is_set() ? 1 : 0);

	/* Coordinator (12) outranks Opus worker (14); 200 ms PDM DMA blocks
	 * (2 x 200 ms hardware double buffer) absorb the seal/commit burst and
	 * flash-IRQ stalls without sample loss. */
	k_thread_create(&audio_thread_data, audio_stack,
			K_THREAD_STACK_SIZEOF(audio_stack), audio_capture_thread,
			NULL, NULL, NULL, 12, 0, K_NO_WAIT);
	k_thread_name_set(&audio_thread_data, "moment_audio");

	k_thread_create(&power_thread_data, power_stack,
			K_THREAD_STACK_SIZEOF(power_stack), power_thread,
			NULL, NULL, NULL, 10, 0, K_NO_WAIT);
	k_thread_name_set(&power_thread_data, "moment_power");

	if (hrc == 0) {
		k_thread_create(&button_thread_data, button_stack,
				K_THREAD_STACK_SIZEOF(button_stack), button_thread,
				NULL, NULL, NULL, 11, 0, K_NO_WAIT);
		k_thread_name_set(&button_thread_data, "moment_button");
	} else {
		printk("PENDANT_MOMENT_FW: button probe unavailable; shell fsm commands still work\n");
	}
	for (;;) {
		k_sleep(K_SECONDS(5));
	}
	return 0;
}
