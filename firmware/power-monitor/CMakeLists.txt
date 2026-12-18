# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
set(CMAKE_BUILD_TYPE "" CACHE STRING "Zephyr configuration owns optimization" FORCE)
set(CMAKE_BUILD_TYPE "")

# Board definition is kept in the gitignored community reference checkout by
# default; override with -DPENDANT_BOARD_ROOT=/path/to/independent_firmware.
set(PENDANT_BOARD_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../refs/COREkunas__RePendant/independent_firmware"
    CACHE PATH "Board root containing boards/openpendant/open_pendant")
if(NOT IS_DIRECTORY "${PENDANT_BOARD_ROOT}")
  message(FATAL_ERROR "PENDANT_BOARD_ROOT not found: ${PENDANT_BOARD_ROOT}")
endif()
list(APPEND BOARD_ROOT "${PENDANT_BOARD_ROOT}")

# Own signed net-core image embedded via .incbin (never a vendor binary).
set(PENDANT_NET_IMAGE_BIN "${CMAKE_CURRENT_LIST_DIR}/../../build/custom-ble-net/signed_by_b0_ble.bin"
    CACHE FILEPATH "Signed B0N-signed net-core HCI controller image to embed")
if(NOT EXISTS "${PENDANT_NET_IMAGE_BIN}")
  message(FATAL_ERROR "PENDANT_NET_IMAGE_BIN not found: ${PENDANT_NET_IMAGE_BIN}")
endif()
file(TO_CMAKE_PATH "${PENDANT_NET_IMAGE_BIN}" PENDANT_NET_IMAGE_BIN)
configure_file(src/net_image.S.in "${CMAKE_CURRENT_BINARY_DIR}/net_image.S" @ONLY)

find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(pendant_power_app)
target_sources(app PRIVATE
  src/main.c
  src/net_update.c
  "${CMAKE_CURRENT_BINARY_DIR}/net_image.S"
  src/battery.c
  src/ble_telemetry.c
  src/led.c
)

# .incbin does not emit a compile dependency; rebuild when the image changes.
set_property(SOURCE "${CMAKE_CURRENT_BINARY_DIR}/net_image.S" APPEND PROPERTY
  OBJECT_DEPENDS "${PENDANT_NET_IMAGE_BIN}")
