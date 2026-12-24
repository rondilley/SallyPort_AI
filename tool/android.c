/*
 * android.c - the Android target of the port tool (FR-07, decision 22).
 * See android.h.
 *
 * Paths of the SDK and the NDK come from the build (tool/CMakeLists.txt,
 * from ANDROID_HOME). No string from an image goes into a path, a command
 * or the manifest (invariant 6): the package ID is made from the image
 * SHA-256 (hex digits) and the label from the output file name, which the
 * tool limits to letters, digits, '-' and '_'.
 */
#ifndef _WIN32
#define _XOPEN_SOURCE 700
#endif
#include "android.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/types.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define SP_POPEN _popen
#define SP_PCLOSE _pclose
#define EXE ".exe"
#define BAT ".bat"
#define NDK_HOST "windows-x86_64"
#else
#define SP_POPEN popen
#define SP_PCLOSE pclose
#define EXE ""
#define BAT ""
#ifdef __APPLE__
#define NDK_HOST "darwin-x86_64" /* also on arm64: the NDK has universal files there */
#else
#define NDK_HOST "linux-x86_64"
#endif
#endif

#define CAP 1024u
#define API "26"
#define TARGET_API "34"
#define DEVICE_DIR "/data/local/tmp/sallyport"

/* The ABIs (decision 22, decision 29). sdl3: the folder in build/android. */
static const struct abi_def {
    const char *name, *triple, *sdl3;
} abis[] = {{"arm64-v8a", "aarch64-linux-android", "sdl3"},
            {"armeabi-v7a", "armv7a-linux-androideabi", "sdl3-armeabi-v7a"}};
static const struct abi_def *abi_sel = &abis[0];
static char adb_device[80] = "-d"; /* the adb option that selects the device */

int sp_android_select(const char *abi, const char *serial, char *why, size_t cap)
{
    size_t i;
    if (abi != NULL) {
        for (i = 0; i < sizeof abis / sizeof abis[0]; i++)
            if (strcmp(abi, abis[i].name) == 0)
                break;
        if (i == sizeof abis / sizeof abis[0]) {
            snprintf(why, cap, "--abi must be arm64-v8a or armeabi-v7a");
            return -1;
        }
        abi_sel = &abis[i];
    }
    if (serial != NULL) {
        /* The serial goes into a command line: only safe characters. */
        size_t n = strspn(serial, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789._:-");
        if (n == 0 || n > 64 || serial[n] != 0 || serial[0] == '-') {
            snprintf(why, cap, "--serial is not an adb serial number");
            return -1;
        }
        snprintf(adb_device, sizeof adb_device, "-s %s", serial);
    }
    return 0;
}

const char *sp_android_abi(void)
{
    return abi_sel->name;
}

int sp_android_check(char *why, size_t cap)
{
#if !defined(SP_ANDROID_SDK) || !defined(SP_ANDROID_NDK)
    snprintf(why, cap, "the tool was built with no Android SDK and NDK (set ANDROID_HOME and build the tool again)");
    return -1;
#else
    FILE *f;
    char lib[CAP];
    snprintf(lib, sizeof lib, "%s/build/android/%s/libSDL3.a", SP_SRC_DIR, abi_sel->sdl3);
    f = fopen(lib, "rb");
    if (f == NULL) {
        snprintf(why, cap, "build/android is not complete: run python tools/build_android_deps.py");
        return -1;
    }
    fclose(f);
    (void)why;
    (void)cap;
    return 0;
#endif
}

int sp_android_dex_stale(const char *dex, const char *java)
{
#ifdef _WIN32
    struct _stat64 d, j;
    if (_stat64(dex, &d) != 0 || _stat64(java, &j) != 0)
        return 0;
#else
    struct stat d, j;
    if (stat(dex, &d) != 0 || stat(java, &j) != 0)
        return 0;
#endif
    return j.st_mtime > d.st_mtime ? 1 : 0;
}

#if defined(SP_ANDROID_SDK) && defined(SP_ANDROID_NDK)

/* The libsally sources (CMakeLists.txt, target sally). The interpreter
 * (cpu_interp.c) is never in this list (AR-07, OPR-06). */
static const char *const core_src[] = {"sally_version.c", "bus.c", "pia.c",     "antic.c", "gtia.c",
                                       "reglog.c",        "pokey.c", "machine.c", "state.c", NULL};
static const char *const runtime_src[] = {"/runtime/sp_runtime.c", "/runtime/sp_xex.c", "/runtime/sp_sio.c",
                                          "/media/atr.c",          "/media/report.c",   "/media/rec.c",
                                          "/runtime/sp_input.c",   NULL};
static const char *const platform_src[] = {"/platform/sp_sdl.c", "/platform/sp_audio.c", "/platform/sp_touch.c",
                                           NULL};

static void rsp_arg(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++)
        fputc(*s == '\\' ? '/' : *s, f);
    fputs("\"\n", f);
}

/* Runs a command line and copies its output to stdout, or into out (cap
 * bytes) if out is not NULL. On Windows, cmd.exe removes the first and the
 * last quote of the line, so the line gets one more pair. */
static int run(const char *line, char *out, size_t cap)
{
    char buf[4 * CAP + 8], text[512];
    FILE *p;
    size_t n = 0;
#ifdef _WIN32
    snprintf(buf, sizeof buf, "\"%s\"", line);
#else
    snprintf(buf, sizeof buf, "%s", line);
#endif
    fflush(stdout);
    p = SP_POPEN(buf, "r");
    if (p == NULL)
        return -1;
    if (out != NULL && cap > 0)
        out[0] = 0;
    while (fgets(text, sizeof text, p) != NULL) {
        if (out == NULL) {
            fputs(text, stdout);
        } else {
            size_t k = strlen(text);
            if (n + k < cap) {
                memcpy(out + n, text, k + 1);
                n += k;
            }
        }
    }
    return SP_PCLOSE(p);
}

static int make_dir(const char *path)
{
#ifdef _WIN32
    return _mkdir(path) == 0 || errno == EEXIST ? 0 : -1;
#else
    return mkdir(path, 0755) == 0 || errno == EEXIST ? 0 : -1;
#endif
}

static int copy_file(const char *from, const char *to)
{
    char buf[65536];
    size_t n;
    int rc = 0;
    FILE *a = fopen(from, "rb"), *b;
    if (a == NULL)
        return -1;
    b = fopen(to, "wb");
    if (b == NULL) {
        fclose(a);
        return -1;
    }
    while ((n = fread(buf, 1, sizeof buf, a)) > 0)
        if (fwrite(buf, 1, n, b) != n)
            rc = -1;
    fclose(a);
    if (fclose(b) != 0)
        rc = -1;
    return rc;
}

/* Writes the compiler response file and runs the NDK clang. */
static int ndk_compile(const char *gen_c, const char *rsp, const char *out, int headless, int touch_keyboard)
{
    FILE *f = fopen(rsp, "w");
    char line[3 * CAP];
    unsigned i;
    int rc;
    if (f == NULL)
        return -1;
    fprintf(f, "--target=%s" API "\n-O2\n-std=c17\n", abi_sel->triple);
    fprintf(f, "-DSALLY_VERSION_STRING=\\\"%s\\\"\n", SP_SALLY_VERSION);
    rsp_arg(f, "-I" SP_SRC_DIR "/core");
    rsp_arg(f, "-I" SP_SRC_DIR "/runtime");
    rsp_arg(f, "-I" SP_SRC_DIR "/media");
    rsp_arg(f, "-I" SP_SRC_DIR "/platform");
    rsp_arg(f, gen_c);
    for (i = 0; runtime_src[i]; i++) {
        snprintf(line, sizeof line, "%s%s", SP_SRC_DIR, runtime_src[i]);
        rsp_arg(f, line);
    }
    for (i = 0; core_src[i]; i++) {
        snprintf(line, sizeof line, "%s/core/%s", SP_SRC_DIR, core_src[i]);
        rsp_arg(f, line);
    }
    if (headless) {
        fputs("-DSP_HEADLESS\n-fPIE\n-pie\n", f);
    } else {
        if (touch_keyboard)
            fputs("-DSP_TOUCH_KEYBOARD=1\n", f);
        rsp_arg(f, "-I" SP_SDL3_INC);
        for (i = 0; platform_src[i]; i++) {
            snprintf(line, sizeof line, "%s%s", SP_SRC_DIR, platform_src[i]);
            rsp_arg(f, line);
        }
        fputs("-fPIC\n-shared\n-Wl,-soname,libmain.so\n-Wl,--whole-archive\n", f);
        snprintf(line, sizeof line, "%s/build/android/%s/libSDL3.a", SP_SRC_DIR, abi_sel->sdl3);
        rsp_arg(f, line);
        fputs("-Wl,--no-whole-archive\n-lOpenSLES\n-ldl\n-llog\n-landroid\n-lGLESv1_CM\n-lGLESv2\n", f);
        /* SDL3 has C++ code (hidapi for game controllers): the static C++
         * runtime. --no-undefined: a missing symbol stops the build here, not
         * at the dlopen on the device (lesson of 2026-12-13). */
        fputs("-lc++_static\n-lc++abi\n-Wl,--no-undefined\n", f);
    }
    fputs("-lm\n-Wl,-z,max-page-size=16384\n-s\n-o\n", f);
    rsp_arg(f, out);
    fclose(f);
    snprintf(line, sizeof line, "\"%s/toolchains/llvm/prebuilt/" NDK_HOST "/bin/clang" EXE "\" @\"%s\"", SP_ANDROID_NDK,
             rsp);
    printf("compiling %s with the NDK compiler\n", headless ? "the device verify program" : "libmain.so");
    rc = run(line, NULL, 0);
    if (rc != 0)
        fprintf(stderr, "sallyport: the NDK compiler failed (%d)\n", rc);
    return rc == 0 ? 0 : -1;
}

static int write_manifest(const char *path, const char *image_sha, const char *label)
{
    char pkg[16], lab[64];
    size_t i, n = 0;
    FILE *f;
    for (i = 0; i < 12; i++) {
        char ch = image_sha[i];
        if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f')))
            return -1;
        pkg[i] = ch;
    }
    pkg[12] = 0;
    for (i = 0; label[i] && n + 1 < sizeof lab; i++) {
        char ch = label[i];
        if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '-')
            lab[n++] = ch;
        else if (ch == '_')
            lab[n++] = ' ';
    }
    lab[n] = 0;
    if (n == 0)
        snprintf(lab, sizeof lab, "SallyPort game");
    f = fopen(path, "w");
    if (f == NULL)
        return -1;
    fprintf(f,
            "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
            "<manifest xmlns:android=\"http://schemas.android.com/apk/res/android\"\n"
            "    package=\"org.sallyport.g%s\" android:versionCode=\"%d\" android:versionName=\"%s\">\n"
            "  <uses-feature android:glEsVersion=\"0x00020000\" />\n"
            "  <uses-feature android:name=\"android.hardware.touchscreen\" android:required=\"false\" />\n"
            "  <uses-feature android:name=\"android.hardware.gamepad\" android:required=\"false\" />\n"
            "  <uses-feature android:name=\"android.software.leanback\" android:required=\"false\" />\n"
            "  <application android:label=\"%s\" android:hasCode=\"true\" android:extractNativeLibs=\"true\"\n"
            "      android:allowBackup=\"false\" android:hardwareAccelerated=\"true\"\n"
            "      android:theme=\"@android:style/Theme.Black.NoTitleBar.Fullscreen\">\n"
            "    <activity android:name=\"org.sallyport.app.SallyActivity\" android:exported=\"true\"\n"
            "        android:screenOrientation=\"sensorLandscape\" android:launchMode=\"singleInstance\"\n"
            "        android:alwaysRetainTaskState=\"true\" android:preferMinimalPostProcessing=\"true\"\n"
            "        android:configChanges=\"layoutDirection|locale|orientation|uiMode|screenLayout|screenSize|"
            "smallestScreenSize|keyboard|keyboardHidden|navigation\">\n"
            "      <intent-filter>\n"
            "        <action android:name=\"android.intent.action.MAIN\" />\n"
            "        <category android:name=\"android.intent.category.LAUNCHER\" />\n"
            "        <category android:name=\"android.intent.category.LEANBACK_LAUNCHER\" />\n"
            "      </intent-filter>\n"
            "    </activity>\n"
            "  </application>\n"
            "</manifest>\n",
            pkg, (int)SP_SALLY_VERSION_CODE, SP_SALLY_VERSION, lab);
    return fclose(f) == 0 ? 0 : -1;
}

int sp_android_build(const char *gen_c, const char *work, const char *out_apk, const char *image_sha,
                     const char *label, int touch_keyboard)
{
    char dir[CAP], apkdir[CAP + 16], libdir[CAP + 64], path[CAP + 64], rsp[CAP + 64], line[4 * CAP];
    char base[CAP + 64], aligned[CAP + 64];
    snprintf(dir, sizeof dir, "%s/android", work);
    snprintf(apkdir, sizeof apkdir, "%s/apk", dir);
    if (make_dir(dir) || make_dir(apkdir)) {
        fprintf(stderr, "sallyport: cannot make %s\n", apkdir);
        return -1;
    }
    snprintf(libdir, sizeof libdir, "%s/lib", apkdir);
    make_dir(libdir);
    snprintf(libdir, sizeof libdir, "%s/lib/%s", apkdir, abi_sel->name);
    if (make_dir(libdir)) {
        fprintf(stderr, "sallyport: cannot make %s\n", libdir);
        return -1;
    }

    snprintf(rsp, sizeof rsp, "%s/verify.rsp", dir);
    snprintf(path, sizeof path, "%s/verify", dir);
    if (ndk_compile(gen_c, rsp, path, 1, 0))
        return -1;
    snprintf(rsp, sizeof rsp, "%s/libmain.rsp", dir);
    snprintf(path, sizeof path, "%s/libmain.so", libdir);
    if (ndk_compile(gen_c, rsp, path, 0, touch_keyboard))
        return -1;

    snprintf(path, sizeof path, "%s/AndroidManifest.xml", dir);
    if (write_manifest(path, image_sha, label)) {
        fprintf(stderr, "sallyport: cannot write the manifest\n");
        return -1;
    }
    snprintf(base, sizeof base, "%s/base.apk", dir);
    snprintf(aligned, sizeof aligned, "%s/aligned.apk", dir);
    remove(base);
    remove(aligned);
    printf("making the APK\n");
    snprintf(line, sizeof line,
             "\"%s/build-tools/" SP_ANDROID_BUILD_TOOLS "/aapt2" EXE "\" link -o \"%s\" --manifest \"%s\" -I "
             "\"%s/platforms/" SP_ANDROID_PLATFORM "/android.jar\" --min-sdk-version " API
             " --target-sdk-version " TARGET_API,
             SP_ANDROID_SDK, base, path, SP_ANDROID_SDK);
    if (run(line, NULL, 0) != 0) {
        fprintf(stderr, "sallyport: aapt2 link failed\n");
        return -1;
    }
    snprintf(path, sizeof path, "%s/classes.dex", apkdir);
    if (copy_file(SP_SRC_DIR "/build/android/classes.dex", path)) {
        fprintf(stderr, "sallyport: cannot copy classes.dex (run python tools/build_android_deps.py)\n");
        return -1;
    }
#ifdef _WIN32
    snprintf(line, sizeof line, "cd /d \"%s\" && \"%s/build-tools/" SP_ANDROID_BUILD_TOOLS "/aapt" EXE
             "\" add \"%s\" classes.dex lib/%s/libmain.so",
             apkdir, SP_ANDROID_SDK, base, abi_sel->name);
#else
    snprintf(line, sizeof line, "cd \"%s\" && \"%s/build-tools/" SP_ANDROID_BUILD_TOOLS "/aapt" EXE
             "\" add \"%s\" classes.dex lib/%s/libmain.so",
             apkdir, SP_ANDROID_SDK, base, abi_sel->name);
#endif
    if (run(line, NULL, 0) != 0) {
        fprintf(stderr, "sallyport: aapt add failed\n");
        return -1;
    }
    snprintf(line, sizeof line, "\"%s/build-tools/" SP_ANDROID_BUILD_TOOLS "/zipalign" EXE "\" -f -p 4 \"%s\" \"%s\"",
             SP_ANDROID_SDK, base, aligned);
    if (run(line, NULL, 0) != 0) {
        fprintf(stderr, "sallyport: zipalign failed\n");
        return -1;
    }
    remove(out_apk);
    snprintf(line, sizeof line,
             "\"%s/build-tools/" SP_ANDROID_BUILD_TOOLS "/apksigner" BAT "\" sign --ks \"" SP_SRC_DIR
             "/build/android/debug.keystore\" --ks-pass pass:android --key-pass pass:android --ks-key-alias "
             "sallyport --out \"%s\" \"%s\"",
             SP_ANDROID_SDK, out_apk, aligned);
    if (run(line, NULL, 0) != 0) {
        fprintf(stderr, "sallyport: apksigner failed\n");
        return -1;
    }
    return 0;
}

static void adb_line(char *line, size_t cap, const char *args)
{
    snprintf(line, cap, "\"%s/platform-tools/adb" EXE "\" %s %s", SP_ANDROID_SDK, adb_device, args);
}

int sp_android_device_prepare(const char *work, const char *image_sha, char *why, size_t cap)
{
    char args[3 * CAP], line[4 * CAP], out[2048];
    snprintf(args, sizeof args, "shell mkdir -p " DEVICE_DIR "/%.12s", image_sha);
    adb_line(line, sizeof line, args);
    if (run(line, out, sizeof out) != 0) {
        snprintf(why, cap, "adb found no device (%.200s)", out);
        return -1;
    }
    snprintf(args, sizeof args, "push \"%s/android/verify\" " DEVICE_DIR "/%.12s/verify", work, image_sha);
    adb_line(line, sizeof line, args);
    if (run(line, out, sizeof out) != 0) {
        snprintf(why, cap, "adb push failed (%.200s)", out);
        return -1;
    }
    snprintf(args, sizeof args, "shell chmod 755 " DEVICE_DIR "/%.12s/verify", image_sha);
    adb_line(line, sizeof line, args);
    if (run(line, out, sizeof out) != 0) {
        snprintf(why, cap, "adb shell chmod failed");
        return -1;
    }
    return 0;
}

int sp_android_device_verify(const char *image_sha, const char *rec_path, const char *resume_path,
                             unsigned long frames, uint64_t *all, uint64_t *audio, char *msg, size_t cap)
{
    char args[3 * CAP], line[4 * CAP], out[4096], opt[128] = "";
    char *s;
    if (rec_path != NULL && rec_path[0]) {
        snprintf(args, sizeof args, "push \"%s\" " DEVICE_DIR "/%.12s/run.rec", rec_path, image_sha);
        adb_line(line, sizeof line, args);
        if (run(line, out, sizeof out) != 0) {
            snprintf(msg, cap, "adb push of the recording failed");
            return -1;
        }
        strcat(opt, " --rec run.rec");
    }
    if (resume_path != NULL && resume_path[0]) {
        snprintf(args, sizeof args, "push \"%s\" " DEVICE_DIR "/%.12s/run.sprep", resume_path, image_sha);
        adb_line(line, sizeof line, args);
        if (run(line, out, sizeof out) != 0) {
            snprintf(msg, cap, "adb push of the report failed");
            return -1;
        }
        strcat(opt, " --resume run.sprep");
    }
    snprintf(args, sizeof args, "shell \"cd " DEVICE_DIR "/%.12s && ./verify --verify --frames %lu%s\"", image_sha,
             frames, opt);
    adb_line(line, sizeof line, args);
    run(line, out, sizeof out);
    for (s = out; s && *s; s = strchr(s, '\n') ? strchr(s, '\n') + 1 : NULL) {
        unsigned long fr;
        unsigned long long a, au;
        if (sscanf(s, "frames %lu all_hash %llx audio_hash %llx", &fr, &a, &au) == 3) {
            *all = a;
            *audio = au;
            return 0;
        }
        if (strncmp(s, "missed code", 11) == 0) {
            size_t k = strcspn(s, "\r\n");
            snprintf(msg, cap, "%.*s", (int)(k < 150 ? k : 150), s);
            return 3;
        }
    }
    snprintf(msg, cap, "no result from the device (%.100s)", out);
    return -1;
}

#else /* no Android SDK in this build */

int sp_android_build(const char *gen_c, const char *work, const char *out_apk, const char *image_sha,
                     const char *label, int touch_keyboard)
{
    (void)gen_c;
    (void)work;
    (void)out_apk;
    (void)image_sha;
    (void)label;
    (void)touch_keyboard;
    return -1;
}

int sp_android_device_prepare(const char *work, const char *image_sha, char *why, size_t cap)
{
    (void)work;
    (void)image_sha;
    snprintf(why, cap, "no Android SDK in this build");
    return -1;
}

int sp_android_device_verify(const char *image_sha, const char *rec_path, const char *resume_path,
                             unsigned long frames, uint64_t *all, uint64_t *audio, char *msg, size_t cap)
{
    (void)image_sha;
    (void)rec_path;
    (void)resume_path;
    (void)frames;
    (void)all;
    (void)audio;
    snprintf(msg, cap, "no Android SDK in this build");
    return -1;
}

#endif
