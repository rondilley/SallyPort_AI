# SallyPort build (ARCHITECTURE section 15). C17, no warnings (MR-03).
cmake_minimum_required(VERSION 3.20)
# Before project(): stop output into the source tree outside build/.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/sally_build_dir_guard.cmake)
sally_check_build_dir("${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_BINARY_DIR}")
project(SallyPort VERSION 0.1.0 LANGUAGES C)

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
add_library(sally STATIC core/sally_version.c)
target_include_directories(sally PUBLIC core)
target_compile_options(sally PRIVATE ${SALLY_WARNINGS})
target_compile_definitions(sally PRIVATE SALLY_VERSION_STRING="${PROJECT_VERSION}")

enable_testing()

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
  # Unit tests of the two CI check tools, with good and bad cases.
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
