# SPDX-License-Identifier: Apache-2.0
# Pinned open-source Opus 1.6.1 fixed-point encoder integration.
# Source tree is the local OpenPendant/RePendant offline checkout under refs/.
if(NOT TARGET app OR NOT TARGET zephyr_interface OR TARGET opus)
  message(FATAL_ERROR "Opus requires this Zephyr app and no existing opus target")
endif()
set(PENDANT_OPUS_SOURCE "${CMAKE_CURRENT_LIST_DIR}/../../../refs/COREkunas__RePendant/third_party/opus-1.6.1"
    CACHE PATH "Pinned Opus 1.6.1 source tree")
get_filename_component(_opus_source "${PENDANT_OPUS_SOURCE}" ABSOLUTE)
if(NOT EXISTS "${_opus_source}/CMakeLists.txt")
  message(FATAL_ERROR "Pinned Opus source tree not found: ${_opus_source}")
endif()
foreach(_opus_on OPUS_FIXED_POINT OPUS_DISABLE_INTRINSICS OPUS_ASSERTIONS
    OPUS_HARDENING OPUS_STACK_PROTECTOR OPUS_VAR_ARRAYS)
  set(${_opus_on} ON CACHE BOOL "Pinned Opus codec configuration" FORCE)
endforeach()
foreach(_opus_off BUILD_SHARED_LIBS BUILD_TESTING OPUS_BUILD_SHARED_LIBRARY
    OPUS_BUILD_TESTING OPUS_BUILD_PROGRAMS OPUS_BUILD_FRAMEWORK
    OPUS_ENABLE_FLOAT_API OPUS_FORTIFY_SOURCE OPUS_USE_ALLOCA
    OPUS_NONTHREADSAFE_PSEUDOSTACK OPUS_DRED OPUS_OSCE OPUS_DEEP_PLC
    OPUS_FAST_MATH OPUS_FLOAT_APPROX OPUS_FUZZING OPUS_CUSTOM_MODES
    OPUS_FIXED_POINT_DEBUG OPUS_CHECK_ASM OPUS_DNN_FLOAT_DEBUG
    OPUS_INSTALL_PKG_CONFIG_MODULE OPUS_INSTALL_CMAKE_CONFIG_MODULE)
  set(${_opus_off} OFF CACHE BOOL "Pinned Opus codec configuration" FORCE)
endforeach()
function(_skiej_add_opus)
  set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -fno-fast-math")
  add_subdirectory("${_opus_source}" "${CMAKE_CURRENT_BINARY_DIR}/custom_opus")
endfunction()
_skiej_add_opus()
target_link_libraries(opus PRIVATE zephyr_interface)
target_compile_definitions(opus PRIVATE OVERRIDE_celt_fatal=1 OPENPENDANT_SILK_FATAL_REDIRECT=1
  OPUS_ARM_INLINE_ASM=1 OPUS_ARM_INLINE_EDSP=1 OPUS_ARM_INLINE_MEDIA=1)
target_compile_options(opus PRIVATE -UNDEBUG -fstack-usage -mfloat-abi=soft
  -fno-fast-math -fno-strict-aliasing -ffunction-sections -fdata-sections)
get_target_property(_opus_source_dir opus SOURCE_DIR)
get_target_property(_opus_sources opus SOURCES)
foreach(_opus_unit IN LISTS _opus_sources)
  if(_opus_unit MATCHES "\\.c$")
    get_filename_component(_opus_unit_abs "${_opus_unit}" ABSOLUTE BASE_DIR "${_opus_source_dir}")
    cmake_path(IS_PREFIX _opus_source "${_opus_unit_abs}" NORMALIZE _opus_is_vendor)
    if(NOT _opus_is_vendor OR NOT EXISTS "${_opus_unit_abs}")
      message(FATAL_ERROR "Opus optimization source is outside pinned vendor tree: ${_opus_unit_abs}")
    endif()
    set_property(SOURCE "${_opus_unit_abs}" TARGET_DIRECTORY opus APPEND PROPERTY COMPILE_OPTIONS -O3)
  endif()
endforeach()
target_compile_options(opus PRIVATE
  "SHELL:-include \"${CMAKE_CURRENT_LIST_DIR}/opus_silk_fatal_override.h\"")
target_sources(app PRIVATE "${CMAKE_CURRENT_LIST_DIR}/opus_fatal.c")
target_link_libraries(app PRIVATE opus)
