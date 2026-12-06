# sp_oracle (slice S8, TC-03): links libatari800 (GPL). Built only if the
# oracle build of docs/frame_contract.md section 1 is present.
set(SALLY_ATARI800_BUILD "${PROJECT_SOURCE_DIR}/third_party/cache/build-libatari800-linux"
    CACHE PATH "atari800 7.2.1 libatari800 build folder")
set(SALLY_ATARI800_SRC "${PROJECT_SOURCE_DIR}/third_party/cache/atari800-7.2.1/src"
    CACHE PATH "atari800 7.2.1 source folder (for libatari800.h)")
if(EXISTS "${SALLY_ATARI800_BUILD}/src/libatari800.a" AND EXISTS "${SALLY_ATARI800_SRC}/libatari800/libatari800.h")
  add_executable(sp_oracle sp_oracle.c)
  # SYSTEM: the atari800 header has no prototypes; its warnings are not ours.
  target_include_directories(sp_oracle SYSTEM PRIVATE "${SALLY_ATARI800_SRC}/libatari800")
  target_include_directories(sp_oracle PRIVATE "${PROJECT_SOURCE_DIR}/harness/probe")
  target_compile_definitions(sp_oracle PRIVATE SP_ORACLE_CFG="${PROJECT_SOURCE_DIR}/harness/probe/oracle.cfg")
  # D17: record the RANDOM values of atari800 (sp_oracle.c). atari800 is not changed.
  target_link_options(sp_oracle PRIVATE "-Wl,--wrap=POKEY_GetByte")
  target_link_libraries(sp_oracle PRIVATE sp_common "${SALLY_ATARI800_BUILD}/src/libatari800.a" m pthread)
  message(STATUS "sp_oracle: using ${SALLY_ATARI800_BUILD}/src/libatari800.a")
else()
  message(STATUS "sp_oracle: libatari800 not found, not built")
endif()
