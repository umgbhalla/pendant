/* Minimal local PDM microphone capture for the owned app core.
 * Safe sequence: PDM configure while mic rail off, rail on 50 ms, START,
 * bounded block reads, STOP + zero-rate disable + block scrub, rail off.
 */
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <zephyr/audio/dmic.h>
#include <zephyr/device.h>
#include <zephyr/devicetree.h>
#include <zephyr/drivers/gpio.h>
#include <zephyr/kernel.h>
#include <zephyr/shell/shell.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/reboot.h>
#include <zephyr/sys/util.h>

#include "micaudio.h"

#define MIC_PDM_CLOCK_HZ    1280000U
#define MIC_BLOCK_COUNT     4U
#define MIC_POWER_SETTLE_MS 50U
#define MIC_READ_TIMEOUT_MS 100U
#define MIC_STOP_TIMEOUT_MS 150U

static const struct gpio_dt_spec mic_power =
	GPIO_DT_SPEC_GET(DT_NODELABEL(pendant_mic_power), gpios);
static const struct device *const pdm = DEVICE_DT_GET(DT_NODELABEL(pdm0));

K_MEM_SLAB_DEFINE_STATIC(pcm_slab, MICAUDIO_FRAME_BYTES, MIC_BLOCK_COUNT, 4);

static bool mic_inited;
static bool mic_powered;
static bool mic_faulted;

void micaudio_init(void)
{
	if (mic_inited) {
		return;
	}
	if (!gpio_is_ready_dt(&mic_power) || !device_is_ready(pdm)) {
		printk("PENDANT_OWN_APP: mic devices not ready\n");
		return;
	}
	if (gpio_pin_configure_dt(&mic_power, GPIO_OUTPUT_INACTIVE) != 0) {
		printk("PENDANT_OWN_APP: mic power GPIO config failed\n");
		return;
	}
	mic_powered = false;
	mic_inited = true;
}

bool micaudio_is_faulted(void)
{
	return !mic_inited || mic_faulted;
}

static void erase_buffer(void *buf)
{
	volatile uint8_t *p = (volatile uint8_t *)buf;

	for (size_t i = 0; i < MICAUDIO_FRAME_BYTES; ++i) {
		p[i] = 0;
	}
}

static void release_buffer(void *buf)
{
	erase_buffer(buf);
	k_mem_slab_free(&pcm_slab, buf);
}

static void drain_blocks(void)
{
	for (uint32_t i = 0; i < MIC_BLOCK_COUNT; ++i) {
		void *buf = NULL;
		size_t size = 0;

		if (dmic_read(pdm, 0, &buf, &size, 0) != 0) {
			break;
		}
		if (buf != NULL) {
			release_buffer(buf);
		}
	}
}

static int scrub_free_blocks(void)
{
	void *owned[MIC_BLOCK_COUNT] = {0};
	uint32_t n = 0;

	while (n < MIC_BLOCK_COUNT &&
	       k_mem_slab_alloc(&pcm_slab, &owned[n], K_NO_WAIT) == 0) {
		erase_buffer(owned[n]);
		++n;
	}
	for (uint32_t i = 0; i < n; ++i) {
		k_mem_slab_free(&pcm_slab, owned[i]);
	}
	return n == MIC_BLOCK_COUNT ? 0 : -EIO;
}

static int mic_stop_cleanup(struct dmic_cfg *cfg, bool configured)
{
	int err = 0;
	bool stopped = !configured;

	if (configured) {
		int stop_err = dmic_trigger(pdm, DMIC_TRIGGER_STOP);
		int64_t deadline = k_uptime_get() + MIC_STOP_TIMEOUT_MS;

		cfg->streams[0].pcm_rate = 0;
		if (stop_err != 0) {
			err = stop_err;
		} else {
			for (;;) {
				drain_blocks();
				if (k_mem_slab_num_used_get(&pcm_slab) == 0) {
					int derr = dmic_configure(pdm, cfg);

					if (derr == 0) {
						stopped = true;
						break;
					}
					if (derr != -EBUSY) {
						err = derr;
						break;
					}
				}
				if (k_uptime_get() >= deadline) {
					err = -ETIMEDOUT;
					break;
				}
				k_msleep(1);
			}
		}
	}
	if (scrub_free_blocks() != 0 && err == 0) {
		err = -EIO;
	}
	int off_err = gpio_pin_set_dt(&mic_power, 0);

	if (off_err == 0) {
		mic_powered = false;
	}
	if (err == 0) {
		err = off_err;
	}
	if (err != 0 || !stopped) {
		mic_faulted = true;
	}
	return err;
}

int micaudio_capture(uint32_t duration_ms, micaudio_frame_cb cb, void *user,
		     struct micaudio_stats *stats)
{
	struct pcm_stream_cfg stream = {
		.pcm_rate = MICAUDIO_RATE_HZ,
		.pcm_width = 16,
		.block_size = MICAUDIO_FRAME_BYTES,
		.mem_slab = &pcm_slab,
	};
	struct dmic_cfg cfg = {
		.io = {
			.min_pdm_clk_freq = MIC_PDM_CLOCK_HZ,
			.max_pdm_clk_freq = MIC_PDM_CLOCK_HZ,
			.min_pdm_clk_dc = 50,
			.max_pdm_clk_dc = 50,
		},
		.streams = &stream,
		.channel = {
			.req_num_streams = 1,
			.req_num_chan = 1,
		},
	};
	struct micaudio_stats local = {
		.vmin = INT16_MAX,
		.vmax = INT16_MIN,
	};
	bool configured = false;
	int err = 0;

	if (stats == NULL) {
		stats = &local;
	} else {
		memset(stats, 0, sizeof(*stats));
		stats->vmin = INT16_MAX;
		stats->vmax = INT16_MIN;
	}
	if (duration_ms < 20 || duration_ms > 2000 || (duration_ms % 20)) {
		return -EINVAL;
	}
	if (!mic_inited || mic_faulted) {
		return -EIO;
	}
	cfg.channel.req_chan_map_lo = dmic_build_channel_map(0, 0, PDM_CHAN_LEFT);

	/* Configure first with the microphone rail still OFF. */
	err = dmic_configure(pdm, &cfg);
	if (err != 0) {
		stats->cleanup_err = err;
		stats->faulted = mic_faulted;
		return err;
	}
	configured = true;
	if (cfg.channel.act_num_streams != 1 || cfg.channel.act_num_chan != 1 ||
	    cfg.channel.act_chan_map_lo != cfg.channel.req_chan_map_lo ||
	    stream.pcm_rate != MICAUDIO_RATE_HZ || stream.pcm_width != 16 ||
	    stream.block_size != MICAUDIO_FRAME_BYTES) {
		err = -EINVAL;
		goto cleanup;
	}

	err = gpio_pin_set_dt(&mic_power, 1);
	if (err != 0) {
		goto cleanup;
	}
	mic_powered = true;
	k_msleep(MIC_POWER_SETTLE_MS);

	err = dmic_trigger(pdm, DMIC_TRIGGER_START);
	if (err != 0) {
		goto cleanup;
	}

	/* Allow one read timeout of grace for the final queued PDM block. */
	int64_t deadline = k_uptime_get() + duration_ms + MIC_READ_TIMEOUT_MS;
	uint32_t target_blocks = duration_ms / 20U;

	while (stats->samples / MICAUDIO_FRAME_SAMPLES < target_blocks) {
		void *buf = NULL;
		size_t size = 0;
		int64_t remaining = deadline - k_uptime_get();

		if (remaining <= 0) {
			break;
		}
		err = dmic_read(pdm, 0, &buf, &size,
				(int32_t)MIN(remaining, MIC_READ_TIMEOUT_MS));
		if (err != 0) {
			if ((err == -EAGAIN || err == -ENOMSG) &&
			    k_uptime_get() >= deadline && stats->samples != 0) {
				err = 0;
			}
			break;
		}
		if (buf == NULL || size != MICAUDIO_FRAME_BYTES) {
			if (buf != NULL) {
				release_buffer(buf);
			}
			err = -EIO;
			break;
		}
		const int16_t *block = (const int16_t *)buf;

		for (uint32_t i = 0; i < MICAUDIO_FRAME_SAMPLES; ++i) {
			int32_t v = block[i];
			uint32_t mag = v < 0 ? (uint32_t)(-v) : (uint32_t)v;

			stats->vmin = MIN(stats->vmin, v);
			stats->vmax = MAX(stats->vmax, v);
			stats->nonzero += (v != 0);
			stats->saturated += (v == INT16_MIN || v == INT16_MAX);
			stats->sum_abs += mag;
			stats->sum_square += (uint64_t)((int64_t)v * v);
			if (stats->samples < 8) {
				stats->first_samples[stats->samples] = (int16_t)v;
			}
			++stats->samples;
		}
		if (cb != NULL) {
			int cb_err = cb(block, MICAUDIO_FRAME_SAMPLES, user);

			if (cb_err != 0 && err == 0) {
				err = cb_err;
			}
		}
		release_buffer(buf);
		if (err != 0) {
			break;
		}
	}
	if (err == 0 && stats->samples / MICAUDIO_FRAME_SAMPLES < target_blocks) {
		err = -ETIMEDOUT;
	}

cleanup:
	stats->cleanup_err = mic_stop_cleanup(&cfg, configured);
	stats->power_off = !mic_powered;
	stats->faulted = mic_faulted;
	if (stats->samples == 0) {
		stats->vmin = 0;
		stats->vmax = 0;
	}
	return err != 0 ? err : stats->cleanup_err;
}

static int cmd_micaudio(const struct shell *sh, size_t argc, char **argv)
{
	uint32_t duration_ms = 200U;
	struct micaudio_stats st;
	int err;

	if (argc > 1) {
		char *end = NULL;
		unsigned long v = strtoul(argv[1], &end, 10);

		if (end == argv[1] || *end != '\0' || v < 20 || v > 2000 || (v % 20)) {
			shell_error(sh, "usage: micaudio [duration_ms 20..2000 multiple of 20]");
			return -EINVAL;
		}
		duration_ms = (uint32_t)v;
	}
	err = micaudio_capture(duration_ms, NULL, NULL, &st);
	if (err != 0 && st.samples == 0) {
		shell_error(sh, "mic capture failed: %d (cleanup=%d)", err, st.cleanup_err);
	} else {
		uint32_t rms = 0;

		if (st.samples != 0) {
			uint32_t mean_sq = (uint32_t)(st.sum_square / st.samples);

			while ((uint32_t)((rms + 1U) * (rms + 1U)) <= mean_sq) {
				++rms;
			}
		}
		shell_print(sh,
			    "MICAUDIO samples=%u nonzero=%u sat=%u min=%d max=%d mean_abs=%u rms=%u cleanup=%d power_off=%d",
			    st.samples, st.nonzero, st.saturated, st.vmin, st.vmax,
			    st.samples ? (st.sum_abs / st.samples) : 0U, rms,
			    st.cleanup_err, st.power_off);
		shell_print(sh,
			    "MICAUDIO_FIRST %d %d %d %d %d %d %d %d",
			    st.first_samples[0], st.first_samples[1], st.first_samples[2], st.first_samples[3],
			    st.first_samples[4], st.first_samples[5], st.first_samples[6], st.first_samples[7]);
	}

	if (micaudio_is_faulted()) {
		shell_error(sh, "mic cleanup fault; rebooting normally");
		k_sleep(K_MSEC(50));
		sys_reboot(SYS_REBOOT_COLD);
	}
	return err;
}

SHELL_CMD_REGISTER(micaudio, NULL,
		   "Capture local PDM microphone samples and print summary",
		   cmd_micaudio);
