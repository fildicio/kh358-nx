# SPDX-License-Identifier: MIT
# Copyright (c) 2026 fildicio and contributors
# Cross-compilation toolchain for Nintendo Switch homebrew (NRO) via devkitPro's devkitA64.
# Mirrors the hardware-proven pattern of fildicio/jak-project-nx's cmake/toolchains/Switch.cmake.
# Inside the devkitpro/devkita64 Docker image DEVKITPRO is always /opt/devkitpro.

if(NOT DEFINED DEVKITPRO)
  if(DEFINED ENV{DEVKITPRO})
    set(DEVKITPRO "$ENV{DEVKITPRO}")
  else()
    set(DEVKITPRO "/opt/devkitpro")
  endif()
endif()
string(REPLACE "\\" "/" DEVKITPRO "${DEVKITPRO}")
set(DEVKITA64 "${DEVKITPRO}/devkitA64")

set(CMAKE_SYSTEM_NAME Generic)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

# devkitPro uses .exe names under Windows/MSYS2 and extension-less names on Linux/macOS/Docker.
if(CMAKE_HOST_WIN32)
  set(SWITCH_HOST_EXE_SUFFIX ".exe")
else()
  set(SWITCH_HOST_EXE_SUFFIX "")
endif()

set(SWITCH_TOOLCHAIN_BIN "${DEVKITA64}/bin")
set(CMAKE_C_COMPILER   "${SWITCH_TOOLCHAIN_BIN}/aarch64-none-elf-gcc${SWITCH_HOST_EXE_SUFFIX}")
set(CMAKE_CXX_COMPILER "${SWITCH_TOOLCHAIN_BIN}/aarch64-none-elf-g++${SWITCH_HOST_EXE_SUFFIX}")
set(CMAKE_ASM_COMPILER "${SWITCH_TOOLCHAIN_BIN}/aarch64-none-elf-gcc${SWITCH_HOST_EXE_SUFFIX}")
set(CMAKE_AR           "${SWITCH_TOOLCHAIN_BIN}/aarch64-none-elf-gcc-ar${SWITCH_HOST_EXE_SUFFIX}")
set(CMAKE_RANLIB        "${SWITCH_TOOLCHAIN_BIN}/aarch64-none-elf-gcc-ranlib${SWITCH_HOST_EXE_SUFFIX}")

# -mcpu implies -march; a bare "-march=armv8-a" (no +crc) would silently disable CRC32 intrinsics.
# devkitA64 defaults to UNSIGNED char: the decompiled runtime stores -1 sentinels in plain `char`
# fields and compares against -1 -- match MSVC (signed) as the whole codebase assumes.
# -fwrapv: the DS's fixed-point arithmetic relies on signed wraparound that MSVC performs in
# practice; make it defined for GCC too. -fno-strict-aliasing: the game's memory is reinterpreted
# through the window constantly.
# -fno-omit-frame-pointer: the heartbeat names a parked thread's wait by the return addresses
# above OS_LoadContext (threads.c's park record), a chain that only reads while frames are kept.
set(SWITCH_ARCH_FLAGS "-mtune=cortex-a57 -mtp=soft -fPIE -mcpu=cortex-a57+crc+fp+simd -fsigned-char -fwrapv -fno-strict-aliasing -fno-omit-frame-pointer")

# newlib's sys/param.h doesn't define __BYTE_ORDER -- AArch64 on Switch is always little-endian.
set(CMAKE_C_FLAGS_INIT   "${SWITCH_ARCH_FLAGS} -D__SWITCH__ -D__BYTE_ORDER=1234 -DKHDAYS_SWITCH")
set(CMAKE_CXX_FLAGS_INIT "${SWITCH_ARCH_FLAGS} -D__SWITCH__ -D__BYTE_ORDER=1234 -DKHDAYS_SWITCH")
set(CMAKE_ASM_FLAGS_INIT "${SWITCH_ARCH_FLAGS} -D__SWITCH__")

# PIE link hygiene: libnx processes NRO relocations at load time while segments already carry
# their final permissions; a relocation targeting a read-only page is an instant data abort
# before main. libnx's switch.specs turns that into a link-time error; the fix is compiling
# every TU with -fPIE, never silencing it with -z notext.
set(CMAKE_EXE_LINKER_FLAGS_INIT
    "-specs=${DEVKITPRO}/libnx/switch.specs ${SWITCH_ARCH_FLAGS} -L${DEVKITPRO}/libnx/lib -L${DEVKITPRO}/portlibs/switch/lib")

set(CMAKE_FIND_ROOT_PATH "${DEVKITA64}/aarch64-none-elf" "${DEVKITPRO}/libnx" "${DEVKITPRO}/portlibs/switch")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

include_directories(SYSTEM "${DEVKITPRO}/libnx/include" "${DEVKITPRO}/portlibs/switch/include")
link_directories("${DEVKITPRO}/libnx/lib" "${DEVKITPRO}/portlibs/switch/lib")

set(NINTENDO_SWITCH TRUE)