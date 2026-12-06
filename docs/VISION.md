# SallyPort - Vision

**Status:** Draft v0.1, before the multi-AI inspection
**Author:** Ron Dilley
**Last updated:** 2026-12-05
**Companion documents:** [`REQUIREMENTS.md`](REQUIREMENTS.md), [`SUCCESS_CRITERIA.md`](SUCCESS_CRITERIA.md), [`ARCHITECTURE.md`](ARCHITECTURE.md), [`2026-12-05_Atari8bit_Native_Port_Research.md`](2026-12-05_Atari8bit_Native_Port_Research.md), [`../tasks/discovery_notes.md`](../tasks/discovery_notes.md)

This document is the strategic north star. It tells why SallyPort is necessary, who has an interest in it, which bets it makes, and what it does not do. Use it to argue about direction. Use REQUIREMENTS and ARCHITECTURE to argue about how to make it.

At first, the project had the name Recart. The owner changed the name to SallyPort on 2026-12-05, because a different 6502 recompiler with the name "reCart" is available. SALLY is the name of the 6502C CPU variant in the Atari 400/800 and XL/XE computers.

---

## 1. The vision in one paragraph

By the end of 2027, one command changes an Atari 8-bit game image from the owner into one self-contained native executable for that game. The game's 6502 code becomes native x86-64 code. The executable runs on Windows 11 x86-64 or Linux x86-64. <!-- AI review 20261205-162138: openai --> <!-- owner decision 6, 2026-12-05 -->

The executable opens a resizable window and accepts a keyboard and a game controller. It plays the game with the same logic and timing as the original machine.

Each executable holds the native translation of all 6502 code that the port tool captured. It also holds a native hardware library that models the Atari chips cycle by cycle. The unchanged game image and a free replacement OS are data in the executable. It has no CPU interpreter, and it does not use a ROM file, an emulator program or a proprietary Atari OS ROM. <!-- owner decision 6, 2026-12-05 -->

The port tool captures the code in a development emulator at port time. If the executable gets to code that the tool did not capture, it stops with a clear error and a snapshot. The tool then continues the capture from that snapshot and builds the executable again (decision 6 in the scope record). <!-- AI review 20261205-163343: openai, gemini --> <!-- owner decision 6, 2026-12-05 -->

With the enhancement off, each frame agrees with a trusted reference emulator. With the enhancement on, the same game shows clean scaling, correct colors and optional art packs for each game. It also shows the playfield and the sprites as different high-resolution layers. The proof is the owner's corpus of approximately 2830 titles, not a hand-picked set. SallyPort measures the corpus class by class, and compares each title with the reference emulator automatically.

---

## 2. Why this approach, and not the obvious alternatives

There are three obvious alternatives. Each alternative does not satisfy one part of the goal.

**Alternative 1: use an emulator.** Altirra and atari800 play these games correctly at this time. But the owner wants a native executable for each game, with no emulator program, no ROM file and a better picture than the original. An emulator is a general tool with menus, configuration pages and a file picker. A SallyPort executable is one game, prepared to run.

Also, emulators show a scaled picture of the original screen. They do not assemble the screen again as different high-resolution layers, because they are general and do not keep knowledge about each game.

**Alternative 2: pure static recompilation.** This was the start position of the brief. The research found four problems (survey section 3.1 and 3.2):

- Atari display effects use exact cycles: 114 cycles for each scan line, DMA that stops the CPU, WSYNC, display list interrupts. Translated code must count cycles for each instruction to be correct. Code that does this does the same bus cycles as a cycle-accurate interpreter, without the decode step. <!-- owner decision 6, 2026-12-05 - SallyPort accepts this cost (refer to the SallyPort answer below) -->
- Most of the corpus loads code at run time. 2759 of approximately 2830 titles are disk titles. XEX files run code between segments, packers decompress code, and boot loaders read more code from disk. A translator that reads only the file cannot see this code.
- The author of the first published 6502 recompiler did not accept the approach (Kelley, 2013). The most accurate NES recompiler (NESRecomp, 2026) changed its only backend to unrolled code for each cycle.
- The research found no 8-bit recompiler that operates without an interpreter fallback.

**Alternative 3: an emulator plus a ROM file in one folder.** The brief forbids "a ROM plus emulator bundle". The owner wants one file.

**The SallyPort answer: native translation of all captured code on a cycle-exact hardware library.** The translator changes each captured 6502 block into a C function, and the compiler changes the C into x86-64 code. Each bus access in the translated code increases the cycle counter through the hardware library. Thus the translated code counts cycles for each instruction, as the research tells. <!-- owner decision 6, 2026-12-05 -->

The hardware library models ANTIC, GTIA, POKEY, PIA, the memory map and the bus cycle by cycle. It is pure, deterministic C. The executable and the port tool link the same library. <!-- owner decision 6, 2026-12-05 -->

The research objections to pure static recompilation stay correct for a translator that reads only the file. SallyPort does not read only the file. The port tool runs the game in a development emulator (the hardware library plus a 6502 interpreter) and records each block that executes. This includes code that loaders, packers and overlays put in RAM. Captures from each run go into one capture database for each image. <!-- owner decision 6, 2026-12-05 -->

When code changes at run time, the translator uses operand-dynamic code or one variant for each byte pattern, and a guard selects the correct variant. If the executable gets to code that the tool did not capture, it stops and writes a snapshot. The tool continues the capture from that snapshot and builds the executable again. This stop-and-resume-capture loop is the SallyPort answer to "no 8-bit recompiler operates without an interpreter fallback". It is not an interpreter in the executable. <!-- owner decision 6, 2026-12-05 -->

The game image is data in the executable, so code that reads its own bytes continues to operate. The interpreter and the translator share one micro-op definition of each instruction (MR-01). Each port does a co-simulation check: the translated executable and the development emulator must give the same frame and memory hashes. If the two paths do not agree, the check shows a failure. <!-- owner decision 6, 2026-12-05 -->

The enhancement is the cause to make a port and not to use an emulator. The Atari 800 keeps its screen as data in memory: a display list, screen memory, character sets and player/missile data.

A port that knows this data for each frame can draw the screen again as different high-resolution layers. The game logic does not change. No tool at this time does this for the Atari. That is the part of SallyPort that is new.

---

## 3. The map of persons and groups

| Person or group | Role | What is important to them |
|-----------|------|----------------------|
| Ron Dilley | Owner, sole developer (with Claude) | Exact game behavior. A better look. One command for each port. One native executable. The full corpus, not a demonstration set. |
| End user (the owner first) | Runs a ported game | The game plays as the original does. The window resizes. The controller operates. No setup. |
| Game rights holders | Not participants | SallyPort ships no game code and no Atari ROM. Each output contains a translation of the game of the user and is for that user only. |
| Avery Lee | Author of AltirraOS, Altirra BASIC, Acid800, the Altirra emulator and the Altirra Hardware Reference Manual | The license notices stay with the files. The project gives a link to the manual and does not copy it. |
| atari800 project | Maintains the reference emulator and `libatari800` | The project uses it as an external test oracle. Its GPL code does not go into the runtime unless the license decision lets it. |

The important asymmetry: one person builds the work and also makes the decision about it. Thus the success data must be automatic and reproducible (oracle comparisons, test logs), not opinion.

---

## 4. The strategic bets

### Bet 1: Exactness comes from the hardware library, "native" comes from translation of all captured code

- **Claim.** A cycle-exact hardware library in C gives exact chip timing for all titles. Translation of all captured 6502 code from one micro-op definition gives native code with the same cycle count as the interpreter in the development emulator. <!-- owner decision 6, 2026-12-05 -->
- **Why it is correct.** A cycle-by-cycle model of the bus is the only design that operates with DLI, WSYNC and DMA in all titles (survey 3.1). The translator emits the same bus cycles as the interpreter, so the hardware library sees the same accesses in the same order. <!-- owner decision 6, 2026-12-05 -->
- **How it could be incorrect.** The boundary check after each instruction and the guards on blocks could make translated code slow. A small difference between the translator and the interpreter could cause a frame difference that only some titles show. <!-- owner decision 6, 2026-12-05 -->
- **Mitigation.** The co-simulation check (TC-04) is mandatory for each port. The oracle frame match (TC-03) applies to the translated executable. NFR-01 sets the speed requirement on the executable, and the project measures it from v0.2. <!-- AI review 20261205-163343: openai, gemini --> <!-- owner decision 6, 2026-12-05 -->

### Bet 2: The Atari display hardware is a scene description

- **Claim.** The display list, character sets, color registers and player/missile registers, logged for each scan line, give sufficient data to draw the screen again. The port can draw it as high-resolution layers without a change to game logic.
- **Why it is correct.** The 800 keeps its screen in memory (brief). Mesen HD Packs prove the tile-replacement model on the NES (survey 3.4).
- **How it could be incorrect.** Some games use players again in DLIs, change colors on each line, or draw bitmaps in software. These games can give layers with no stable identity.
- **Mitigation.** Stage 1 (clean scaling, palette, shader) operates for all titles. Stage 2 and 3 use the stage 1 picture for each region that they cannot identify.

### Bet 3: Port-time capture finds the code that matters, and the resume-capture loop closes the gaps

This bet applies to each port, because translation is the product (scope record decision 6). The capture data also measures how much code runs from RAM or changes at run time (TC-13). <!-- AI review 20261205-163343: openai --> <!-- owner decision 6, 2026-12-05 -->

- **Claim.** The port tool runs the game in the development emulator with attract mode, scripted input and seeded random input. The owner can also play the game in `sallyport play` to record more input. Thus the capture database gets most of the code that a player uses. If the executable gets to code that is not in the database, it stops with a snapshot, and `sallyport port --resume-capture` adds the missing code. <!-- owner decision 6, 2026-12-05 -->
- **Why it is correct.** Other 8-bit projects report high native coverage from traces (apple2recomp: approximately 99.8% native for one Choplifter run, self-reported). Each resume-capture run adds the code from the point where the executable stopped, so each run adds the code that a player found. <!-- owner decision 6, 2026-12-05 -->
- **How it could be incorrect.** It is not easy to get to menus and subsequent levels with random input. Titles with much run-time code (loaders, decompressed overlays, code that changes on each frame) can make many resume-capture runs necessary. Some titles possibly do not get to full coverage. For these titles, a player can find a missed-code stop after many runs. <!-- owner decision 6, 2026-12-05 -->
- **Mitigation.** The port report shows coverage (captured blocks, variants and known missed entries). Operand-dynamic translation and variants (FR-49) cover the usual self-modifying patterns with one capture. TC-12 counts the resume-capture runs for each MVP reference title. The corpus results record each title without full coverage, and the cause. <!-- owner decision 6, 2026-12-05 -->

### Bet 4: A free replacement OS covers most of the corpus

- **Claim.** AltirraOS and Altirra BASIC, embedded as ROM data, run most corpus titles. A C disk and tape service replaces the OS serial routine.
- **Why it is correct.** atari800 uses AltirraOS when no Atari ROM is available (survey Part II, D.4). In the f64OS sibling project, 17 of 20 tests gave a pass with the Altirra ROMs only.
- **How it could be incorrect.** Some of the approximately 225 titles with the OS-B tag use undocumented OS entry points, and these titles do not operate.
- **Mitigation.** Measure the failures with the oracle before the port. Give a clear failure report. A possible subsequent feature can let the user supply an OS ROM at build time. SallyPort does not ship an Atari ROM.

### Bet 5: Automation at corpus scale is the only honest proof

- **Claim.** Success is a measured percentage of the full corpus that agrees with the oracle in automatic tests. Success also includes a reference set of 20 titles that pass fully.
- **Why it is correct.** One developer cannot do a check of 2830 titles by hand. Some previous projects declared success on stub data. A corpus pipeline prevents that.
- **How it could be incorrect.** The oracle and SallyPort can share a defect (for example, the two use AltirraOS). If frames agree, this does not prove that the hardware model is accurate.
- **Mitigation.** Use two oracles (`libatari800` and Altirra). Run the Acid800 test suite. Compare the two with AltirraOS and with the Atari OS (local test oracle only).

---

## 5. The arc

The owner is the only developer. Thus each window has the name of a feature group and a target date. Each window has small milestones with gates (REQUIREMENTS 11.1). A milestone starts only after the gate before it gives a pass with actual images and the actual oracle. <!-- AI review 20261205-162138: openai, gemini, xai -->

Plain statement of the first release: before the Beauty window, a SallyPort output is an executable for one game, with native translated code, the cycle-exact hardware library and clean stage 1 scaling. That output is useful alone (one file, no setup, correct colors and aspect ratio). The layered high-resolution picture comes after that window starts. <!-- AI review 20261205-162138: openai --> <!-- owner decision 6, 2026-12-05 -->

### 5.1 Foundation (target 2027 Q1): milestones v0.1 to v0.3

<!-- owner decision 6, 2026-12-05: milestone map replaced -->

- v0.1 Truth: the hardware library and the interpreter (together, the development emulator), headless, for the 800 48K NTSC model, with the `libatari800` oracle harness. The 5 standard cartridges in the corpus must agree with the oracle (TC-03 on the development emulator).
- v0.2 First native port: the translator for standard 8K and 16K cartridges (capture and translation). The output executable has the hardware library and no interpreter. It has an SDL3 window, input, audio and the stage 1 renderer, on Windows and Linux. The gate: co-simulation with 0 differences, oracle frame match of the translated executable on the 5 cartridges, and a link check that shows no interpreter in outputs.
- v0.3 XEX: the XEX loader trap, the capture database across runs, `sallyport play`, the missed-code stop with a snapshot, `--resume-capture`, batch mode and the XL 64K model.

### 5.2 Breadth (target 2027 Q2 to Q3): milestones v0.4 to v1.0

- v0.4 Self-modifying code: operand-dynamic translation, variants and guards. This milestone also measures run-time and self-modifying code across the corpus (TC-13). <!-- AI review 20261205-163343: openai, gemini -->
- v0.5 to v0.8: k-file ATR, the serial bus, CAS, XEGS cartridges, BASIC, the OS-B alternative and disk writes.
- v1.0: all these classes on the two targets, with corpus results for each class.

### 5.3 Beauty (target 2027 H2 and after): v1.x

- Stage 2: layered high-resolution rendering from the register log for each scan line.
- Stage 3: the pack format, one sample pack, optional smooth motion.
- Multi-disk titles, save data, lightgun and paddles.

---

## 6. What SallyPort is not

- **Not an emulator bundle.** The output has no CPU interpreter. The 6502 code is native x86-64 code. The development emulator stays in the port tool and does not go into an output (AR-07). <!-- owner decision 6, 2026-12-05 -->
- **Not an emulator front end.** No menus, no file picker, no save-state browser. One executable plays one game.
- **Not a hand port.** A person does not write the game again. The tool translates the original 6502 code automatically, and the logic and timing stay the same. <!-- owner decision 6, 2026-12-05 -->
- **Not a ROM source.** SallyPort ships no game images, no proprietary Atari OS ROM and no proprietary Atari BASIC ROM. It does not download them. It includes the free AltirraOS and Altirra BASIC images with their notices. <!-- AI review 20261205-162138: openai -->
- **Not a tool to give games to other persons.** Output executables contain translated game code. They are for the owner of the image. The documentation tells this.
- **Not a decompiler.** SallyPort does not make readable source code of a game. Generated C is only an output of the build.
- **Not a game modifier.** Logic, game level and timing do not change. Packs change only art and display smoothness. Cheats and trainers are out of scope.
- **Not other Atari systems.** The 2600, 5200 and 7800 are out of scope.
- **Not other host platforms in v1.** macOS, ARM64 and web output are out of scope for the arc.
- **Not a GPU art generator.** SallyPort does not make art with AI models. Persons make the art in packs.

---

## 7. Where this vision could be incorrect

1. **Capture possibly misses too much code.** Many titles can stop with missed code after many resume-capture runs. The owner accepted this risk, because a clear stop is better than an emulator in the executable (decision 6). <!-- AI review 20261205-162138: openai, gemini --> <!-- AI review 20261205-163343: openai, gemini --> <!-- owner decision 6, 2026-12-05 -->

   Decision 6 replaces decision 5 (a gate on translation, controlled by the core speed). Translation is the product from v0.2. TC-12 and the corpus results measure the capture risk. <!-- owner decision 6, 2026-12-05 -->
2. **"Native executable" possibly means "no emulation of any type" to some readers.** A SallyPort executable has no CPU interpreter, and the 6502 code is native x86-64 code. But it has a native hardware library that models the Atari chips (ANTIC, GTIA, POKEY, PIA, the memory map and the bus) cycle by cycle. This model is necessary for the original game timing.

   The executable also holds the game image and the replacement OS as data, which the game reads. On 2026-12-05 the owner gave approval for embedded data (decision 2) and for the hardware library (decision 6). <!-- owner decision 6, 2026-12-05 -->
3. **The corpus can be dirtier than the scan shows.** Bad dumps, cracks and trainer versions can cause failures that are not SallyPort defects. The corpus pipeline must classify these failures.
4. **Layered rendering possibly does not look better for most titles.** Mode 15 artifact colors, software-drawn bitmaps and DLI color bands limit stage 2. Stage 1 must look good alone.

---

## 8. What success looks like at the horizon

At the end of 2027:

- A reference set of 20 titles (cartridge, XEX, ATR, CAS and BASIC, with a minimum of 3 OS-B titles) ports with one command on Windows 11 and on Linux. With the enhancement off, each title agrees with the reference emulator frame by frame. The recorded input session for this test is a minimum of 5 minutes.
- For each compatibility class, most titles start gameplay and agree with the oracle for one minute of play. The targets are 95% of standard cartridges, 90% of XEX titles, and 80% of k-file ATR and XEGS titles. The harder classes (bootable ATR, CAS, BASIC, OS-B) get measured baselines, and the project records the cause of each failure. Attract-mode frames alone do not count as agreement. <!-- AI review 20261205-162138: openai, gemini -->
- The same reference titles, with stage 2 on, show different high-resolution layers. Their input replays give the same game condition as with the enhancement off.
- One sample art pack is available for one title.
- A new supported title ports with one command and no manual configuration.

The detailed, measurable criteria are in [`SUCCESS_CRITERIA.md`](SUCCESS_CRITERIA.md).
