# sally_build_dir_guard.cmake - stop a configure that would write build output
# into the source tree outside build/.
#
# Rule: a build folder in the repository must be <repo>/build or a folder in
# it (.gitignore ignores build/). A build folder outside the repository is
# permitted.
#
# Two known causes (2026-12-05):
# 1. An msys CMake (for example msys64/usr/bin/cmake on the Git Bash PATH)
#    reads a Windows path such as C:/Users/x as relative. "-B C:/Users/x" then
#    makes <repo>/C:/Users/x, and msys keeps the colon as U+F03A in the name.
# 2. "cmake -P cmake/zig-toolchain.cmake" sets CMAKE_BINARY_DIR to the current
#    folder. From the repository root, the wrappers go into <repo>/zig-wrappers.
#
# CMake makes the -B folder itself before it reads CMakeLists.txt, so this
# guard cannot stop that empty folder. It stops all output into it.
#
# Script mode, for the tests:
#   cmake -DSALLY_ROOT=<repo> -DSALLY_BIN=<build folder> -P sally_build_dir_guard.cmake

include_guard(GLOBAL)

function(sally_check_build_dir root bin)
  # Windows and msys file names ignore case, so compare in lower case.
  string(TOLOWER "${root}" _root)
  string(TOLOWER "${bin}" _bin)
  cmake_path(NORMAL_PATH _root)
  cmake_path(NORMAL_PATH _bin)
  # NORMAL_PATH gives "<repo>/" for "<repo>/cmake/..", and "<repo>/" is not
  # a prefix of "<repo>". Remove the trailing slash (but keep "/" and "c:/").
  foreach(_v _root _bin)
    if(NOT ${_v} MATCHES "^(/|[a-z]:/)$")
      string(REGEX REPLACE "/+$" "" ${_v} "${${_v}}")
    endif()
  endforeach()
  cmake_path(IS_PREFIX _root "${_bin}" NORMALIZE _inside)
  if(NOT _inside)
    return()
  endif()
  cmake_path(RELATIVE_PATH _bin BASE_DIRECTORY "${_root}" OUTPUT_VARIABLE _rel)
  string(REGEX REPLACE "/+$" "" _rel "${_rel}")
  if(_rel STREQUAL "build" OR _rel MATCHES "^build/")
    return()
  endif()

  if(_rel MATCHES ":")
    set(_cause
      "The path has a colon after the repository root. An msys CMake reads a "
      "Windows path such as C:/... as relative. Give the msys CMake an msys "
      "path (/c/...), or use the native cmake.exe.")
  elseif(_rel STREQUAL "" OR _rel STREQUAL ".")
    set(_cause
      "The build folder is the repository root (an in-source build, or "
      "\"cmake -P\" from the repository root).")
  else()
    set(_cause "The build folder is in the repository but not in build/.")
  endif()
  string(CONCAT _cause ${_cause})
  message(FATAL_ERROR
    "SallyPort build folder refused: ${bin}\n"
    "${_cause}\n"
    "Use a preset (cmake --preset <name>, see CMakePresets.json): it sets the "
    "build folder to <repo>/build/<name>.\n"
    "CMake possibly made this folder before the check. Examine it, then "
    "remove it if it is not yours.")
endfunction()

if(CMAKE_SCRIPT_MODE_FILE STREQUAL CMAKE_CURRENT_LIST_FILE)
  sally_check_build_dir("${SALLY_ROOT}" "${SALLY_BIN}")
  message(STATUS "build folder accepted: ${SALLY_BIN}")
endif()
