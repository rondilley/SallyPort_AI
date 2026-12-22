# SallyPort harness (ARCHITECTURE section 15). Nothing here links into an
# output. libatari800 (GPL) links only into the targets in harness/oracle.

add_library(sp_common STATIC sp_common.c ${PROJECT_SOURCE_DIR}/runtime/sp_xex.c ${PROJECT_SOURCE_DIR}/runtime/sp_sio.c)
target_include_directories(sp_common PUBLIC . ${PROJECT_SOURCE_DIR}/runtime)
target_link_libraries(sp_common PUBLIC sally_interp sally_media)
target_compile_options(sp_common PRIVATE ${SALLY_WARNINGS})

# Development emulator, headless: TC-01 hashes and TC-10 speed. No GPL code.
add_executable(sp_run sp_run.c)
target_link_libraries(sp_run PRIVATE sp_common)
target_compile_options(sp_run PRIVATE ${SALLY_WARNINGS})

# Core side of the delay_probe compare.
add_executable(sally_gtia_row probe/gtia_row.c)
target_link_libraries(sally_gtia_row PRIVATE sally_interp)
target_compile_options(sally_gtia_row PRIVATE ${SALLY_WARNINGS})

# Core side of the Altirra compare (tools/altirra_compare.py). No GPL code;
# the Altirra oracle itself builds outside CMake (tools/altirra_build.py).
add_executable(sp_rows altirra/sp_rows.c)
target_link_libraries(sp_rows PRIVATE sp_common)
target_compile_options(sp_rows PRIVATE ${SALLY_WARNINGS})

add_subdirectory(oracle)
