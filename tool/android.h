/*
 * android.h - the Android target of the port tool (FR-07, decision 22).
 *
 * The tool builds the generated C with the NDK compiler two times:
 *   - libmain.so: the game with SDL3, for the APK (arm64-v8a, or armeabi-v7a
 *     with --abi, decision 29; API 26);
 *   - verify: a headless program (SP_HEADLESS) for the device check TC-33.
 * Then it makes the APK with aapt2, aapt, zipalign and apksigner. The
 * parts that do not change from game to game (SDL3 for Android, the Java
 * classes, the signing key) come from tools/build_android_deps.py.
 */
#ifndef SP_ANDROID_H
#define SP_ANDROID_H

#include <stddef.h>
#include <stdint.h>

/* Selects the ABI ("arm64-v8a" or "armeabi-v7a"; NULL: arm64-v8a) and the
 * device (adb serial number; NULL: the one USB device). Call it before the
 * other functions. Returns 0, or -1 with the cause in why. */
int sp_android_select(const char *abi, const char *serial, char *why, size_t cap);

/* The selected ABI. */
const char *sp_android_abi(void);

/* 0 if the tool can build for Android, or -1 with the cause in why. */
int sp_android_check(char *why, size_t cap);

/* 1 if the file java has a later modification time than the file dex: the
 * classes.dex of tools/build_android_deps.py does not have the change of the
 * Java source. 0 if not, or if a file is not there. */
int sp_android_dex_stale(const char *dex, const char *java);

/* Builds <work>/android/verify and out_apk from gen_c. label is the app
 * name: letters, digits, '-' and '_' only (from the output file name, never
 * from the image). touch_keyboard: 1 gives the game the Atari keyboard on the
 * screen (FR-58). Returns 0 or -1. */
int sp_android_build(const char *gen_c, const char *work, const char *out_apk, const char *image_sha,
                     const char *label, int touch_keyboard);

/* Copies <work>/android/verify to the device with adb (TC-33). Returns 0 or
 * -1 with the cause in why. */
int sp_android_device_prepare(const char *work, const char *image_sha, char *why, size_t cap);

/* One --verify run on the device. rec_path and resume_path can be NULL.
 * Returns 0 with the hashes, 3 for missed code (the line in msg), or -1
 * with the cause in msg. */
int sp_android_device_verify(const char *image_sha, const char *rec_path, const char *resume_path,
                             unsigned long frames, uint64_t *all, uint64_t *audio, char *msg, size_t cap);

#endif
