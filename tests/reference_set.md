# Reference set

This file gives the titles of the MVP reference set (SUCCESS_CRITERIA, "MVP reference set"). The images stay in `background/ROMs/` on the owner's computer. The repository does not hold them (CLAUDE.md, ROM hygiene).

## 1. Standard cartridges (v0.1)

| Name | File in `background/ROMs/` | Recording |
|---|---|---|
| asteroids | Asteroids (1981)(Atari).bin | `tests/recordings/asteroids.rec` |
| galaxian | Galaxian (1982)(Atari).bin | `tests/recordings/galaxian.rec` |
| gridrunner | Gridrunner (1983)(Human Engineered).bin | `tests/recordings/gridrunner.rec` |
| anteater | Ant-Eater (1982)(Romox).bin | `tests/recordings/anteater.rec` |
| defender | Defender (1982)(Atari).bin | `tests/recordings/defender.rec` |

`tools/v01_gate.py` and `tests/test_media.c` (corpus check) use these file names.

The recordings are synthetic. `tools/make_recording.py` writes them with these settings: 18000 frames, START held from frame 150 to frame 179, and seeds 1001 to 1005 in the sequence of the table. Each recording changes the joystick and the trigger at frames from the seed. The owner can replace a recording with a play session in the same format (`harness/sp_common.h`).

## 2. XEX titles (owner selection)

The owner selects 5 XEX titles from the corpus. The XEX loader comes after v0.1.

## 3. Freely licensed titles

Scorch v1.56 (Unlicense) and KRET - The Mole (MIT) are the candidates. They are on the Windows computer with their license files. They are not in the repository at this time.
