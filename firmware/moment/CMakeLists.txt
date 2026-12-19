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

# Compile-time-gated single-block NAND scratch diagnostic (default disabled).
# Enable only for an owner-approved scratch-build with a private target-block
# backup: -DPENDANT_NAND_SCRATCH_BLOCK=<0..2047> -DPENDANT_NAND_SCRATCH_CS=<1|3>.
set(PENDANT_UX_TEST "" CACHE STRING
    "Enable UX test firmware (gesture/LED/preview hooks; separate test image)")
# Sysbuild does not forward arbitrary app cache variables; honor exported env.
if(DEFINED ENV{PENDANT_UX_TEST} AND NOT "$ENV{PENDANT_UX_TEST}" STREQUAL "")
  set(PENDANT_UX_TEST "$ENV{PENDANT_UX_TEST}")
endif()
if(PENDANT_UX_TEST)
  target_sources(app PRIVATE src/ux_test.c)
  target_compile_definitions(app PRIVATE
    PENDANT_UX_TEST=1
    PENDANT_FEATURE_AMBIENT_CAPTURE=1
  )
endif()

# Compile-time-gated IMU bring-up test commands (separate test image only).
set(PENDANT_IMU_TEST "" CACHE STRING
    "Enable IMU bring-up test commands (imu ...) in a test image")
if(DEFINED ENV{PENDANT_IMU_TEST} AND NOT "$ENV{PENDANT_IMU_TEST}" STREQUAL "")
  set(PENDANT_IMU_TEST "$ENV{PENDANT_IMU_TEST}")
endif()
if(PENDANT_IMU_TEST)
  target_sources(app PRIVATE src/imu_test.c)
  target_compile_definitions(app PRIVATE PENDANT_IMU_TEST=1)
endif()

set(PENDANT_NAND_SCRATCH_BLOCK "-1" CACHE STRING
    "Single-block NAND scratch block 0..2047; -1 disables the nandscratch command")
set(PENDANT_NAND_SCRATCH_CS "3" CACHE STRING
    "Verified NAND die CS for scratch test: 1 (P1.15) or 3 (P1.12)")
# Sysbuild does not forward arbitrary app cache variables; honor exported env
# from tools/build-moment-fw.sh for this app-only compile-time gate.
if(DEFINED ENV{PENDANT_NAND_SCRATCH_BLOCK} AND
   NOT "$ENV{PENDANT_NAND_SCRATCH_BLOCK}" STREQUAL "")
  set(PENDANT_NAND_SCRATCH_BLOCK "$ENV{PENDANT_NAND_SCRATCH_BLOCK}")
endif()
if(DEFINED ENV{PENDANT_NAND_SCRATCH_CS} AND
   NOT "$ENV{PENDANT_NAND_SCRATCH_CS}" STREQUAL "")
  set(PENDANT_NAND_SCRATCH_CS "$ENV{PENDANT_NAND_SCRATCH_CS}")
endif()
if(NOT PENDANT_NAND_SCRATCH_BLOCK STREQUAL "-1")
  if(NOT PENDANT_NAND_SCRATCH_CS STREQUAL "1" AND
     NOT PENDANT_NAND_SCRATCH_CS STREQUAL "3")
    message(FATAL_ERROR "PENDANT_NAND_SCRATCH_CS must be 1 or 3")
  endif()
  math(EXPR _pendant_scratch_block "${PENDANT_NAND_SCRATCH_BLOCK}")
  if(_pendant_scratch_block LESS 0 OR _pendant_scratch_block GREATER 2047)
    message(FATAL_ERROR "PENDANT_NAND_SCRATCH_BLOCK must be 0..2047")
  endif()
  target_sources(app PRIVATE
    src/nand_scratch.c
    ../common/storage/nand_bounded.c
  )
  target_compile_definitions(app PRIVATE
    PENDANT_NAND_SCRATCH_BLOCK=${_pendant_scratch_block}
    PENDANT_NAND_SCRATCH_CS=${PENDANT_NAND_SCRATCH_CS}
  )
endif()
set_property(SOURCE "${CMAKE_CURRENT_BINARY_DIR}/net_image.S" APPEND PROPERTY
  OBJECT_DEPENDS "${PENDANT_NET_IMAGE_BIN}")
