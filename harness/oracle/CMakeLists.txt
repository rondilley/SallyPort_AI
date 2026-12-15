# sp_oracle (slice S8, TC-03): links libatari800 (GPL). Built only if the
# libatari800 oracle build (atari800 7.2.1 with -DNEW_CYCLE_EXACT) is present.
if(WIN32)
  set(_sally_a8_build "${PROJECT_SOURCE_DIR}/third_party/cache/build-libatari800")
else()
  set(_sally_a8_build "${PROJECT_SOURCE_DIR}/third_party/cache/build-libatari800-linux")
endif()
set(SALLY_ATARI800_BUILD "${_sally_a8_build}"
    CACHE PATH "atari800 7.2.1 libatari800 build folder")
set(SALLY_ATARI800_SRC "${PROJECT_SOURCE_DIR}/third_party/cache/atari800-7.2.1/src"
    CACHE PATH "atari800 7.2.1 source folder (for libatari800.h)")
if(CMAKE_SYSTEM_NAME MATCHES "^(MSYS|CYGWIN)")
  # msys/Cygwin gcc is not WIN32, so the folder above is the Linux (ELF)
  # build, which this linker cannot use. There is no msys libatari800 build.
  message(STATUS "sp_oracle: not built with msys/Cygwin gcc (use a zig preset for TC-03)")
elseif(MSVC)
  # The libatari800 archive is a zig cc (MinGW) build, and wrap_symbol.cmake
  # uses the 'ar x' command, which lib.exe does not have. Use a zig preset.
  message(STATUS "sp_oracle: not built with MSVC (use a zig preset for TC-03)")
elseif(EXISTS "${SALLY_ATARI800_BUILD}/src/libatari800.a" AND EXISTS "${SALLY_ATARI800_SRC}/libatari800/libatari800.h")
  add_executable(sp_oracle sp_oracle.c)
  # SYSTEM: the atari800 header has no prototypes; its warnings are not ours.
  target_include_directories(sp_oracle SYSTEM PRIVATE "${SALLY_ATARI800_SRC}/libatari800")
  target_include_directories(sp_oracle PRIVATE "${PROJECT_SOURCE_DIR}/harness/probe")
  target_compile_definitions(sp_oracle PRIVATE SP_ORACLE_CFG="${PROJECT_SOURCE_DIR}/harness/probe/oracle.cfg")
  # atari800 RANDOM is not cycle-exact: record the RANDOM values of atari800
  # (sp_oracle.c) and give them to the core. atari800 is not changed.
  set(_sally_a8_lib "${SALLY_ATARI800_BUILD}/src/libatari800.a")
  if(WIN32)
    # zig 0.17.1 for Windows ignores --wrap. wrap_symbol.cmake renames the
    # symbol in a copy of the archive, with the same effect.
    find_program(SALLY_OBJCOPY NAMES objcopy llvm-objcopy)
    if(NOT SALLY_OBJCOPY)
      message(FATAL_ERROR "sp_oracle: objcopy not found (needed to wrap POKEY_GetByte on Windows)")
    endif()
    set(_sally_a8_wrapped "${CMAKE_CURRENT_BINARY_DIR}/libatari800_wrapped.a")
    add_custom_command(OUTPUT "${_sally_a8_wrapped}"
      COMMAND "${CMAKE_COMMAND}" "-DLIB_IN=${_sally_a8_lib}" "-DLIB_OUT=${_sally_a8_wrapped}"
              "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/wrap_work" "-DAR=${CMAKE_AR}"
              "-DOBJCOPY=${SALLY_OBJCOPY}" -P "${CMAKE_CURRENT_SOURCE_DIR}/wrap_symbol.cmake"
      DEPENDS "${_sally_a8_lib}" "${CMAKE_CURRENT_SOURCE_DIR}/wrap_symbol.cmake"
      COMMENT "libatari800 copy with POKEY_GetByte wrapped" VERBATIM)
    add_custom_target(sp_oracle_a8 DEPENDS "${_sally_a8_wrapped}")
    add_dependencies(sp_oracle sp_oracle_a8)
    target_link_libraries(sp_oracle PRIVATE sp_common "${_sally_a8_wrapped}")
  else()
    target_link_options(sp_oracle PRIVATE "-Wl,--wrap=POKEY_GetByte")
    target_link_libraries(sp_oracle PRIVATE sp_common "${_sally_a8_lib}" m pthread)
  endif()
  message(STATUS "sp_oracle: using ${_sally_a8_lib}")
else()
  message(STATUS "sp_oracle: libatari800 not found, not built")
endif()
