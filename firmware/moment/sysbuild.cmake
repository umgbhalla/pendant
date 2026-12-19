# SPDX-License-Identifier: Apache-2.0
# Same internal-flash partition map as the pendant app so the loader geometry
# and device layout stay identical.
add_overlay_dts(${DEFAULT_IMAGE}
  ${CMAKE_CURRENT_LIST_DIR}/sysbuild/app_partitions.overlay)
add_overlay_dts(${DEFAULT_IMAGE}
  ${CMAKE_CURRENT_LIST_DIR}/sysbuild/app_sram.overlay)
add_overlay_dts(${DEFAULT_IMAGE}
  ${CMAKE_CURRENT_LIST_DIR}/sysbuild/app_audio.overlay)
add_overlay_dts(${DEFAULT_IMAGE}
  ${CMAKE_CURRENT_LIST_DIR}/sysbuild/app_storage.overlay)
add_overlay_dts(${DEFAULT_IMAGE}
  ${CMAKE_CURRENT_LIST_DIR}/sysbuild/app_ipc.overlay)
add_overlay_dts(${DEFAULT_IMAGE}
  ${CMAKE_CURRENT_LIST_DIR}/sysbuild/app_battery.overlay)
add_overlay_dts(${DEFAULT_IMAGE}
  ${CMAKE_CURRENT_LIST_DIR}/sysbuild/app_imu.overlay)
