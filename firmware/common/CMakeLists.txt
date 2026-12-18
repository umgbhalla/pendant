# SPDX-License-Identifier: Apache-2.0
# Reusable hardware-agnostic state-machine sources for clean firmware
# profiles. Profiles add these to their Zephyr target once they wire the
# transitions to hardware events; the verified power-monitor profile is not
# modified until its integration is tested.
set(PENDANT_COMMON_STATE_SOURCES
  ${CMAKE_CURRENT_LIST_DIR}/state/capture_fsm.c
  ${CMAKE_CURRENT_LIST_DIR}/state/power_fsm.c
  ${CMAKE_CURRENT_LIST_DIR}/state/storage_fsm.c
  ${CMAKE_CURRENT_LIST_DIR}/state/ux_fsm.c
)
set(PENDANT_COMMON_INCLUDE_DIR ${CMAKE_CURRENT_LIST_DIR}/include)
