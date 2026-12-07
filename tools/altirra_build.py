#!/usr/bin/env python3
"""altirra_build.py - builds the Altirra 4.40 test oracle with the SallyPort
oracle command (harness/altirra/sp_hook.inc). Windows only: Altirra builds
only with Visual Studio.

Steps:
1. tools/fetch_pinned.py gets altirra_src and mads (SHA-256 from
   third_party/manifest.toml).
2. 7-Zip extracts the source into third_party/cache/altirra-4.40-sp/ (a new
   folder each time).
3. The tool copies sp_hook.inc into the source tree and makes these exact
   edits. Each search text must occur one time, or the build stops:
   - debuggerautotest.cpp: include sp_hook.inc and register .sp_run.
   - pokey.cpp: RANDOM read and SKCTL write log when SP_RND_LOG is set.
   - gtia.cpp: a raw frame callback forces a frame buffer (no dropped frames).
   - Kernel sources (*.s): "pea #x" becomes "pea x" (the same bytes; MADS
     2.1.9 does not accept the "#" form for the 65C816).
4. It writes localconfig/active overrides: the platform toolset (v143 if
   installed, else the newest installed one) and the MADS path.
5. MSBuild builds Altirra.sln, Release x64.

The result is GPL (Altirra) and stays in third_party/cache/, which git
ignores. Nothing from it links into SallyPort or an output.

Usage: altirra_build.py [--vs DIR]
Prints the paths of Altirra64.exe and of the assembled AltirraOS 800 kernel.
"""
import argparse
import glob
import os
import re
import shutil
import subprocess
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
CACHE = os.path.join(ROOT, "third_party", "cache")
DEST = os.path.join(CACHE, "altirra-4.40-sp")
HOOK = os.path.join(ROOT, "harness", "altirra", "sp_hook.inc")

POKEY_LOG = (
    "#include <at/ataudio/pokeysavestate.h>\n"
    "\n"
    "// SallyPort harness: RANDOM and SKCTL log, on when SP_RND_LOG is set.\n"
    "static FILE *SPRndLog() {\n"
    "\tstatic FILE *f = nullptr;\n"
    "\tstatic bool tried = false;\n"
    "\tif (!tried) {\n"
    "\t\ttried = true;\n"
    "\t\tif (const char *p = getenv(\"SP_RND_LOG\"))\n"
    "\t\t\tf = fopen(p, \"w\");\n"
    "\t}\n"
    "\treturn f;\n"
    "}\n"
)

# (file, search text, replacement). Texts use "\n"; the file keeps its own
# line ends.
EDITS = [
    ("src/Altirra/source/debuggerautotest.cpp",
     "void ATDebuggerInitAutotestCommands() {\n",
     "#include \"sp_hook.inc\"\n\nvoid ATDebuggerInitAutotestCommands() {\n"),
    ("src/Altirra/source/debuggerautotest.cpp",
     "\tstatic constexpr ATDebuggerCmdDef kCommands[]={\n",
     "\tstatic constexpr ATDebuggerCmdDef kCommands[]={\n\t\t{ \".sp_run\",\t\t\t\t\t\tATDebuggerCmdSPRun },\n"),
    ("src/ATAudio/source/pokey.cpp",
     "#include <at/ataudio/pokeysavestate.h>\n",
     POKEY_LOG),
    ("src/ATAudio/source/pokey.cpp",
     "\t\t\t\t\tif (offset > 10)\n\t\t\t\t\t\treturn 0xFF;\n",
     "\t\t\t\t\tif (offset > 10) {\n"
     "\t\t\t\t\t\tif (FILE *lf = SPRndLog())\n"
     "\t\t\t\t\t\t\tfprintf(lf, \"R %llu FF\\n\", (unsigned long long)mpScheduler->GetTick64());\n"
     "\t\t\t\t\t\treturn 0xFF;\n"
     "\t\t\t\t\t}\n"),
    ("src/ATAudio/source/pokey.cpp",
     "\t\t\t\treturn ~v | forceMask;\n",
     "\t\t\t\tif (FILE *lf = SPRndLog())\n"
     "\t\t\t\t\tfprintf(lf, \"R %llu %02X\\n\", (unsigned long long)mpScheduler->GetTick64(), (uint8)(~v | forceMask));\n"
     "\t\t\t\treturn ~v | forceMask;\n"),
    ("src/ATAudio/source/pokey.cpp",
     "\t\tcase 0x0F:\n\t\t\tif (value != mSKCTL) {\n",
     "\t\tcase 0x0F:\n"
     "\t\t\tif (FILE *lf = SPRndLog())\n"
     "\t\t\t\tfprintf(lf, \"W %llu %02X\\n\", (unsigned long long)mpScheduler->GetTick64(), value);\n"
     "\t\t\tif (value != mSKCTL) {\n"),
    ("src/Altirra/source/gtia.cpp",
     "\tconst bool alwaysNeedFrame = !mVideoTaps.IsEmpty();\n",
     "\tconst bool alwaysNeedFrame = !mVideoTaps.IsEmpty() || !mRawFrameCallbacks.IsEmpty();\n"),
]

PEA_RE = re.compile(r"(?m)^(\s*pea\s+)#")

PROPS = """<?xml version="1.0" encoding="utf-8"?>
<Project DefaultTargets="Build" ToolsVersion="4.0" xmlns="http://schemas.microsoft.com/developer/msbuild/2003">
  <PropertyGroup%s>
%s
  </PropertyGroup>
</Project>
"""


def fail(msg):
    print("altirra_build: " + msg, file=sys.stderr)
    sys.exit(1)


def fetch(name):
    p = subprocess.run([sys.executable, "-I", os.path.join(HERE, "fetch_pinned.py"), name],
                       stdout=subprocess.PIPE, text=True)
    if p.returncode != 0:
        fail("fetch_pinned.py %s failed" % name)
    return p.stdout.strip().splitlines()[-1]


def find_7z():
    for c in [shutil.which("7z"), shutil.which("7za"), r"C:\Program Files\7-Zip\7z.exe"]:
        if c and os.path.isfile(c):
            return c
    fail("7-Zip (7z.exe) not found")


def find_vs(given):
    if given:
        return given
    vswhere = r"C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
    if not os.path.isfile(vswhere):
        fail("vswhere.exe not found; give --vs")
    p = subprocess.run([vswhere, "-latest", "-property", "installationPath"], stdout=subprocess.PIPE, text=True)
    path = p.stdout.strip()
    if not path:
        fail("no Visual Studio installation found")
    return path


def pick_toolset(vs):
    found = set()
    for d in glob.glob(os.path.join(vs, "MSBuild", "Microsoft", "VC", "*", "Platforms", "x64", "PlatformToolsets", "v*")):
        name = os.path.basename(d)
        if re.fullmatch(r"v\d+", name):
            found.add(name)
    if not found:
        fail("no platform toolset found in " + vs)
    return "v143" if "v143" in found else max(found, key=lambda s: int(s[1:]))


def edit(path, old, new):
    with open(path, "rb") as f:
        raw = f.read()
    crlf = b"\r\n" in raw
    text = raw.decode("latin-1").replace("\r\n", "\n")
    if text.count(old) != 1:
        fail("search text not found one time in %s: %r" % (path, old[:60]))
    text = text.replace(old, new)
    if crlf:
        text = text.replace("\n", "\r\n")
    with open(path, "wb") as f:
        f.write(text.encode("latin-1"))


def main(argv):
    ap = argparse.ArgumentParser()
    ap.add_argument("--vs", help="Visual Studio installation folder (default: vswhere -latest)")
    a = ap.parse_args(argv)
    if os.name != "nt":
        fail("Windows only")

    archive = fetch("altirra_src")
    mads = fetch("mads")
    vs = find_vs(a.vs)
    toolset = pick_toolset(vs)
    vcvars = os.path.join(vs, "VC", "Auxiliary", "Build", "vcvars64.bat")
    if not os.path.isfile(vcvars):
        fail("vcvars64.bat not found in " + vs)

    if os.path.isdir(DEST):
        shutil.rmtree(DEST)
    os.makedirs(DEST)
    p = subprocess.run([find_7z(), "x", "-y", "-o" + DEST, archive], stdout=subprocess.DEVNULL)
    if p.returncode != 0:
        fail("7-Zip extract failed")

    shutil.copyfile(HOOK, os.path.join(DEST, "src", "Altirra", "source", "sp_hook.inc"))
    for rel, old, new in EDITS:
        edit(os.path.join(DEST, rel), old, new)
    pea_lines = 0
    for folder, _, names in os.walk(os.path.join(DEST, "src", "Kernel")):
        for name in names:
            if not name.endswith(".s"):
                continue
            path = os.path.join(folder, name)
            with open(path, "rb") as f:
                raw = f.read().decode("latin-1")
            new, n = PEA_RE.subn(r"\1", raw)
            if n:
                pea_lines += n
                with open(path, "wb") as f:
                    f.write(new.encode("latin-1"))
    if pea_lines == 0:
        fail("no 'pea #' line in the Kernel sources")

    active = os.path.join(DEST, "localconfig", "active")
    os.makedirs(active, exist_ok=True)
    with open(os.path.join(active, "PlatformSetup.local.props"), "w") as f:
        f.write(PROPS % ("", "    <PlatformToolset>%s</PlatformToolset>" % toolset))
    with open(os.path.join(active, "Altirra.local.props"), "w") as f:
        f.write(PROPS % (' Label="UserMacros"', "    <ATMadsPath>%s</ATMadsPath>" % mads))

    # MSBuild 18 does not accept a solution-folder target (/t:folder\project),
    # so the build is the full solution.
    script = os.path.join(DEST, "sp_build.cmd")
    with open(script, "w") as f:
        f.write('@echo off\r\ncall "%s" >nul\r\ncd /d "%s"\r\n'
                'msbuild Altirra.sln /p:Configuration=Release /p:Platform=x64 /m /nologo /v:minimal\r\n'
                'exit /b %%ERRORLEVEL%%\r\n' % (vcvars, os.path.join(DEST, "src")))
    print("building Altirra (toolset %s), this takes a few minutes" % toolset)
    p = subprocess.run(["cmd", "/c", script])
    exe = os.path.join(DEST, "out", "ReleaseAMD64", "Altirra64.exe")
    kernel = os.path.join(DEST, "out", "Release", "kernel.rom")
    if p.returncode != 0 or not os.path.isfile(exe) or not os.path.isfile(kernel):
        fail("MSBuild failed")
    print("altirra " + exe)
    print("kernel " + kernel)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
