/* SPDX-License-Identifier: Apache-2.0
 * Compile-time-gated IMU bring-up test service.
 * Only built with PENDANT_IMU_TEST=1; normal product image is unchanged.
 */
#ifndef PENDANT_MOMENT_IMU_TEST_H
#define PENDANT_MOMENT_IMU_TEST_H

#include <stdbool.h>
#include <stdint.h>

#ifdef PENDANT_IMU_TEST
void imu_test_init(void);
int imu_gradient_start(uint32_t duration_ms);
void imu_gradient_stop(void);
bool imu_gradient_active(void);
#endif /* PENDANT_IMU_TEST */

#endif /* PENDANT_MOMENT_IMU_TEST_H */
