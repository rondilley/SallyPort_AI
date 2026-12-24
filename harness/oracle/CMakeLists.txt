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
elseif(APPLE)
  # The Apple and zig Mach-O linkers have no --wrap, and wrap_symbol.cmake
  # reads the object names of the Windows build.
  message(STATUS "sp_oracle: not built on macOS (run TC-03 on Windows or Linux)")
elseif(EXISTS "${SALLY_ATARI800_BUILD}/src/libatari800.a" AND EXISTS "${SALLY_ATARI800_SRC}/libatari800/libatari800.h")
  # atari800 RANDOM is not cycle-exact: record the RANDOM values of atari800
  # (sp_oracle.c) and give them to the core. The SIO patch wrap takes back
  # the cycles of its ESC opcode (--atr). atari800 is not changed.
  if(WIN32)
    # zig 0.17.1 for Windows ignores --wrap. wrap_symbol.cmake renames the
    # symbol in a copy of the archive, with the same effect.
    find_program(SALLY_OBJCOPY NAMES objcopy llvm-objcopy)
    if(NOT SALLY_OBJCOPY)
      message(FATAL_ERROR "sp_oracle: objcopy not found (needed to wrap POKEY_GetByte on Windows)")
    endif()
  endif()
  function(sally_oracle_target name a8_lib)
    add_executable(${name} sp_oracle.c)
    # SYSTEM: the atari800 header has no prototypes; its warnings are not ours.
    target_include_directories(${name} SYSTEM PRIVATE "${SALLY_ATARI800_SRC}/libatari800")
    target_include_directories(${name} PRIVATE "${PROJECT_SOURCE_DIR}/harness/probe")
    target_compile_definitions(${name} PRIVATE SP_ORACLE_CFG="${PROJECT_SOURCE_DIR}/harness/probe/oracle.cfg" ${ARGN})
    set(_wrap_antic 0)
    set(_wrap_opts "-Wl,--wrap=POKEY_GetByte" "-Wl,--wrap=SIO_Handler")
    if("SP_A8_TRACE" IN_LIST ARGN)
      set(_wrap_antic 1)
      list(APPEND _wrap_opts "-Wl,--wrap=ANTIC_GetByte")
    endif()
    if(WIN32)
      set(_wrapped "${CMAKE_CURRENT_BINARY_DIR}/lib${name}_a8.a")
      if(name STREQUAL "sp_oracle")
        set(_wrapped "${CMAKE_CURRENT_BINARY_DIR}/libatari800_wrapped.a")
      endif()
      add_custom_command(OUTPUT "${_wrapped}"
        COMMAND "${CMAKE_COMMAND}" "-DLIB_IN=${a8_lib}" "-DLIB_OUT=${_wrapped}"
                "-DWORK=${CMAKE_CURRENT_BINARY_DIR}/wrap_work_${name}" "-DAR=${CMAKE_AR}"
                "-DOBJCOPY=${SALLY_OBJCOPY}" "-DWRAP_ANTIC=${_wrap_antic}" -P "${CMAKE_CURRENT_SOURCE_DIR}/wrap_symbol.cmake"
        DEPENDS "${a8_lib}" "${CMAKE_CURRENT_SOURCE_DIR}/wrap_symbol.cmake"
        COMMENT "libatari800 copy with POKEY_GetByte and SIO_Handler wrapped (${name})" VERBATIM)
      add_custom_target(${name}_a8 DEPENDS "${_wrapped}")
      add_dependencies(${name} ${name}_a8)
      target_link_libraries(${name} PRIVATE sp_common "${_wrapped}")
    else()
      target_link_options(${name} PRIVATE ${_wrap_opts})
      target_link_libraries(${name} PRIVATE sp_common "${a8_lib}" m pthread)
    endif()
    message(STATUS "${name}: using ${a8_lib}")
  endfunction()
  sally_oracle_target(sp_oracle "${SALLY_ATARI800_BUILD}/src/libatari800.a")
  # sp_oracle_trace (diagnosis only): the same harness with an instruction
  # compare (SP_A8_TRACE). It needs a libatari800 build with MONITOR_BREAK and
  # a large CPU_REMEMBER_PC_STEPS (the atari800 PC history).
  set(SALLY_ATARI800_TRACE_BUILD "${_sally_a8_build}-trace"
      CACHE PATH "atari800 7.2.1 libatari800 build with MONITOR_BREAK (sp_oracle_trace)")
  if(EXISTS "${SALLY_ATARI800_TRACE_BUILD}/src/libatari800.a")
    sally_oracle_target(sp_oracle_trace "${SALLY_ATARI800_TRACE_BUILD}/src/libatari800.a" SP_A8_TRACE)
  endif()
else()
  message(STATUS "sp_oracle: libatari800 not found, not built")
endif()
