# sallyport port tool (ARCHITECTURE section 15, tool/). It links the
# interpreter for the capture. The executables that it writes do not: their
# link line has libsally, the runtime and SDL3 only (AR-07).
#
# v0.2: Windows x86-64 and Linux x86-64 outputs, zig cc. The tool makes
# outputs for its own host only (FR-04 is v0.4). SDL3 is a static build of
# the pinned source (third_party/manifest.toml, sdl3) in SALLY_SDL3_DIR.

if(NOT ZIG_EXE)
  return()
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
  set(_sally_sdl3_default "${PROJECT_SOURCE_DIR}/build/sdl3-zig-windows")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(_sally_sdl3_default "${PROJECT_SOURCE_DIR}/build/sdl3-zig-linux")
else()
  return()
endif()

set(SALLY_SDL3_DIR "${_sally_sdl3_default}" CACHE PATH "SDL3 static build folder")
set(SALLY_SDL3_SRC "${PROJECT_SOURCE_DIR}/third_party/cache/SDL3-3.4.22" CACHE PATH "SDL3 source folder")

# The tool also has the shared platform layer, for `sallyport play` (FR-45).
add_executable(sallyport sallyport.c batch.c sp_sha256.c capdb.c ${PROJECT_SOURCE_DIR}/runtime/sp_xex.c
  ${PROJECT_SOURCE_DIR}/runtime/sp_input.c ${PROJECT_SOURCE_DIR}/platform/sp_sdl.c
  ${PROJECT_SOURCE_DIR}/platform/sp_audio.c)
target_include_directories(sallyport PRIVATE ${PROJECT_SOURCE_DIR}/runtime ${PROJECT_SOURCE_DIR}/platform
  ${SALLY_SDL3_SRC}/include)
target_link_libraries(sallyport PRIVATE sally sally_interp sally_media ${SALLY_SDL3_DIR}/libSDL3.a)
if(WIN32)
  target_link_libraries(sallyport PRIVATE setupapi winmm imm32 version ole32 oleaut32 gdi32 user32 shell32
    uuid advapi32 cfgmgr32)
else()
  target_link_libraries(sallyport PRIVATE m pthread dl)
endif()
target_compile_options(sallyport PRIVATE ${SALLY_WARNINGS})
target_compile_definitions(sallyport PRIVATE
  "SP_ZIG_EXE=\"${ZIG_EXE}\""
  "SP_SRC_DIR=\"${PROJECT_SOURCE_DIR}\""
  "SP_LIBSALLY=\"$<TARGET_FILE:sally>\""
  "SP_SDL3_LIB=\"${SALLY_SDL3_DIR}/libSDL3.a\""
  "SP_SDL3_INC=\"${SALLY_SDL3_SRC}/include\"")

# v0.3 P3: the capture database format.
add_executable(test_capdb ${PROJECT_SOURCE_DIR}/tests/test_capdb.c capdb.c)
target_include_directories(test_capdb PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(test_capdb PRIVATE ${SALLY_WARNINGS})
add_test(NAME capdb COMMAND test_capdb ${CMAKE_CURRENT_BINARY_DIR})

# v0.3 P8: the batch mode with synthetic images (no port, no corpus file).
if(Python3_Interpreter_FOUND)
  add_test(NAME batch_small
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/test_batch.py $<TARGET_FILE:sallyport>)
endif()
