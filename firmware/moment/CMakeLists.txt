# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
set(CMAKE_BUILD_TYPE "" CACHE STRING "Zephyr configuration owns optimization" FORCE)
set(CMAKE_BUILD_TYPE "")

set(PENDANT_BOARD_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../refs/COREkunas__RePendant/independent_firmware"
    CACHE PATH "Board root containing boards/openpendant/open_pendant")
if(NOT IS_DIRECTORY "${PENDANT_BOARD_ROOT}")
  message(FATAL_ERROR "PENDANT_BOARD_ROOT not found: ${PENDANT_BOARD_ROOT}")
endif()
list(APPEND BOARD_ROOT "${PENDANT_BOARD_ROOT}")

set(PENDANT_NET_IMAGE_BIN "${CMAKE_CURRENT_LIST_DIR}/../../build/custom-ble-net/signed_by_b0_ble.bin"
    CACHE FILEPATH "Signed B0N-signed net-core HCI controller image to embed")
if(NOT EXISTS "${PENDANT_NET_IMAGE_BIN}")
  message(FATAL_ERROR "PENDANT_NET_IMAGE_BIN not found: ${PENDANT_NET_IMAGE_BIN}")
endif()
file(TO_CMAKE_PATH "${PENDANT_NET_IMAGE_BIN}" PENDANT_NET_IMAGE_BIN)
configure_file(../power-monitor/src/net_image.S.in "${CMAKE_CURRENT_BINARY_DIR}/net_image.S" @ONLY)

include(../common/CMakeLists.txt)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(pendant_moment_app)
include(../common/audio/opus.cmake)

target_sources(app PRIVATE
  src/main.c
  src/hwprobe.c
  src/moment_audio.c
  src/star_marks.c
  src/nand_probe.c
  ${PENDANT_COMMON_STATE_SOURCES}
  "${CMAKE_CURRENT_BINARY_DIR}/net_image.S"
  ../power-monitor/src/net_update.c
  ../power-monitor/src/battery.c
  ../power-monitor/src/led.c
  ../common/audio/micaudio.c
  ../common/audio/micaudio_opus.c
  ../common/storage/segment_store.c
  ../common/storage/encrypted_segment_header.c
  ../common/crypto/recording_hpke.c
  ../common/crypto/recording_hpke_psa.c
)
target_include_directories(app PRIVATE
  ${PENDANT_COMMON_INCLUDE_DIR}
  ${CMAKE_CURRENT_LIST_DIR}/../power-monitor/src
  ${CMAKE_CURRENT_LIST_DIR}/src
  ${CMAKE_CURRENT_LIST_DIR}/../common/audio
  ${CMAKE_CURRENT_LIST_DIR}/../common/storage
  ${CMAKE_CURRENT_LIST_DIR}/../common/crypto
)
set_property(SOURCE "${CMAKE_CURRENT_BINARY_DIR}/net_image.S" APPEND PROPERTY
  OBJECT_DEPENDS "${PENDANT_NET_IMAGE_BIN}")
