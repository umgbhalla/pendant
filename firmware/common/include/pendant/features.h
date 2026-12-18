/* SPDX-License-Identifier: Apache-2.0
 * Pendant feature flags / invariants (shared by clean firmware profiles).
 *
 * Flags are opt-in capability gates. Profiles may override them via compiler
 * -D or generated config headers before including this file. Defaults describe
 * the currently approved product target; unverified hardware features stay 0
 * until their hardware gate passes.
 */
#ifndef PENDANT_FEATURES_H
#define PENDANT_FEATURES_H

/* P1 Private Moment Loop MVP capabilities. */
#ifndef PENDANT_FEATURE_MOMENT_CAPTURE
#define PENDANT_FEATURE_MOMENT_CAPTURE 1
#endif
#ifndef PENDANT_FEATURE_DURABLE_STARS
#define PENDANT_FEATURE_DURABLE_STARS 1
#endif
#ifndef PENDANT_FEATURE_SEAL_BEFORE_COMMIT
#define PENDANT_FEATURE_SEAL_BEFORE_COMMIT 1
#endif
#ifndef PENDANT_FEATURE_AUTH_BLE_SYNC
#define PENDANT_FEATURE_AUTH_BLE_SYNC 1
#endif
#ifndef PENDANT_FEATURE_OWNER_KEY_ENROLL
#define PENDANT_FEATURE_OWNER_KEY_ENROLL 1
#endif

/* P2/P3 / unverified / paused capabilities: off by default. */
#ifndef PENDANT_FEATURE_AMBIENT_CAPTURE
#define PENDANT_FEATURE_AMBIENT_CAPTURE 0 /* after NAND scratch gate + product opt-in */
#endif
#ifndef PENDANT_FEATURE_NAND_RING
#define PENDANT_FEATURE_NAND_RING 0 /* until P0 NAND power-cut gate */
#endif
#ifndef PENDANT_FEATURE_OTA_SHIM
#define PENDANT_FEATURE_OTA_SHIM 0 /* until P3 shim/dual-slot drills */
#endif
#ifndef PENDANT_FEATURE_HAPTIC
#define PENDANT_FEATURE_HAPTIC 0 /* hardware presence unproven */
#endif
#ifndef PENDANT_FEATURE_IMU_WAKE
#define PENDANT_FEATURE_IMU_WAKE 0 /* pin truth + low-rate qualification pending */
#endif
#ifndef PENDANT_FEATURE_MACOS_VIRTUAL_MIC
#define PENDANT_FEATURE_MACOS_VIRTUAL_MIC 0 /* owner paused */
#endif
#ifndef PENDANT_FEATURE_USB_HID
#define PENDANT_FEATURE_USB_HID 0
#endif
#ifndef PENDANT_FEATURE_MQTT_BRIDGE
#define PENDANT_FEATURE_MQTT_BRIDGE 0 /* host-side tool, not on-device */
#endif

/* Product invariants: never compiled out. */
#define PENDANT_INVARIANT_NO_COVERT_AMBIENT 1
#define PENDANT_INVARIANT_LOADER_RECOVERY 1

#endif /* PENDANT_FEATURES_H */
