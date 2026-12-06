# SallyPort

SallyPort is a porting tool for Atari 400/800/XL/XE games. You give it a game image that you own (cartridge, XEX, ATR disk, CAS tape or BASIC program). It builds one native executable for that game, for Windows 11 x86-64 or Linux x86-64.

The executable opens a resizable window and plays the game with its original logic and timing. The game's 6502 code becomes native x86-64 code. The executable has no emulator, no CPU interpreter and no ROM file. <!-- owner decision 6, 2026-12-05 -->

The first name of the project was Recart. The folder name continues to be `Recart_AI`.

## How it works

<!-- owner decision 6, 2026-12-05: diagram and parts list changed to the native port design -->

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

The picture gets better in stages. Stage 1 is scaling, aspect ratio, palettes and a CRT shader. Stage 2 is high-resolution layers. Stage 3 is asset packs for each game.

## Targets

| Item | Value |
|------|-------|
| Host and target OS | Windows 11 x86-64, Linux x86-64 (glibc 2.28 or later) |
| Emulated machines | Atari 800 (48K), XL (64K), 130XE (128K), NTSC and PAL |
| Window, input, audio | SDL3 |
| Compiler | zig cc (bundled, pinned). Mandatory at port time, because it compiles the translated program. <!-- owner decision 6, 2026-12-05 --> |
| Test oracles | libatari800 and Altirra (test harness only, never linked into outputs) |

## Quick start (development)

The build uses CMake with a Makefiles generator, because the link-line check reads the link commands of each target. Use the presets in `CMakePresets.json`. A preset sets the build folder to `build/<preset>`, so you do not type a build path. The build stops if the build folder is in the repository but not in `build/` (`cmake/sally_build_dir_guard.cmake`).

Linux, with gcc:

```
cmake --preset gcc
cmake --build --preset gcc
ctest --preset gcc
```

zig cc (pinned in `third_party/manifest.toml`). `tools/fetch_pinned.py` downloads it and does a check of the SHA-256:

```
python -I tools/fetch_pinned.py zig.windows_x86_64
cmake --preset zig-windows
cmake --build --preset zig-windows
ctest --preset zig-windows
```

Use the `zig-linux` preset for Linux. On Windows, MSVC and zig also operate with `-G "NMake Makefiles"` in a Visual Studio x64 command prompt.

CTest runs these tests: the libsally version, the check tool units, key and ROM hygiene (TC-22), the link lines (OPR-05, OPR-06), and the build folder guard (`guard_*`). The corpus scanner is `python -I tools/corpus_scan.py background/ROMs`.

## Status

- Version: none. Milestone v0.1, slice S1.
- Done on 2026-12-05: research, vision, requirements, success criteria, architecture, two multi-AI inspections, the v0.1 entry gate (E1 to E5), and the build and check tools of slice S1.
- Next: the CI run on a remote, then slice S2 (micro-op definition and interpreter). <!-- owner decision 6, 2026-12-05 -->
- Nothing plays at this time.

## Legal

- SallyPort contains no game images, no Atari OS ROM and no Atari BASIC ROM. It does not download them.
- Use SallyPort only with images that you own. An executable that SallyPort makes contains the game image. It is for the owner of that image only. Do not supply it to other persons.
- AltirraOS and Altirra BASIC are by Avery Lee. SallyPort includes them in agreement with their all-permissive notice, and each executable keeps that notice.

## Companion documents

- `docs/VISION.md` - the purpose of the project, the bets, the milestones.
- `docs/REQUIREMENTS.md` - requirements with IDs and the milestone map.
- `docs/SUCCESS_CRITERIA.md` - what counts as done.
- `docs/ARCHITECTURE.md` - the design and the cause of each design decision.
- `docs/2026-12-05_Atari8bit_Native_Port_Research.md` - the research report.
- `VIBE_HISTORY.md` - session log.

## License

The owner did not select a license at this time (GPL-3 or BSD are the candidates). Until the owner makes a decision, the repository has no LICENSE file and the code has no license for reuse.
