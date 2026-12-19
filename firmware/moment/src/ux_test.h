/* SPDX-License-Identifier: Apache-2.0
 * Compile-time-gated UX test pattern service for the clean moment profile.
 * Only built with PENDANT_UX_TEST=1; normal product image is unchanged.
 */
#ifndef PENDANT_MOMENT_UX_TEST_H
#define PENDANT_MOMENT_UX_TEST_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pendant/ux_fsm.h"

#ifdef PENDANT_UX_TEST
void ux_test_init(void);
void ux_test_set_base_pattern(enum pendant_led_pattern pattern);
int ux_test_play_named(const char *name, uint32_t duration_ms);
int ux_test_play_semantic(enum pendant_led_pattern pattern,
			  uint32_t duration_ms);
int ux_test_set_theme(const char *theme);
void ux_test_cancel_override(void);
const char *ux_test_theme_name(void);
const char *ux_test_active_pattern_name(void);
bool ux_test_override_active(void);
bool ux_test_pattern_is_off_name(const char *name);
size_t ux_test_pattern_count(void);
const char *ux_test_pattern_name_at(size_t index);
#endif /* PENDANT_UX_TEST */

#endif /* PENDANT_MOMENT_UX_TEST_H */
