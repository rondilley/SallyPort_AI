# sallyport port tool (ARCHITECTURE section 15, tool/). It links the
# interpreter for the capture. The executables that it writes do not: their
# link line has libsally, the runtime and SDL3 only (AR-07).
#
# Windows x86-64 and Linux x86-64 outputs, zig cc. SDL3 is a static build of
# the pinned source (third_party/manifest.toml, sdl3) in SALLY_SDL3_DIR. From
# v0.4 (FR-04) the tool also makes outputs for the other OS, with the SDL3
# static build of that OS in SALLY_SDL3_OTHER_DIR. On a Mac, the tool makes
# macOS arm64 outputs only (decision 30), with the frameworks of the Apple SDK.

if(NOT ZIG_EXE)
  return()
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Windows")
  set(_sally_sdl3_default "${PROJECT_SOURCE_DIR}/build/sdl3-zig-windows")
  set(_sally_sdl3_other "${PROJECT_SOURCE_DIR}/build/sdl3-zig-linux")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  set(_sally_sdl3_default "${PROJECT_SOURCE_DIR}/build/sdl3-zig-linux")
  set(_sally_sdl3_other "${PROJECT_SOURCE_DIR}/build/sdl3-zig-windows")
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
  set(_sally_sdl3_default "${PROJECT_SOURCE_DIR}/build/sdl3-macos")
  set(_sally_sdl3_other "")
  execute_process(COMMAND xcrun --sdk macosx --show-sdk-path OUTPUT_VARIABLE _sally_sdk
                  OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
  # The name with no version stays correct after an Xcode update.
  get_filename_component(_sally_sdk_dir "${_sally_sdk}" DIRECTORY)
  if(EXISTS "${_sally_sdk_dir}/MacOSX.sdk")
    set(_sally_sdk "${_sally_sdk_dir}/MacOSX.sdk")
  endif()
  set(SALLY_MACOS_SDK "${_sally_sdk}" CACHE PATH "Apple macOS SDK folder")
  if(NOT EXISTS "${SALLY_MACOS_SDK}/System/Library/Frameworks")
    message(FATAL_ERROR "no Apple macOS SDK: install Xcode or run xcode-select --install")
  endif()
else()
  return()
endif()

set(SALLY_SDL3_DIR "${_sally_sdl3_default}" CACHE PATH "SDL3 static build folder")
set(SALLY_SDL3_OTHER_DIR "${_sally_sdl3_other}" CACHE STRING "SDL3 static build folder of the other OS (FR-04)")
set(SALLY_SDL3_SRC "${PROJECT_SOURCE_DIR}/third_party/cache/SDL3-3.4.22" CACHE PATH "SDL3 source folder")

# The tool also has the shared platform layer, for `sallyport play` (FR-45).
add_executable(sallyport sallyport.c batch.c batch_tc13.c sp_path.c sp_sha256.c capdb.c keys.c android.c ${PROJECT_SOURCE_DIR}/runtime/sp_xex.c ${PROJECT_SOURCE_DIR}/runtime/sp_sio.c
  ${PROJECT_SOURCE_DIR}/runtime/sp_input.c ${PROJECT_SOURCE_DIR}/platform/sp_sdl.c
  ${PROJECT_SOURCE_DIR}/platform/sp_audio.c ${PROJECT_SOURCE_DIR}/platform/sp_touch.c)
target_include_directories(sallyport PRIVATE ${PROJECT_SOURCE_DIR}/runtime ${PROJECT_SOURCE_DIR}/platform
  ${SALLY_SDL3_SRC}/include)
target_link_libraries(sallyport PRIVATE sally sally_interp sally_media ${SALLY_SDL3_DIR}/libSDL3.a)
if(WIN32)
  target_link_libraries(sallyport PRIVATE setupapi winmm imm32 version ole32 oleaut32 gdi32 user32 shell32
    uuid advapi32 cfgmgr32)
elseif(APPLE)
  # The frameworks of libSDL3.a, as in mac_libs of sallyport.c.
  target_link_options(sallyport PRIVATE "-F${SALLY_MACOS_SDK}/System/Library/Frameworks" "-L${SALLY_MACOS_SDK}/usr/lib")
  foreach(_fw CoreMedia CoreVideo Cocoa UniformTypeIdentifiers IOKit ForceFeedback Carbon CoreAudio AudioToolbox
          AVFoundation Foundation GameController Metal QuartzCore CoreHaptics)
    target_link_libraries(sallyport PRIVATE "-framework ${_fw}")
  endforeach()
  target_link_libraries(sallyport PRIVATE objc)
  target_compile_definitions(sallyport PRIVATE "SP_MACOS_SDK=\"${SALLY_MACOS_SDK}\"")
else()
  target_link_libraries(sallyport PRIVATE m pthread dl)
endif()
target_compile_options(sallyport PRIVATE ${SALLY_WARNINGS})
# The Android versionCode must be an integer that increases: 0.4.1 gives 401.
math(EXPR SP_VERSION_CODE "${PROJECT_VERSION_MAJOR} * 10000 + ${PROJECT_VERSION_MINOR} * 100 + ${PROJECT_VERSION_PATCH}")
target_compile_definitions(sallyport PRIVATE
  "SP_ZIG_EXE=\"${ZIG_EXE}\""
  "SP_SRC_DIR=\"${PROJECT_SOURCE_DIR}\""
  "SP_LIBSALLY=\"$<TARGET_FILE:sally>\""
  "SP_SDL3_LIB=\"${SALLY_SDL3_DIR}/libSDL3.a\""
  "SP_SDL3_LIB_OTHER=\"${SALLY_SDL3_OTHER_DIR}/libSDL3.a\""
  "SP_SDL3_INC=\"${SALLY_SDL3_SRC}/include\""
  "SP_SALLY_VERSION=\"${PROJECT_VERSION}\""
  "SP_SALLY_VERSION_CODE=${SP_VERSION_CODE}")

# A1 (decision 22): the Android target. The paths come from SALLY_ANDROID_SDK
# at configure time; the newest NDK in <sdk>/ndk is used. With no SDK, the tool
# builds and --target android gives a clear error (tool/android.c).
# SALLY_ANDROID_SDK: give it on the configure line if cmake does not receive
# ANDROID_HOME (the msys cmake of this Windows computer does not).
set(SALLY_ANDROID_SDK "$ENV{ANDROID_HOME}" CACHE STRING "Android SDK folder (A1); empty: no Android target")
set(_sally_android_sdk "${SALLY_ANDROID_SDK}")
if(_sally_android_sdk)
  # Not file(TO_CMAKE_PATH): the msys cmake reads the ':' of C:/ as a list separator.
  string(REPLACE "\\" "/" _sally_android_sdk "${_sally_android_sdk}")
endif()
if(_sally_android_sdk AND EXISTS "${_sally_android_sdk}/platforms/android-34/android.jar"
   AND EXISTS "${_sally_android_sdk}/build-tools/34.0.0")
  # SALLY_ANDROID_NDK: empty means the newest folder in <sdk>/ndk. Give it
  # on the configure line for the msys cmake, which cannot search a C:/ path.
  set(SALLY_ANDROID_NDK "" CACHE STRING "Android NDK folder (A1); empty: the newest in <sdk>/ndk")
  if(SALLY_ANDROID_NDK)
    set(_sally_ndks "${SALLY_ANDROID_NDK}")
  else()
    file(GLOB _sally_ndks LIST_DIRECTORIES true "${_sally_android_sdk}/ndk/*")
    list(SORT _sally_ndks COMPARE NATURAL)
  endif()
  list(LENGTH _sally_ndks _sally_ndk_count)
  if(_sally_ndk_count GREATER 0)
    list(GET _sally_ndks -1 _sally_ndk)
    string(REPLACE "\\" "/" _sally_ndk "${_sally_ndk}")
    message(STATUS "SallyPort Android target: SDK ${_sally_android_sdk}, NDK ${_sally_ndk}")
    target_compile_definitions(sallyport PRIVATE
      "SP_ANDROID_SDK=\"${_sally_android_sdk}\""
      "SP_ANDROID_NDK=\"${_sally_ndk}\""
      "SP_ANDROID_BUILD_TOOLS=\"34.0.0\""
      "SP_ANDROID_PLATFORM=\"android-34\"")
  endif()
endif()

# v0.3 P3: the capture database format.
add_executable(test_capdb ${PROJECT_SOURCE_DIR}/tests/test_capdb.c capdb.c)
target_include_directories(test_capdb PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(test_capdb PRIVATE ${SALLY_WARNINGS})
add_test(NAME capdb COMMAND test_capdb ${CMAKE_CURRENT_BINARY_DIR})

# FR-59: keyboard use and the key presses of the capture.
add_executable(test_keys ${PROJECT_SOURCE_DIR}/tests/test_keys.c keys.c ${PROJECT_SOURCE_DIR}/runtime/sp_input.c)
target_include_directories(test_keys PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${PROJECT_SOURCE_DIR}/runtime)
target_link_libraries(test_keys PRIVATE sally sally_media)
target_compile_options(test_keys PRIVATE ${SALLY_WARNINGS})
add_test(NAME keys COMMAND test_keys ${CMAKE_CURRENT_BINARY_DIR})

# A1: the warning for a classes.dex that is older than the Java source.
add_executable(test_android_dex ${PROJECT_SOURCE_DIR}/tests/test_android_dex.c android.c)
target_include_directories(test_android_dex PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(test_android_dex PRIVATE ${SALLY_WARNINGS})
add_test(NAME android_dex COMMAND test_android_dex ${CMAKE_CURRENT_BINARY_DIR})

# sallyport --version prints the version of project() (CMakeLists.txt).
add_test(NAME tool_version COMMAND sallyport --version)
string(REPLACE "." "[.]" SP_VERSION_RE "${PROJECT_VERSION}")
set_tests_properties(tool_version PROPERTIES PASS_REGULAR_EXPRESSION "^sallyport ${SP_VERSION_RE}\r?\n$")

# v0.4: the TC-13 fields of the batch status rows (the port JSON report parser).
add_executable(test_batch_tc13 ${PROJECT_SOURCE_DIR}/tests/test_batch_tc13.c batch_tc13.c)
target_include_directories(test_batch_tc13 PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(test_batch_tc13 PRIVATE ${SALLY_WARNINGS})
add_test(NAME batch_tc13 COMMAND test_batch_tc13 ${CMAKE_CURRENT_BINARY_DIR})

# The port tool makes the folder of --out (tool/sp_path.c).
add_executable(test_sp_path ${PROJECT_SOURCE_DIR}/tests/test_sp_path.c sp_path.c)
target_include_directories(test_sp_path PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_options(test_sp_path PRIVATE ${SALLY_WARNINGS})
add_test(NAME sp_path COMMAND test_sp_path ${CMAKE_CURRENT_BINARY_DIR})

# v0.3 P8: the batch mode with synthetic images (no port, no corpus file).
if(Python3_Interpreter_FOUND)
  add_test(NAME batch_small
           COMMAND ${Python3_EXECUTABLE} -I ${PROJECT_SOURCE_DIR}/tests/test_batch.py $<TARGET_FILE:sallyport>)
endif()
