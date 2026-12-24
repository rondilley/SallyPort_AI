# SallyPort

SallyPort is a porting tool for Atari 400/800/XL/XE games. You give it a game image that you own (cartridge, XEX, ATR disk, CAS tape or BASIC program). It builds one native executable for that game, for Windows 11 x86-64, Linux x86-64 or macOS on Apple Silicon. It also builds an Android app (APK) for arm64-v8a, with touch controls (`docs/ANDROID.md`).

The executable opens a resizable window and plays the game with its original logic and timing. The game's 6502 code becomes native x86-64 code, or ARM64 code on macOS and Android. The Atari chips run in a cycle-exact hardware library. The executable has no CPU interpreter and no ROM file.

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

- The native translation (C compiled to x86-64, or to ARM64 for macOS and Android) of all 6502 code that the port tool captured. There is no 6502 interpreter in the executable.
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
| Host OS | Windows 11 x86-64, Linux x86-64, macOS on Apple Silicon |
| Target OS | Windows 11 x86-64, Linux x86-64 (glibc 2.28 or later), macOS 11.0 or a newer version (arm64), Android 8.0 or a newer version (arm64-v8a, or armeabi-v7a with `--abi`) |
| Emulated machines | Atari 800 (48K), XL (64K), 130XE (128K), NTSC and PAL |
| Window, input, audio | SDL3 |
| Compiler | zig cc (bundled, pinned). Mandatory at port time, because it compiles the translated program. An APK also uses the clang of the Android NDK. |
| Test oracles | libatari800 and Altirra (test harness only, never linked into outputs) |

## Quick start (development)

The build uses CMake with a Makefiles generator, because the link-line check reads the link commands of each target. Use the presets in `CMakePresets.json`. A preset sets the build folder to `build/<preset>`, so you do not type a build path. The build stops if the build folder is in the repository but not in `build/` (`cmake/sally_build_dir_guard.cmake`).

| Preset | Host | Compiler |
|---|---|---|
| `gcc`, `gcc-release` | Linux | gcc |
| `clang` | Linux | clang |
| `zig-linux` | Linux or Windows (cross build) | zig cc, glibc 2.28 |
| `zig-windows`, `zig-windows-release` | Windows (msys CMake) | zig cc |
| `zig-macos`, `zig-macos-release` | macOS (Apple Silicon) | zig cc, macOS 11.0 |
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

macOS, with zig cc. Xcode or the Command Line Tools must be there (`xcode-select --install`). `tools/setup_macos.sh` puts the pinned Python, CMake, zig and SDL3 into `third_party/cache/`, and builds SDL3. It installs nothing on the system:

```
sh tools/setup_macos.sh
export PATH="$(ls -d "$PWD"/third_party/cache/cmake-*/CMake.app/Contents/bin):$PATH"
cmake --preset zig-macos-release
cmake --build --preset zig-macos-release
ctest --preset zig-macos-release
```

Windows, with MSVC: run `vcvars64.bat`, then use the CMake of Visual Studio by its full path (`Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe` in the Visual Studio folder) with the `msvc` preset. If the msys CMake is first on PATH, it does not know the NMake generator.

CTest runs these tests:

- The CPU tests: TC-02 (SingleStepTests, 2,440,000 tests, from `third_party/cache/`) and the core CPU rules.
- The device tests: bus and PIA, ANTIC, GTIA, POKEY.
- The image parser tests, with fuzz images.
- The check tools: key and ROM hygiene (TC-22), the link lines (OPR-05, OPR-06), and the build folder guard (`guard_*`).
- The port tool parts: the capture database (`capdb`), the keyboard use (`keys`), the TC-13 fields of the batch rows (`batch_tc13`) and the output folders (`sp_path`).
- The age of `classes.dex`: a compare with the time of the Java source (`android_dex`).

If the TC-02 data is not in the cache, the test reports SKIP, not a pass.

### Harness tools

These tools link the interpreter. None of them goes into an output.

- `harness/sp_run`: runs the development emulator alone and gives the frame, RAM and audio hashes (TC-01) and the speed (TC-10).
- `harness/oracle/sp_oracle`: compares the core with libatari800 frame by frame (TC-03). CMake builds it only if a libatari800 7.2.1 build with `-DNEW_CYCLE_EXACT` is in `third_party/cache/` (`build-libatari800-linux` or, for Windows, `build-libatari800`). The Windows build also must have `objcopy` (ARCHITECTURE section 12). There is no macOS build.
- `tools/v01_gate.py`: runs TC-01, TC-10 and TC-03 on the 5 reference cartridges (Asteroids, Galaxian, Gridrunner, Ant-Eater, Defender). The input records are in `tests/recordings/`:

```
python -I tools/v01_gate.py --build build/zig-windows-release --os third_party/cache/roms_from_atari800/altirraos_800.rom --roms <ROM folder> --frames 18000
```

The Altirra compare (Windows only) shows which emulator is correct when the core and atari800 do not agree. First, `tools/altirra_build.py` builds Altirra 4.40 with the SallyPort debugger command in `third_party/cache/altirra-4.40-sp/`. Visual Studio with the C++ tools and 7-Zip are necessary. Then `tools/altirra_compare.py` runs Altirra and `harness/sp_rows` on the 5 reference cartridges and compares the frames. Each Altirra run opens a minimized window that closes by itself. Do not close it.

```
python -I tools/altirra_build.py
python -I tools/altirra_compare.py --build build/zig-windows-release --roms <ROM folder> --frames 18000
```

The corpus scanner is `python -I tools/corpus_scan.py <ROM folder>`.

## Port a game

The tool ports standard 8K and 16K cartridges, and XEX files that load into RAM. It also ports games with self-modifying code. The default target is the OS of the host. `--target windows`, `--target linux` and `--target android` select a different target. A macOS host makes macOS games only, and only a macOS host makes them (`--target macos`). `sallyport --version` shows the version of the tool.

### Port a game on Windows

On a Windows host, do these steps one time:

1. Build the project with the `zig-windows-release` preset (refer to "Quick start").
2. Open a Visual Studio developer shell. Build SDL3 3.4.22 as a static library with the CMake and Ninja of Visual Studio:

```
cmake -G Ninja -S third_party/cache/SDL3-3.4.22 -B build/sdl3-zig-windows -DCMAKE_TOOLCHAIN_FILE=cmake/zig-toolchain.cmake -DCMAKE_BUILD_TYPE=Release -DSDL_STATIC=ON -DSDL_SHARED=OFF -DSDL_TEST_LIBRARY=OFF -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON
cmake --build build/sdl3-zig-windows
```

3. Configure the project again, so that CMake builds the tool `build/zig-windows-release/tool/sallyport.exe`.

Then port a game:

```
build/zig-windows-release/tool/sallyport.exe port <cartridge or XEX image> --out <folder>/game.exe [--rec <input recording>]...
```

### Port a game on Linux

The tool makes Linux executables on a Linux host (target `x86_64-linux-gnu.2.28`). Do these steps one time:

1. Install the SDL3 header packages. On Ubuntu: `libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxfixes-dev libxtst-dev libwayland-dev wayland-protocols libxkbcommon-dev libdecor-0-dev libasound2-dev libpulse-dev libpipewire-0.3-dev libudev-dev libdbus-1-dev libegl-dev libgl-dev libdrm-dev libgbm-dev ninja-build`.
2. Build SDL3 3.4.22 as a static library: `sh tools/build_sdl3_linux.sh`. The output is `build/sdl3-zig-linux/libSDL3.a`.
3. Build the project with the `zig-linux-release` preset. CMake builds the tool `build/zig-linux-release/tool/sallyport`.

Then port a game:

```
build/zig-linux-release/tool/sallyport port <cartridge or XEX image> --out <folder>/game [--rec <input recording>]...
```

### Port a game on macOS

Do the macOS steps of "Quick start" one time. Then port a game:

```
build/zig-macos-release/tool/sallyport port <cartridge or XEX image> --out <folder>/game [--rec <input recording>]...
```

The game is one arm64 executable with an ad-hoc signature. It links only libraries and frameworks of macOS. Start it from Terminal or from Finder. It has no Apple Developer signature, so a different Mac can refuse a copy that came from the internet.

A Mac keyboard has no Pause key, so F15 is the Atari Break key. A MacBook keyboard also has no Right Ctrl key and no F15 key. Thus the Atari Control and Break keys need an external keyboard there. If the F keys change the volume or the brightness, hold Fn.

The tool makes the folder of `--out` and its parent folders if they are not there. `sallyport play --out` does the same.

The executable links only libc, libm, libpthread and libdl. SDL3 loads X11 or Wayland, and ALSA, PulseAudio or PipeWire, when the executable starts.

To look for missed code, `python3 -I tools/missed_code_check.py [game ...]` runs each executable for 108000 frames (30 minutes of game time) with 3 seeds of random input, with no window. The input has only joystick, fire and START. The default folder is `build/ports-linux/` on Linux, `build/ports-macos/` on macOS and `build/ports/` on Windows.

To start a game in `build/ports-linux/` with a specified video driver, use `sh tools/play_wayland.sh <game>` or `sh tools/play_x11.sh <game>` (for example `sh tools/play_wayland.sh joust`). Other arguments go to the game. With no game name, the script lists the games.

### Port a game to Android

`docs/ANDROID.md` is the full guide. It tells you how to prepare the computer and the device, port a game, install it and correct problems. This is the short procedure on a Linux host.

One time, prepare the computer. Do not start the script as root:

```
tools/install_android_linux.sh
export ANDROID_HOME="$HOME/Android/Sdk"
export JAVA_HOME="/usr/lib/jvm/java-17-openjdk-amd64"
python3 tools/build_android_deps.py
cmake --preset zig-linux-release -DSALLY_ANDROID_SDK="$ANDROID_HOME"
cmake --build --preset zig-linux-release
```

Then set USB debugging to on, connect the device, port the game and install it:

```
build/zig-linux-release/tool/sallyport port "<image>" --target android --device --rec <input recording> --out <folder>/game.apk
"$ANDROID_HOME/platform-tools/adb" install -r <folder>/game.apk
```

`--device` does the checks on the device also. The tool finds out if the game reads the keyboard. If it does, the app gets an Atari keyboard on the screen. Windows and Linux ports use the keyboard of the computer. On the device, a connected keyboard removes the keyboard on the screen, and a connected game controller removes the touch joystick and fire (FR-56a).

### What the port command does

The tool does these steps:

1. It runs the game in the development emulator: attract mode, a scripted run, each input recording and 4 runs with seeded random input. Each run is 18000 frames (5 minutes of game time).
   - One more run presses each Atari key (FR-59).
   - If the game reads the keyboard, the tool does two more key runs. It also loads machine states that it saved during the runs, and from each state it presses each key. Thus a pause key or a quit key does not hide the code of the other keys.
   - The exploration plays from saved machine states, with 16 worker processes, to find the code of subsequent levels. It has a minimum of 6 cycles (the log calls each one a `round`) and a maximum of 16.
2. It translates each 6502 instruction that the runs found, and an instruction at each ROM address. In RAM, it also translates code that the runs did not use but that the RAM bytes show. A guard makes sure that such code is correct before it runs.
3. It compiles the C with zig cc into one executable.
4. It runs the executable in its headless `--verify` mode for each run and for one more seeded run. It compares the hashes with the development emulator (TC-04).
5. It writes the report `game.exe.report.txt` and `game.exe.report.json`. The work files (generated C, link response file, recordings, capture data) go into `game.exe.work/`.

The time for a port with no exploration is approximately 4 to 12 minutes. A port of a game that reads the keyboard is slower, because of the key runs. The exploration adds more time: the full Android port of Bosconian took 63 minutes on the Windows computer (2026-12-23).

The batch mode does not press keys. The tool uses the pinned AltirraOS 800 image and makes sure of its SHA-256. Options: `--pal` (PAL machine), `--os <file>` (a different OS image, which the report records), `--frames N`, `--machine 800|xl` (the machine model), `--resume-capture <report>` (continue after a missed-code stop), `--random-runs K`, `--seed S`, `--explore-rounds N` (the maximum number of exploration cycles, 0 for no exploration), `--no-keys` (no key presses in the capture), `--no-rom-scan` and `--no-verify`.

### Games that need the Atari OS

Some games read RAM that they do not clear. After the boot, AltirraOS can write values in that RAM that the Atari OS does not write. Port these games with `--os` and an Atari OS-B image that you supply. Do this on Windows and on Linux.

| Game | Problem with AltirraOS | Command |
|---|---|---|
| Ms. Pac-Man (1983)(Atari).xex | Each game starts with two players, and SELECT does not change this. The game does not clear `$71` (players). AltirraOS writes `$BC` there at boot. | `sallyport port <image> --out <folder>/mspacman.exe --os <Atari OS-B image>` |

To make sure that a port used the correct OS, read the `OS` and `overrides` lines in the port report.

Keys in the executable (F1 shows them):

| Key | Function |
|---|---|
| Arrows | Joystick |
| Left Ctrl, Space or Z | Fire button |
| F2 or Enter | START |
| F3, F4 | SELECT, OPTION |
| F5 | Atari Reset key |
| Letters, digits, punctuation, Shift, Right Ctrl | Atari keyboard (not Space, Z and P) |
| Right Alt + Space, Z or P | Atari Space, Z or P key |
| Pause | Atari Break key |
| F6 | Audio stage 1 on and off |
| F7 | CRT scan lines on and off |
| F8 | Scale mode |
| F9 | Cold restart |
| F11 or Alt+Enter | Full screen |
| P | Pause |
| Esc | Quit |

A gamepad also operates: the D-pad or the left stick is the joystick, A is fire, Start is START, Back is SELECT and X is OPTION. The executable pauses when its window is not active. The option `--run-in-background` stops this pause. The option `--about` shows the image SHA-256 and the notices.

Each executable contains translated game code. It is only for the owner of the game image (OPR-04).

## Status

- Version: 0.4.1 (`sallyport --version` shows it). Milestones v0.1, v0.2, v0.3, A1 (Android) and v0.4 (self-modifying code) are closed.
- All items of the v0.1 gate pass (owner decision 18). TC-01 passes on Windows and on Linux with the current input records.
- TC-03 passes with the flag "oracle disagreement: atari800" (owner decision, 2026-12-06). The 5 reference cartridges have frames that differ from atari800. Altirra 4.40 agrees with the core on all 18000 frames of each cartridge.
- Slice S1 does not wait for a CI run (owner decision 17).
- v0.2: the port tool makes Windows and Linux executables for the 5 reference cartridges and for 4 XEX games (Joust, Ms. Pac-Man, Star Raiders, Missile Command). Co-simulation (TC-04) passes for each, and the Linux hashes are the same as the Windows hashes. All items of the v0.2 gate pass (owner decisions 16 and 17).
- v0.3: the owner removed the open items and closed the milestone (owner decision 23).
- A1: the 5 reference cartridges pass TC-04 and TC-33, and the owner played them on the tablet (owner decision 24).
- v0.4: 19 games have Linux ports that pass TC-04, with the same hashes as on Windows. 16 games have Android ports that pass TC-04 and TC-33. 13 of these games read the keyboard and have the Atari keyboard on the screen. The owner play test of the Android ports from XEX files and of the keyboard is open.
- 32-bit Android (owner decision 29): `--abi armeabi-v7a` makes an APK for a device with 32-bit Android. Asteroids passes TC-04 and TC-33 on a projector with Android 14. Boulder Dash passes TC-04 and runs there.
- Projector games: 24 games are on the projector. In a test with player-like input on the PC, 21 of them pass, and Food Fight, Alley Cat and Beamrider stop on missed code. These ports do not have the exploration.
- Bosconian (XEX, `--machine xl`): the Windows port and the arm64-v8a port have the exploration. Each port passes TC-04 and 96 of 96 player-like recordings on the PC. The arm64-v8a port also passes TC-33 on the tablet, 12 of 12 runs. The owner play test on the tablet and the TC-03 compare with Altirra are open.
- macOS (owner decision 30): the exploration was not built on macOS or Linux at this time.
- v0.4 gate: `sallyport batch` gives the TC-13 counts for each class. The batch of the 10 MVP reference titles passes TC-04 for each title. TC-03 and TC-04 pass on the titles with run-time code. The owner closed the milestone (owner decision 26).

## Legal

- SallyPort contains no game images, no Atari OS ROM and no Atari BASIC ROM. It does not download them.
- Use SallyPort only with images that you own. An executable that SallyPort makes contains the game image. It is for the owner of that image only. Do not supply it to other persons.
- AltirraOS and Altirra BASIC are by Avery Lee. SallyPort includes them in agreement with their all-permissive notice, and each executable keeps that notice.

## Companion documents

- `docs/ANDROID.md` - how to port a game to Android and install it on a device.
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
