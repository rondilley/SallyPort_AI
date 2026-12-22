# SallyPort build (ARCHITECTURE section 15). C17, no warnings (MR-03).
cmake_minimum_required(VERSION 3.20)
# Before project(): stop output into the source tree outside build/.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/sally_build_dir_guard.cmake)
sally_check_build_dir("${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
project(SallyPort VERSION 0.4.1 LANGUAGES C)

set(CMAKE_C_STANDARD 17)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# An msys CMake gives /g/... paths. msys converts them in arguments for a
# native compiler (zig.exe), but not in a response file.
if(CMAKE_HOST_SYSTEM_NAME MATCHES "MSYS|CYGWIN")
  set(CMAKE_C_USE_RESPONSE_FILE_FOR_INCLUDES OFF)
  set(CMAKE_C_USE_RESPONSE_FILE_FOR_OBJECTS OFF)
  set(CMAKE_C_USE_RESPONSE_FILE_FOR_LIBRARIES OFF)
endif()

option(SALLY_WERROR "Treat compiler warnings as errors" ON)

if(MSVC)
  set(SALLY_WARNINGS /W4)
  # C4996: MSVC deprecates fopen and similar C17 functions in favor of the
  # Annex K _s forms, which gcc, clang and glibc do not have. Keep C17.
  add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
  if(SALLY_WERROR)
    list(APPEND SALLY_WARNINGS /WX)
  endif()
else()
  set(SALLY_WARNINGS -Wall -Wextra -Wpedantic)
  if(SALLY_WERROR)
    list(APPEND SALLY_WARNINGS -Werror)
  endif()
endif()

find_package(Python3 COMPONENTS Interpreter)

# libsally: the hardware library. Links into outputs and into the port tool.
# It must never contain the interpreter (AR-07, checked by check_link_lines.py).
add_library(sally STATIC core/sally_version.c core/bus.c core/pia.c core/antic.c
  core/gtia.c core/reglog.c core/pokey.c core/machine.c core/state.c)
target_include_directories(sally PUBLIC core)
target_compile_options(sally PRIVATE ${SALLY_WARNINGS})
target_compile_definitions(sally PRIVATE SALLY_VERSION_STRING="${PROJECT_VERSION}")

# sally_interp: the 6502 interpreter over core/cpu_ops.h (MR-01). Only the
# port tool and the tests link it, never an output (AR-07, OPR-06).
add_library(sally_interp STATIC core/cpu_interp.c)
target_link_libraries(sally_interp PUBLIC sally)
target_compile_options(sally_interp PRIVATE ${SALLY_WARNINGS})

# sally_media: image parsers (SR-01, SR-07). Links into the port tool.
add_library(sally_media STATIC media/cart.c media/file.c media/xex.c media/report.c media/rec.c media/atr.c)
target_include_directories(sally_media PUBLIC media)
target_compile_options(sally_media PRIVATE ${SALLY_WARNINGS})

enable_testing()

# TC-02: SingleStepTests 65x02 "6502/v1" set (MIT,
# https://github.com/SingleStepTests/65x02). The data is
# not in the repository. Without it, the test reports SKIP, not a pass.
set(SALLY_SINGLESTEP_DIR "${PROJECT_SOURCE_DIR}/third_party/cache/singlestep-65x02/6502/v1"
    CACHE PATH "Folder of the SingleStepTests 6502/v1 JSON files")
add_executable(test_cpu_single_step tests/cpu_single_step.c)
target_link_libraries(test_cpu_single_step PRIVATE sally_interp)
target_compile_options(test_cpu_single_step PRIVATE ${SALLY_WARNINGS})
add_test(NAME cpu_single_step COMMAND test_cpu_single_step ${SALLY_SINGLESTEP_DIR})
set_tests_properties(cpu_single_step PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 1800)

# Reset, KIL, ANE/LXA, micro-op table and the interrupt rules of HRM 3.4 and 4.8.
add_executable(test_cpu_core tests/test_cpu_core.c)
target_link_libraries(test_cpu_core PRIVATE sally_interp)
target_compile_options(test_cpu_core PRIVATE ${SALLY_WARNINGS})
add_test(NAME cpu_core COMMAND test_cpu_core)

# Slice S3: the 800 48K memory map, the bus and the PIA.
add_executable(test_bus_pia tests/test_bus_pia.c)
target_link_libraries(test_bus_pia PRIVATE sally_interp)
target_compile_options(test_bus_pia PRIVATE ${SALLY_WARNINGS})
add_test(NAME bus_pia COMMAND test_bus_pia)

# Harness tool (not an output): the steal map of one line, for
# tools/hrm_dma_charts.py.
add_executable(sally_steal_map harness/probe/steal_map.c)
target_link_libraries(sally_steal_map PRIVATE sally)
target_compile_options(sally_steal_map PRIVATE ${SALLY_WARNINGS})

# Harness tools: sp_run, sally_gtia_row, and sp_oracle (if libatari800 is
# present). They link the interpreter; none is an output.
add_subdirectory(harness)

# Port tool (v0.2).
add_subdirectory(tool)

add_executable(test_antic tests/test_antic.c)
target_link_libraries(test_antic PRIVATE sally_interp)
target_compile_options(test_antic PRIVATE ${SALLY_WARNINGS})
add_test(NAME antic COMMAND test_antic)

add_executable(test_gtia tests/test_gtia.c)
target_link_libraries(test_gtia PRIVATE sally_interp)
target_compile_options(test_gtia PRIVATE ${SALLY_WARNINGS})
add_test(NAME gtia COMMAND test_gtia)

add_executable(test_version tests/test_version.c)
target_link_libraries(test_version PRIVATE sally)
target_compile_options(test_version PRIVATE ${SALLY_WARNINGS})
target_compile_definitions(test_version PRIVATE SALLY_EXPECTED_VERSION="${PROJECT_VERSION}")
add_test(NAME version COMMAND test_version)

# Build folder guard: path checks only, no file system access.
set(_g ${PROJECT_SOURCE_DIR}/cmake/sally_build_dir_guard.cmake)
foreach(_case
    "ok_build|/r/sp|/r/sp/build"
    "ok_build_sub|/r/sp|/r/sp/build/zig-win"
    "ok_build_case|C:/R/SP|c:/r/sp/Build/x"
    "ok_outside|/r/sp|/t/scratch/tc"
    "ok_sibling|/r/sp|/r/sp2/build"
    "bad_root|/r/sp|/r/sp"
    "bad_root_dotdot|/r/sp/cmake/..|/r/sp"
    "bad_root_slash|C:/r/sp/|c:/r/sp"
    "ok_root_dotdot|/r/sp/cmake/..|/r/sp/build/x"
    "bad_msys_drive|/g/git/sp|/g/git/sp/C:/Users/x/tcbuild"
    "bad_other|/r/sp|/r/sp/core"
    "bad_dotdot|/r/sp|/r/sp/build/../out")
  string(REPLACE "|" ";" _f "${_case}")
  list(GET _f 0 _name)
  list(GET _f 1 _root)
  list(GET _f 2 _bin)
  add_test(NAME guard_${_name}
           COMMAND ${CMAKE_COMMAND} -DSALLY_ROOT=${_root} -DSALLY_BIN=${_bin} -P ${_g})
  if(_name MATCHES "^bad_")
    set_tests_properties(guard_${_name} PROPERTIES
                         PASS_REGULAR_EXPRESSION "build folder refused")
  else()
    set_tests_properties(guard_${_name} PROPERTIES PASS_REGULAR_EXPRESSION "accepted")
  endif()
endforeach()

if(Python3_Interpreter_FOUND)
  # Unit tests of the two check tools, with good and bad cases.
  add_test(NAME tools_unit
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/test_tools.py)
  # TC-22: key and ROM hygiene of the files that git tracks or has staged.
  if(EXISTS ${PROJECT_SOURCE_DIR}/.git)
    add_test(NAME hygiene
             COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/check_hygiene.py --root ${PROJECT_SOURCE_DIR})
  endif()
  # OPR-05 / OPR-06: the real link lines of this build tree.
  add_test(NAME link_lines
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tools/check_link_lines.py ${PROJECT_BINARY_DIR})
endif()

# Audio output of the executables (FR-53, FR-68): no SDL in sp_audio.c.
add_executable(test_audio tests/test_audio.c platform/sp_audio.c)
target_include_directories(test_audio PRIVATE ${PROJECT_SOURCE_DIR}/platform)
target_link_libraries(test_audio PRIVATE sally)
if(UNIX)
  target_link_libraries(test_audio PRIVATE m)
endif()
target_compile_options(test_audio PRIVATE ${SALLY_WARNINGS})
add_test(NAME audio COMMAND test_audio)

add_executable(test_pokey tests/test_pokey.c)
target_link_libraries(test_pokey PRIVATE sally_interp)
target_compile_options(test_pokey PRIVATE ${SALLY_WARNINGS})
add_test(NAME pokey COMMAND test_pokey)

add_executable(test_media tests/test_media.c)
target_link_libraries(test_media PRIVATE sally_media)
target_compile_options(test_media PRIVATE ${SALLY_WARNINGS})
add_test(NAME media COMMAND test_media)

# v0.3 P9: fuzz targets for the CART and XEX parsers (TC-20). v0.5: ATR. Only with
# -DSALLY_FUZZ=ON; the runs are manual (1 hour each), not CTest.
#   MSVC: libFuzzer with AddressSanitizer (fuzz_cart, fuzz_xex).
#   clang (not zig): libFuzzer with AddressSanitizer and UBSan.
#   clang and zig cc: fuzz_replay_cart and fuzz_replay_xex run the saved
#   inputs with UBSan in trap mode (MSVC has no UBSan).
option(SALLY_FUZZ "Build the parser fuzz targets (TC-20)" OFF)
if(SALLY_FUZZ)
  foreach(_t cart xex atr)
    if(MSVC OR (CMAKE_C_COMPILER_ID STREQUAL "Clang" AND NOT ZIG_EXE))
      add_executable(fuzz_${_t} tests/fuzz/fuzz_${_t}.c media/xex.c media/cart.c media/atr.c)
      target_include_directories(fuzz_${_t} PRIVATE media)
      target_compile_options(fuzz_${_t} PRIVATE ${SALLY_WARNINGS})
      if(MSVC)
        target_compile_options(fuzz_${_t} PRIVATE /fsanitize=address /fsanitize=fuzzer /Zi)
        target_link_options(fuzz_${_t} PRIVATE /DEBUG /INCREMENTAL:NO)
      else()
        target_compile_options(fuzz_${_t} PRIVATE -g -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all)
        target_link_options(fuzz_${_t} PRIVATE -fsanitize=fuzzer,address,undefined)
      endif()
    endif()
    if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
      add_executable(fuzz_replay_${_t} tests/fuzz/fuzz_replay.c tests/fuzz/fuzz_${_t}.c media/xex.c media/cart.c media/atr.c)
      target_include_directories(fuzz_replay_${_t} PRIVATE media)
      target_compile_options(fuzz_replay_${_t} PRIVATE ${SALLY_WARNINGS} -fsanitize=undefined -fsanitize-trap=undefined
                             -fno-sanitize-recover=all)
    endif()
  endforeach()
endif()

# v0.2: the XEX loader trap of the outputs and the port tool (FR-33).
add_executable(test_xex_load tests/test_xex_load.c runtime/sp_xex.c)
target_include_directories(test_xex_load PRIVATE runtime)
target_link_libraries(test_xex_load PRIVATE sally)
target_compile_options(test_xex_load PRIVATE ${SALLY_WARNINGS})
add_test(NAME xex_load COMMAND test_xex_load)

# v0.3 P1: machine state save and load. With no arguments, a synthetic OS
# ROM; with --os and --image, a local corpus title (not in CTest).
add_executable(test_state tests/test_state.c runtime/sp_xex.c)
target_include_directories(test_state PRIVATE runtime)
target_link_libraries(test_state PRIVATE sally_interp sally_media)
target_compile_options(test_state PRIVATE ${SALLY_WARNINGS})
add_test(NAME state COMMAND test_state)

# v0.3 P2: the missed-code report format.
add_executable(test_report tests/test_report.c)
target_link_libraries(test_report PRIVATE sally_media)
target_compile_options(test_report PRIVATE ${SALLY_WARNINGS})
add_test(NAME report COMMAND test_report)

# v0.3 P5: the input recording format (DR-02).
add_executable(test_rec tests/test_rec.c)
target_link_libraries(test_rec PRIVATE sally_media)
target_compile_options(test_rec PRIVATE ${SALLY_WARNINGS})
add_test(NAME rec COMMAND test_rec)

# A1: the touch controls on the screen (FR-56), pure logic with no SDL.
add_executable(test_touch tests/test_touch.c platform/sp_touch.c)
target_include_directories(test_touch PRIVATE platform)
target_compile_options(test_touch PRIVATE ${SALLY_WARNINGS})
if(NOT MSVC)
  target_link_libraries(test_touch PRIVATE m)
endif()
add_test(NAME touch COMMAND test_touch)

# v0.3 P6: the XL/XE 64K model (FR-25b).
add_executable(test_xl tests/test_xl.c)
target_link_libraries(test_xl PRIVATE sally_interp)
target_compile_options(test_xl PRIVATE ${SALLY_WARNINGS})
add_test(NAME xl COMMAND test_xl ${PROJECT_SOURCE_DIR}/third_party/cache/roms_from_atari800)

# v0.5: XEGS cartridge banks (FR-12) and the 130XE extended memory (FR-25c).
add_executable(test_xegs tests/test_xegs.c)
target_link_libraries(test_xegs PRIVATE sally_interp)
target_compile_options(test_xegs PRIVATE ${SALLY_WARNINGS})
add_test(NAME xegs COMMAND test_xegs)

# The SIOV service (FR-31, v0.5) on an ATR in memory.
add_executable(test_sio tests/test_sio.c runtime/sp_sio.c)
target_include_directories(test_sio PRIVATE runtime)
target_link_libraries(test_sio PRIVATE sally_interp sally_media)
target_compile_options(test_sio PRIVATE ${SALLY_WARNINGS})
add_test(NAME sio COMMAND test_sio)
