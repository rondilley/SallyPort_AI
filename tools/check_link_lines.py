#!/usr/bin/env python3
"""check_link_lines.py - link-line check (SallyPort, REQUIREMENTS OPR-05, OPR-06, AR-06, AR-07).

Reads the link commands that CMake writes for each target in
<build>/**/CMakeFiles/<target>.dir/: link.txt (Unix and MinGW Makefiles), or
build.make (NMake Makefiles), and the response files (*.rsp) that they use.
It also reads the compiler response files of each port (<out>.work/link.rsp,
and <out>.work/android/libmain.rsp and verify.rsp, written by sallyport port) under BUILD_DIR, and each file given with
--port-rsp. A port response file is an output link line.
Fails (exit 1) if:
  - a target outside harness/ links libatari800 or a different GPL library (OPR-05);
  - the hardware library, the runtime or an output links the 6502 interpreter
    (cpu_interp, libsally_interp) (OPR-06, AR-07).

Usage: check_link_lines.py BUILD_DIR [--port-rsp FILE]...
"""
import os
import re
import sys

# GPL code that must not link outside the harness (AR-06). Altirra emulator
# sources are GPL; the AltirraOS and Altirra BASIC images are not, and their
# object names (altirraos_*, altirra_basic*) do not match these patterns.
GPL_PATTERNS = [
    re.compile(r"atari800", re.IGNORECASE),
    re.compile(r"[/\\]Altirra[/\\]source[/\\]", re.IGNORECASE),
]
INTERP_PATTERN = re.compile(r"cpu_interp|sally_interp", re.IGNORECASE)

# Targets that go into an output executable: the hardware library, the
# runtime, and each output (sp_out_*). They must not hold the interpreter.
OUTPUT_TARGETS = {"sally", "sally_runtime"}
OUTPUT_PREFIX = "sp_out_"


def find_link_files(build_dir):
    """Yield (target, directory relative to build_dir, [files with the link command])."""
    for dirpath, _dirs, names in os.walk(build_dir):
        base = os.path.basename(dirpath)
        if not base.endswith(".dir") or os.path.basename(os.path.dirname(dirpath)) != "CMakeFiles":
            continue
        if "link.txt" in names:
            files = ["link.txt"]
        elif "build.make" in names:
            files = ["build.make"]  # NMake Makefiles: no link.txt
        else:
            continue
        files += sorted(n for n in names if n.endswith(".rsp"))
        target = base[: -len(".dir")]
        rel = os.path.relpath(os.path.dirname(os.path.dirname(dirpath)), build_dir)
        yield target, rel.replace("\\", "/"), [os.path.join(dirpath, n) for n in files]


def in_harness(rel_dir):
    return rel_dir == "harness" or rel_dir.startswith("harness/")


def is_output(target):
    return target in OUTPUT_TARGETS or target.startswith(OUTPUT_PREFIX)


def find_port_rsp(build_dir):
    """Yield the response files of ports: link.rsp in a folder that ends with .work,
    link-linux.rsp and link-windows.rsp there (cross-target outputs, FR-04),
    and libmain.rsp and verify.rsp in its android/ folder (A1, tool/android.c)."""
    for dirpath, _dirs, names in os.walk(build_dir):
        if dirpath.endswith(".work"):
            for n in ("link.rsp", "link-linux.rsp", "link-windows.rsp"):
                if n in names:
                    yield os.path.join(dirpath, n)
        if os.path.basename(dirpath) == "android" and os.path.dirname(dirpath).endswith(".work"):
            for n in ("libmain.rsp", "verify.rsp"):
                if n in names:
                    yield os.path.join(dirpath, n)


def check_port_rsp(path):
    """Problems of one port link line (an output executable)."""
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        line = f.read()
    name = os.path.basename(os.path.dirname(path)) or path
    problems = []
    for pat in GPL_PATTERNS:
        if pat.search(line):
            problems.append((name, path, "GPL code on the link line (%s)" % pat.pattern))
            break
    if INTERP_PATTERN.search(line):
        problems.append((name, path, "6502 interpreter on an output link line"))
    return problems


def check(build_dir, port_rsp=()):
    problems = []
    count = 0
    for path in list(find_port_rsp(build_dir)) + list(port_rsp):
        count += 1
        problems += check_port_rsp(path)
    for target, rel, paths in find_link_files(build_dir):
        count += 1
        line = ""
        for path in paths:
            with open(path, "r", encoding="utf-8", errors="replace") as f:
                line += f.read() + "\n"
        if not in_harness(rel):
            for pat in GPL_PATTERNS:
                if pat.search(line):
                    problems.append((target, rel, "GPL code on the link line (%s)" % pat.pattern))
                    break
        if is_output(target) and INTERP_PATTERN.search(line):
            problems.append((target, rel, "6502 interpreter on an output link line"))
    return count, problems


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    port_rsp = []
    rest = []
    i = 0
    while i < len(argv):
        if argv[i] == "--port-rsp" and i + 1 < len(argv):
            port_rsp.append(argv[i + 1])
            i += 2
        else:
            rest.append(argv[i])
            i += 1
    if len(rest) != 1 or not os.path.isdir(rest[0]) or not all(os.path.isfile(p) for p in port_rsp):
        print("usage: check_link_lines.py BUILD_DIR [--port-rsp FILE]...", file=sys.stderr)
        return 2
    count, problems = check(rest[0], port_rsp)
    for target, rel, reason in problems:
        print("LINK FAIL: target %s (%s): %s" % (target, rel or ".", reason))
    print("link lines: %d targets checked, %d problems" % (count, len(problems)))
    if count == 0:
        print("LINK FAIL: no link commands found; use a Makefiles generator", file=sys.stderr)
        return 1
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
