# SallyPort

SallyPort is a porting tool for Atari 400/800/XL/XE games. You give it a game image that you own (cartridge, XEX, ATR disk, CAS tape or BASIC program). It builds one native executable for that game, for Windows 11 x86-64 or Linux x86-64.

The executable opens a resizable window and plays the game with its original logic and timing. The game's 6502 code becomes native x86-64 code. The executable has no emulator, no CPU interpreter and no ROM file.

The first name of the project was Recart. The owner changed the name to SallyPort on 2026-12-05 and moved the project to the folder `SallyPort_AI` on 2026-12-06.

## How it works

```mermaid
flowchart LR
    IMG[Game image] --> TOOL[sallyport port]
    REC[Input recordings and sallyport play] --> CAP
    TOOL --> CAP[Capture in the development emulator]
    CAP --> DB[Capture database]
    DB --> TR[Translator: 6502 blocks to C]
    TR --> BUILD[zig cc: compile and link]
    HW[libsally hardware library] --> BUILD
    OS[AltirraOS and Altirra BASIC] --> BUILD
    BUILD --> EXE[Native executable]
    EXE --> COSIM[Co-simulation check]
    EXE --> WIN[SDL3 window]
    EXE -. missed-code stop and snapshot .-> RES[sallyport port --resume-capture]
    RES --> CAP
```

The port tool runs the game in a development emulator (the hardware library plus a 6502 interpreter) and records each block of 6502 code that executes. The translator changes each captured block into a C function, and zig cc compiles the result. The development emulator stays in the port tool. It does not go into an executable.

Each executable contains these parts:

- The native translation (C compiled to x86-64) of all 6502 code that the port tool captured. There is no 6502 interpreter in the executable.
- A cycle-exact hardware library in C (`libsally`): the bus, the cycle counter, the memory map, ANTIC, GTIA, POKEY and PIA. The translated code increases the cycle counter through this library on each bus access, so the timing is the same as on the original machine.
- The unchanged game image, as data. The game can read its own bytes.
- AltirraOS and Altirra BASIC, which are free replacements for the Atari OS and BASIC ROMs. The tool translates their code with the same procedure, and their images are also data.
- An SDL3 platform layer for the window, input and audio.

If the executable gets to 6502 code that the port tool did not capture, it stops with a clear message. It writes a report with a machine snapshot to the user data folder. `sallyport port --resume-capture <report>` continues the capture from that snapshot and builds the executable again. Each port does a co-simulation check: the executable and the development emulator must give the same frame and memory hashes (`docs/ARCHITECTURE.md`).

The picture and the sound get better in stages. With enhancement off, the picture and the sound are the same as on the original machine. No stage changes the game logic or the timing.

| Stage | Picture | Sound |
|---|---|---|
| 1 (v0.2) | Scaling, aspect ratio, palettes, CRT shader | Band-limited output with no aliasing, POKEY mixer and output filter model |
| 2 | High-resolution layers (v1.x) | Stereo position for each POKEY channel, optional reverb (a v0.x after v0.2) |
| 3 (v1.x) | Asset packs for each game | Synthesized instruments that replace the square waves |

## Targets

| Item | Value |
|------|-------|
| Host and target OS | Windows 11 x86-64, Linux x86-64 (glibc 2.28 or later) |
| Emulated machines | Atari 800 (48K), XL (64K), 130XE (128K), NTSC and PAL |
| Window, input, audio | SDL3 |
| Compiler | zig cc (bundled, pinned). Mandatory at port time, because it compiles the translated program. |
| Test oracles | libatari800 and Altirra (test harness only, never linked into outputs) |

## Quick start (development)

The build uses CMake with a Makefiles generator, because the link-line check reads the link commands of each target. Use the presets in `CMakePresets.json`. A preset sets the build folder to `build/<preset>`, so you do not type a build path. The build stops if the build folder is in the repository but not in `build/` (`cmake/sally_build_dir_guard.cmake`).

| Preset | Host | Compiler |
|---|---|---|
| `gcc`, `gcc-release` | Linux | gcc |
| `clang` | Linux | clang |
| `zig-linux` | Linux or Windows (cross build) | zig cc, glibc 2.28 |
| `zig-windows`, `zig-windows-release` | Windows (msys CMake) | zig cc |
| `zig-windows-ci` | Windows (native CMake, `mingw32-make`) | zig cc, CI only |
| `msvc` | Windows (Visual Studio developer shell, NMake) | MSVC cl |

Use a `-release` preset for speed measurements (TC-10).

Linux, with gcc:

```
cmake --preset gcc
cmake --build --preset gcc
ctest --preset gcc
```

Windows, with zig cc (pinned in `third_party/manifest.toml`). `tools/fetch_pinned.py` downloads zig and does a check of the SHA-256:

```
python -I tools/fetch_pinned.py zig.windows_x86_64
cmake --preset zig-windows
cmake --build --preset zig-windows
ctest --preset zig-windows
```

Windows, with MSVC: run `vcvars64.bat`, then use the CMake of Visual Studio by its full path (`Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe` in the Visual Studio folder) with the `msvc` preset. If the msys CMake is first on PATH, it does not know the NMake generator.

CTest runs these tests:

- The CPU tests: TC-02 (SingleStepTests, 2,440,000 tests, from `third_party/cache/`) and the core CPU rules.
- The device tests: bus and PIA, ANTIC, GTIA, POKEY.
- The image parser tests, with fuzz images.
- The check tools: key and ROM hygiene (TC-22), the link lines (OPR-05, OPR-06), and the build folder guard (`guard_*`).

If the TC-02 data is not in the cache, the test reports SKIP, not a pass.

### Harness tools

These tools link the interpreter. None of them goes into an output.

- `harness/sp_run`: runs the development emulator alone and gives the frame, RAM and audio hashes (TC-01) and the speed (TC-10).
- `harness/oracle/sp_oracle`: compares the core with libatari800 frame by frame (TC-03). CMake builds it only if a libatari800 7.2.1 build with `-DNEW_CYCLE_EXACT` is in `third_party/cache/` (`build-libatari800-linux` or, for Windows, `build-libatari800`). The Windows build also must have `objcopy` (ARCHITECTURE section 12).
- `tools/v01_gate.py`: runs TC-01, TC-10 and TC-03 on the 5 reference cartridges (Asteroids, Galaxian, Gridrunner, Ant-Eater, Defender). The input records are in `tests/recordings/`:

```
python -I tools/v01_gate.py --build build/zig-windows-release --os third_party/cache/roms_from_atari800/altirraos_800.rom --roms <ROM folder> --frames 18000
```

The corpus scanner is `python -I tools/corpus_scan.py <ROM folder>`.

## Status

- Version: none. Milestone v0.1. Slices S2 to S9 operate on Linux and on Windows.
- The v0.1 gate is open. TC-02, TC-10 (on Linux), TC-22 and TC-32 pass. TC-01 passes on each system, and the hashes are the same on Linux and Windows. TC-03 does not pass against atari800. An Altirra run must find which emulator is correct.
- Slice S1 is complete only when CI passes on Windows and Linux.
- Nothing plays at this time. The window, the translator and the audio output come in v0.2.

## Legal

- SallyPort contains no game images, no Atari OS ROM and no Atari BASIC ROM. It does not download them.
- Use SallyPort only with images that you own. An executable that SallyPort makes contains the game image. It is for the owner of that image only. Do not supply it to other persons.
- AltirraOS and Altirra BASIC are by Avery Lee. SallyPort includes them in agreement with their all-permissive notice, and each executable keeps that notice.

## Companion documents

- `docs/VISION.md` - the purpose of the project, the bets, the milestones.
- `docs/REQUIREMENTS.md` - requirements with IDs and the milestone map.
- `docs/SUCCESS_CRITERIA.md` - what counts as done.
- `docs/ARCHITECTURE.md` - the design and the cause of each design decision.

## License

SallyPort is free software. Its license is the GNU General Public License, version 3 or a subsequent version that you select (GPL-3.0-or-later). The file `LICENSE` has the full text.

- The hardware library, the runtime and the generated code contain no code from atari800, Altirra or other GPL projects. They are new code from the hardware documentation. Thus a change of license or a dual license stays possible.
- atari800 (`libatari800`) is a test oracle in `harness/` only. It does not go into the port tool or into an output.
- AltirraOS and Altirra BASIC keep their own all-permissive notice.
- An output executable contains the SallyPort runtime (GPL-3.0-or-later) and the game image that you own. The license of SallyPort does not change the copyright of the game image.
