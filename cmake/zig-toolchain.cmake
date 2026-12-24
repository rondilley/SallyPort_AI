# zig-toolchain.cmake - build SallyPort with zig cc (REQUIREMENTS IR-03, MR-03).
#
#   cmake -S . -B build/zig-windows -G "Unix Makefiles" \
#         -DCMAKE_TOOLCHAIN_FILE=cmake/zig-toolchain.cmake -DZIG_TARGET=x86_64-windows-gnu
#
# ZIG_TARGET: x86_64-windows-gnu, x86_64-linux-gnu.2.28 (glibc 2.28, IR-04) or
# aarch64-macos.11.0 (on a Mac only: the link needs the Apple SDK).
# ZIG_EXE: path of zig; found on PATH or in third_party/cache/zig-* if not given.
# The file writes wrapper scripts (cc, c++, ar, ranlib) in the build folder, because
# CMake needs one program for each tool. The wrappers set the zig cache
# folders, because msys make removes the environment that zig uses.

set(ZIG_TARGET "x86_64-windows-gnu" CACHE STRING "zig target triple")
if(NOT ZIG_EXE)
  file(GLOB _sally_zig_dirs "${CMAKE_CURRENT_LIST_DIR}/../third_party/cache/zig-*")
  find_program(ZIG_EXE NAMES zig HINTS ${_sally_zig_dirs})
endif()
if(NOT ZIG_EXE)
  message(FATAL_ERROR "zig not found: set ZIG_EXE (pinned version in third_party/manifest.toml)")
endif()
# CMake reads this file again in each try_compile test project, which does not
# get the cache of the main project. Without this, a -DZIG_EXE value is lost
# there, and the compiler check fails if zig is not in third_party/cache.
foreach(_v ZIG_EXE ZIG_TARGET)
  if(NOT _v IN_LIST CMAKE_TRY_COMPILE_PLATFORM_VARIABLES)
    list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES ${_v})
  endif()
endforeach()

if(ZIG_TARGET MATCHES "windows")
  set(CMAKE_SYSTEM_NAME Windows)
elseif(ZIG_TARGET MATCHES "linux")
  set(CMAKE_SYSTEM_NAME Linux)
elseif(ZIG_TARGET MATCHES "macos")
  set(CMAKE_SYSTEM_NAME Darwin)
else()
  message(FATAL_ERROR "ZIG_TARGET ${ZIG_TARGET} is not a SallyPort target")
endif()
if(ZIG_TARGET MATCHES "^aarch64")
  set(CMAKE_SYSTEM_PROCESSOR arm64)
else()
  set(CMAKE_SYSTEM_PROCESSOR x86_64)
endif()

# Also covers "cmake -P" on this file, which does not read CMakeLists.txt.
include(${CMAKE_CURRENT_LIST_DIR}/sally_build_dir_guard.cmake)
sally_check_build_dir("${CMAKE_CURRENT_LIST_DIR}/.." "${CMAKE_BINARY_DIR}")

# zig.exe writes G:/... paths in its dependency files. An msys CMake writes
# them as harness/G:/... for a target in a subfolder, and msys make stops
# ("multiple target patterns"). The CMake dependency scanner writes msys
# paths. This must be set before project().
if(CMAKE_HOST_SYSTEM_NAME MATCHES "MSYS|CYGWIN")
  set(CMAKE_DEPENDS_USE_COMPILER FALSE)
endif()

set(_sally_wrap "${CMAKE_BINARY_DIR}/zig-wrappers")
set(_sally_cache "${CMAKE_BINARY_DIR}/zig-cache")
file(MAKE_DIRECTORY "${_sally_wrap}")
# A native Windows CMake (for example the Visual Studio CMake) cannot run a shell
# script, so it gets .cmd wrappers. An msys or Linux CMake gets sh wrappers.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
  set(_sally_ext ".cmd")
  file(TO_NATIVE_PATH "${ZIG_EXE}" _sally_zig_native)
  file(TO_NATIVE_PATH "${_sally_cache}" _sally_cache_native)
else()
  set(_sally_ext "")
endif()

foreach(_tool cc c++ ar ranlib)
  if(_tool STREQUAL "cc" OR _tool STREQUAL "c++")
    set(_args "${_tool} -target ${ZIG_TARGET}")
  else()
    set(_args "${_tool}")
  endif()
  if(_sally_ext STREQUAL ".cmd")
    # cmd.exe needs CRLF. NEWLINE_STYLE sets it on all hosts; file(WRITE)
    # on a native Windows CMake changes LF to CRLF, so "\r\n" gave CR CR LF.
    string(CONCAT _sally_cmd
      "@echo off\n"
      "if not defined ZIG_GLOBAL_CACHE_DIR set \"ZIG_GLOBAL_CACHE_DIR=${_sally_cache_native}\"\n"
      "if not defined ZIG_LOCAL_CACHE_DIR set \"ZIG_LOCAL_CACHE_DIR=${_sally_cache_native}\"\n"
      "\"${_sally_zig_native}\" ${_args} %*\n")
    file(CONFIGURE OUTPUT "${_sally_wrap}/zig-${_tool}.cmd" CONTENT "${_sally_cmd}"
         @ONLY NEWLINE_STYLE CRLF)
    continue()
  endif()
  file(WRITE "${_sally_wrap}/zig-${_tool}"
"#!/bin/sh
: \"\${ZIG_GLOBAL_CACHE_DIR:=${_sally_cache}}\"
: \"\${ZIG_LOCAL_CACHE_DIR:=${_sally_cache}}\"
export ZIG_GLOBAL_CACHE_DIR ZIG_LOCAL_CACHE_DIR
exec \"${ZIG_EXE}\" ${_args} \"$@\"
")
  file(CHMOD "${_sally_wrap}/zig-${_tool}" PERMISSIONS
       OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)
endforeach()

set(CMAKE_C_COMPILER "${_sally_wrap}/zig-cc${_sally_ext}")
# C++ only for third-party code that needs it (SDL3); SallyPort is C17.
set(CMAKE_CXX_COMPILER "${_sally_wrap}/zig-c++${_sally_ext}")
set(CMAKE_AR "${_sally_wrap}/zig-ar${_sally_ext}" CACHE FILEPATH "" FORCE)
set(CMAKE_RANLIB "${_sally_wrap}/zig-ranlib${_sally_ext}" CACHE FILEPATH "" FORCE)

