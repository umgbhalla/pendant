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

#include "battery.h"
#include "hwprobe.h"
#include "led.h"
#include "moment_audio.h"
#include "nand_scratch.h"
#include "star_marks.h"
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
	uint8_t rgb[3];

	pendant_ux_led_rgb(pat, rgb);
	int rc = led_set(rgb[0], rgb[1], rgb[2]);

	g_last_pattern = pat;
	printk("MOMENT_UX: pattern=%s rgb=%u,%u,%u rc=%d\n",
	       pendant_ux_led_name(pat), rgb[0], rgb[1], rgb[2], rc);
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
			k_work_reschedule(&star_done_work, K_MSEC(120));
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
