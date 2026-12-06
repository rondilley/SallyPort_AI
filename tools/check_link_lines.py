#!/usr/bin/env python3
"""check_link_lines.py - link-line check (SallyPort, REQUIREMENTS OPR-05, OPR-06, AR-06, AR-07).

Reads the link commands that CMake writes for each target in
<build>/**/CMakeFiles/<target>.dir/: link.txt (Unix and MinGW Makefiles), or
build.make (NMake Makefiles), and the response files (*.rsp) that they use.
Fails (exit 1) if:
  - a target outside harness/ links libatari800 or a different GPL library (OPR-05);
  - the hardware library, the runtime or an output links the 6502 interpreter
    (cpu_interp, libsally_interp) (OPR-06, AR-07).

Usage: check_link_lines.py BUILD_DIR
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


def check(build_dir):
    problems = []
    count = 0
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
    if len(argv) != 1 or not os.path.isdir(argv[0]):
        print("usage: check_link_lines.py BUILD_DIR", file=sys.stderr)
        return 2
    count, problems = check(argv[0])
    for target, rel, reason in problems:
        print("LINK FAIL: target %s (%s): %s" % (target, rel or ".", reason))
    print("link lines: %d targets checked, %d problems" % (count, len(problems)))
    if count == 0:
        print("LINK FAIL: no link commands found; use a Makefiles generator", file=sys.stderr)
        return 1
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
