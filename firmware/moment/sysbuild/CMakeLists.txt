# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.20.0)
set(PENDANT_BOARD_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../refs/COREkunas__RePendant/independent_firmware"
    CACHE PATH "Board root containing boards/openpendant/open_pendant")
list(APPEND BOARD_ROOT "${PENDANT_BOARD_ROOT}")
find_package(Sysbuild REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(sysbuild LANGUAGES)
