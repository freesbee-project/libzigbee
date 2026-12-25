# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.13)

# The TC32 toolchain has no CMake platform file: describe it before project().
if(NOT DEFINED TOOLCHAIN_PREFIX)
  message(FATAL_ERROR "Set -DTOOLCHAIN_PREFIX=<directory that holds bin/tc32-elf-gcc>")
endif()
get_filename_component(TOOLCHAIN_PREFIX "${TOOLCHAIN_PREFIX}" ABSOLUTE)

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_TRY_COMPILE_TARGET_TYPE STATIC_LIBRARY)
set(CMAKE_C_COMPILER "${TOOLCHAIN_PREFIX}/bin/tc32-elf-gcc")
set(CMAKE_AR "${TOOLCHAIN_PREFIX}/bin/tc32-elf-ar" CACHE FILEPATH "" FORCE)
set(CMAKE_RANLIB "${TOOLCHAIN_PREFIX}/bin/tc32-elf-ranlib" CACHE FILEPATH "" FORCE)

project(libzigbee C)

set(CMAKE_C_STANDARD 99)
set(CMAKE_C_EXTENSIONS ON)
# ar in this toolchain is older than the options CMake passes by default.
set(CMAKE_C_ARCHIVE_CREATE "<CMAKE_AR> rc <TARGET> <OBJECTS>")
set(CMAKE_C_ARCHIVE_FINISH "<CMAKE_RANLIB> <TARGET>")

set(SDK ${CMAKE_CURRENT_SOURCE_DIR}/src/sdk)
set(MODULES af aps bdb common gp mac nwk ss zbapi zdo)

set(STACK_SOURCES)
set(STACK_INCLUDES)
foreach(module ${MODULES})
  file(GLOB module_sources CONFIGURE_DEPENDS src/${module}/*.c)
  list(APPEND STACK_SOURCES ${module_sources})
  list(APPEND STACK_INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/src/${module})
endforeach()
if(NOT STACK_SOURCES)
  message(FATAL_ERROR "No stack sources under src/ yet")
endif()

# The chip decides the SDK headers and the table sizes of zb_config.h.
set(ZB_CHIP 8258 CACHE STRING "Telink chip family: 8258 or 826x")
if(ZB_CHIP STREQUAL "8258")
  set(CHIP_DEFS MCU_CORE_8258=1 MCU_STARTUP_8258=1)
  set(CHIP_INCLUDES ${SDK}/platform/chip_8258)
elseif(ZB_CHIP STREQUAL "826x")
  set(CHIP_DEFS MCU_CORE_826x=1 CHIP_8269=1)
  set(CHIP_INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/src/chip/826x ${SDK}/platform/chip_826x)
else()
  message(FATAL_ERROR "ZB_CHIP must be 8258 or 826x, not ${ZB_CHIP}")
endif()

# The application directory supplies the stack_cfg.h that SDK headers include.
set(SDK_INCLUDES
  ${SDK}/apps/sampleContactSensor
  ${SDK}/proj ${SDK}/proj/common ${SDK}/proj/os ${SDK}/proj/drivers
  ${SDK}/platform ${CHIP_INCLUDES} ${SDK}/platform/services/b85m
  ${SDK}/zigbee/common/includes ${SDK}/zigbee/aps ${SDK}/zigbee/af
  ${SDK}/zigbee/bdb/includes ${SDK}/zigbee/gp ${SDK}/zigbee/mac/includes
  ${SDK}/zigbee/nwk/includes ${SDK}/zigbee/ss ${SDK}/zigbee/zcl
  ${SDK}/zigbee/zcl/zll_commissioning ${SDK}/zigbee/zdo ${SDK}/zigbee/zbapi)

# -fpack-struct, -fshort-enums and -fshort-wchar set the ABI shared with the
# open part of the SDK.
# The library works either way; everything linked together must agree.
option(ZB_ABI_FLAGS "Packed structures, short enums and wchar, as the SDK has them" ON)
set(ABI_FLAGS -fms-extensions)
if(ZB_ABI_FLAGS)
  list(APPEND ABI_FLAGS -fpack-struct -fshort-enums -fshort-wchar)
endif()
# -Os: with -O2 the router samples grow into the NV area of a 512K flash.
# -fno-jump-tables: this GCC with -Os emits a table of offsets for a switch and
# reads it as a table of addresses.
set(CODE_FLAGS -Os -fno-jump-tables -ffunction-sections -fdata-sections -fomit-frame-pointer
  -fno-inline-functions -finline-small-functions -nostdlib)
set(WARN_FLAGS -Wall -Wextra -Wno-unused-parameter)

# Master keys of distributed and touchlink joining, 32 hex digits each. The
# repository has no values: without them those modes are not available.
set(KEY_LINES "")
foreach(key SS_LINKKEY_DISTRIBUTED_MASTER SS_TOUCHLINK_KEY_MASTER)
  set(${key} "" CACHE STRING "32 hex digits, or empty")
  if(NOT "${${key}}" STREQUAL "")
    string(LENGTH "${${key}}" length)
    if(NOT length EQUAL 32 OR NOT "${${key}}" MATCHES "^[0-9A-Fa-f]+$")
      message(FATAL_ERROR "${key} must be 32 hex digits")
    endif()
    string(REGEX REPLACE "(..)" "0x\\1," octets "${${key}}")
    string(APPEND KEY_LINES "#define ${key} {${octets}}\n")
  endif()
endforeach()
# A header in the build directory, not -D options: the shell of make would
# expand the braces.
if(NOT KEY_LINES STREQUAL "")
  set(KEY_HEADER ${CMAKE_BINARY_DIR}/keys/zb_keys.h)
  file(GENERATE OUTPUT ${KEY_HEADER} CONTENT "${KEY_LINES}")
  set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/src/ss/ss_ib.c
    PROPERTIES COMPILE_FLAGS "-include ${KEY_HEADER}")
endif()

function(add_stack role end_device router coordinator role_define)
  add_library(zb_${role} STATIC ${STACK_SOURCES})
  set_target_properties(zb_${role} PROPERTIES
    ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR})
  target_include_directories(zb_${role} PRIVATE ${STACK_INCLUDES})
  target_include_directories(zb_${role} SYSTEM PRIVATE ${SDK_INCLUDES})
  target_compile_options(zb_${role} PRIVATE ${ABI_FLAGS} ${CODE_FLAGS} ${WARN_FLAGS})
  target_compile_definitions(zb_${role} PRIVATE
    ${CHIP_DEFS} NV_ENABLE=1 SECURITY_ENABLE=1
    END_DEVICE=${end_device} ROUTER=${router} COORDINATOR=${coordinator}
    ${role_define}=1)
endfunction()

add_stack(ed 1 0 0 ZB_ED_ROLE)
add_stack(router 0 1 0 ZB_ROUTER_ROLE)
add_stack(coordinator 0 0 1 ZB_COORDINATOR_ROLE)
