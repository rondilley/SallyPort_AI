# SallyPort - Success Criteria

**Status:** Draft v0.1, before the multi-AI inspection
**Author:** Ron Dilley
**Last updated:** 2026-12-05
**Companion documents:** [`VISION.md`](VISION.md), [`REQUIREMENTS.md`](REQUIREMENTS.md), [`ARCHITECTURE.md`](ARCHITECTURE.md)

Each criterion has an ID, a measurement, a threshold and a window (MVP, Scale, vNext as in REQUIREMENTS). Section 3 gives the test for each criterion. Section 4 lists what does not count.

Definitions used below:

- **Reference PC.** The owner's x86-64 desktop. Its CPU, GPU, RAM and OS versions go into `tests/reference_pc.md` before the first measurement. A Linux run uses the same machine (dual boot or a second disk), not a virtual machine, for speed criteria.
- **Oracle.** `libatari800` (atari800 7.2.x) set to the same machine model, region and OS build (AltirraOS) as the port. Altirra (AltirraSDL headless or official) is the second oracle.
- **Oracle disagreement policy.** If SallyPort agrees with one oracle and not with the other, the harness records the two results as "oracle disagreement", not a pass or a failure. For ANTIC, GTIA and POKEY timing behavior, Altirra makes the decision, because the atari800 baseline records Acid800 failures in those areas (survey Part II C.12). If Altirra agrees with SallyPort and the only difference is an oracle disagreement, the title counts as a match, with a status-row flag. <!-- AI review 20261205-162138: openai -->
- **Development emulator.** The hardware library plus the 6502 interpreter, in the port tool only (REQUIREMENTS section 0). It does the capture runs and is the co-simulation reference. <!-- owner decision 6, 2026-12-05 -->
- **Frame match.** The frame buffer of the hardware library (before enhancement) has the same pixels as the oracle frame buffer for the same frame number. Before the harness compares the frames, it aligns the frame start one time, with a documented method. ARCHITECTURE gives the pixel format, the palette index form, the display area and the method to align the frame start.
- **MVP reference set.** Before v0.1 starts, `tests/reference_set.md` gives the 5 standard 8K/16K game cartridges in the corpus (Asteroids, Galaxian, Gridrunner, Ant-Eater, Defender) and 5 XEX titles that the owner selects. It also has 2 freely licensed titles that the repository can hold. The candidates are Scorch v1.56 (Unlicense) and KRET - The Mole (MIT), in `G:\git\f64OS\disk_files\atari\free\` with their license files. <!-- AI review 20261205-162138: openai -->
- **Scale reference set.** 20 titles that the owner selects from the corpus. `tests/reference_set.md` gives them before v0.4 starts. The set has a minimum of: 4 cartridges (2 of them XEGS), 5 XEX, 5 ATR (2 k-file, 2 bootable non-k-file, 1 DOS-file), 2 CAS, 2 BASIC, and 3 titles tagged OS-B. It also has the 2 freely licensed titles.
- **Compatibility class.** A group of titles with one loader path and one set of needs: standard cartridge, XEGS cartridge, other cartridge, XEX, k-file ATR, bootable ATR, DOS-file ATR, CAS, BASIC, OS-B, disk-write, multi-media, lightgun or paddle. A title can be in more than one class (for example k-file ATR and OS-B). <!-- AI review 20261205-162138: openai -->
- **Unique title.** One title after the removal of alternative dumps, crack tags and disk sides (`tools/corpus_scan.py` rules). The corpus has about 2830.

---

## 1. Business success criteria (owner outcomes)

| ID | Criterion | Threshold | Window |
|----|-----------|-----------|--------|
| BC-01 | One command ports a supported title with no manual configuration. | 100% of the MVP reference set (at v0.3) and of the Scale reference set (at v1.0) ports with `sallyport port <image>` and the default configuration. An OS-B title can use an OS that the user supplies (FR-34), and the port report records this. | MVP v0.3, Scale |
| BC-02 | The owner plays a ported title and judges that it plays like the original. | The owner plays each reference title for 10 minutes on each OS and records "same as original" or a defect, in `tests/play_log.md`. 18 of 20 "same", 0 defects open in the core. | Scale |
| BC-03 | The corpus works, not only a demonstration set. | For each compatibility class, the share of unique titles in that class that get to TC-05 level e (standard cartridge 95%, XEX 90%, k-file ATR 80%, XEGS cartridge 80%). Bootable ATR, DOS-file ATR, CAS, BASIC and OS-B get a measured baseline at their milestone and a target for the next release. Each denominator does not include bad-dump titles or titles in classes that are not in scope at this time, and the project counts them independently. Until all classes are in scope, the full-corpus percentage is for information only. <!-- AI review 20261205-162138: openai, gemini --> | For each milestone, v1.0 for the classes with a percentage target |
| BC-04 | The enhanced picture is visibly better. | For each reference title, the owner compares stage 1 and stage 2 screenshots side by side with the original-resolution picture and records "better", "same" or "worse". 15 of 20 "better" for stage 2. | vNext |
| BC-05 | The output is one file. | Each output is one executable file. It runs from all folder locations, with no other file in its folder, on a clean Windows 11 and a clean Ubuntu 22.04 install. | MVP |

Risk for BC-03: a batch port has only automatic capture. Missed-code stops (REQUIREMENTS FR-47) can make the XEX and disk percentages lower than the targets. <!-- owner decision 6, 2026-12-05 -->

---

## 2. Technical success criteria

### 2.1 Correctness

| ID | Criterion | Threshold | Window |
|----|-----------|-----------|--------|
| TC-01 | Determinism | Two runs of one executable with one input recording give the same frame hashes and memory hashes for 18000 frames (5 minutes). The test runs on Windows and on Linux, and the Windows and Linux hashes agree. | MVP |
| TC-02 | CPU correct operation | 100% pass of a public per-instruction 6502 test set (ARCHITECTURE names it) in each category: documented opcodes, undocumented opcodes (stable ones exact, unstable ones as the set defines), decimal mode, page-crossing cycles, branch timing, stack wrap, read-modify-write bus cycles. Plus core tests for reset, IRQ and NMI vectors and interrupt latency against the Altirra Hardware Reference Manual. <!-- AI review 20261205-162138: openai --> | MVP v0.1 |
| TC-03 | Oracle frame match, reference set | Each reference title: frame match for each frame of a recorded session of a minimum of 18000 frames (5 minutes), enhancement off, on the two OS targets. From v0.2, the test runs the translated executable. At v0.1, it runs the development emulator, because there is no translator at that time. <!-- owner decision 6, 2026-12-05 --> | MVP for the MVP formats, Scale for all |
| TC-04 | Co-simulation (mandatory for each port) | Each port: the headless `verify` mode of the translated executable and the development emulator give the same frame and memory hashes. The test uses the capture runs and one more recording. 0 differences. <!-- owner decision 6, 2026-12-05 --> | MVP v0.2 |
| TC-05 | Corpus status levels | The report gives each unique corpus title the highest level that it gets to, with results for each level and each class (never one combined pass, and no missed-code stop at levels c to f). The levels are **a** parses and is classified, **b** loads and gets to a stable first frame, **c** gets to an interactive condition (the screen changes in reply to input). Next, **d** starts gameplay through the class input script, and **e** agrees with the oracle for 3600 frames of gameplay after level d. Then **f** agrees with the oracle for 18000 frames of a recorded session (reference titles only), and attract-mode frames count only for levels b and c. <!-- AI review 20261205-162138: openai --> <!-- owner decision 6, 2026-12-05 --> | MVP v0.3 for cartridges and XEX, Scale for the other classes |
| TC-06 | Acid800 | Record the result for each release. No release has more failures than the previous release. The target for v1.0 is equal to or better than the atari800 baseline file. | Scale |
| TC-07 | Enhancement does not change logic | For each reference title, the memory hashes at each frame are the same with stage 1, stage 2 and stage 3 on and off. | MVP for stage 1, vNext for stages 2 and 3 |
| TC-08 | Failure classification | Each corpus title that fails has one failure class: bad image, "needs Atari OS", unsupported format, missed-code stop, oracle error, SallyPort defect, or not classified. <!-- owner decision 6, 2026-12-05 --> "Not classified" is less than 5% of failures. | MVP v0.3 |

### 2.2 Performance

| ID | Criterion | Threshold | Window |
|----|-----------|-----------|--------|
| TC-10 | Development emulator speed | Development emulator (interpreter), headless, no rendering: a minimum of 20 times the original speed on the reference PC for the MVP reference set (median). The project measures it at v0.1. Capture runs and co-simulation use this speed, so it has an effect on port time (TC-17). <!-- owner decision 6, 2026-12-05 --> | MVP v0.1 |
| TC-11 | Executable load | Full speed with stage 1 on, less than 25% of one core (NFR-01), 0 dropped frames in a 10-minute session at 60 Hz display. | MVP |
| TC-12 | Capture coverage | For each MVP reference title, the owner makes a 10-minute test recording with `sallyport play --no-capture` (REQUIREMENTS FR-45). The capture database does not get this recording. The executable runs it with no missed-code stop (FR-47). The report gives the count of `--resume-capture` rounds (FR-48) that were necessary for each title before it got to this result. <!-- AI review 20261205-163343: openai, gemini --> <!-- owner decision 6, 2026-12-05 --> | MVP v0.3 |
| TC-13 | Run-time code statistics | From the capture data (FR-40), for each title: the share of executed blocks that were in RAM, and the share that the program wrote after load (self-modifying or loaded code). Measured and reported for each class. No pass threshold. It answers research open question 1 and gives data to the self-modifying code work (FR-43, FR-49). <!-- owner decision 6, 2026-12-05 --> | Scale v0.4 |
| TC-15 | Input latency | Measured with a frame-stamped input test title: key event to first frame with the change. Less than or equal to the original hardware value plus 2 display frames (NFR-02). | MVP |
| TC-16 | Audio | 0 audio buffer underruns in a 60-minute session. A/V drift less than 20 ms in 60 minutes. | Scale |
| TC-17 | Port time | Less than 5 minutes for each reference title on the reference PC (NFR-04). This criterion had the ID TC-14 before owner decision 6. <!-- owner decision 6, 2026-12-05 --> | Scale |

### 2.3 Robustness and security

| ID | Criterion | Threshold | Window |
|----|-----------|-----------|--------|
| TC-20 | Parser robustness | Each parser runs a fuzz test for 1 hour with 0 crashes and 0 sanitizer reports. The corpus has 58 bad XEX files and 15 ATR files with a bad or incorrect header. Each of these files gives a clean error or a correct redirection (an .atr file that holds a XEX loads as XEX). | MVP for CART and XEX, Scale for all |
| TC-21 | No network | A run of the tool and of one executable with network monitoring shows 0 network connections. | MVP |
| TC-22 | Key and ROM hygiene | `git ls-files` shows 0 `*.key.txt`, 0 game images and 0 Atari ROMs at each commit (CI check). | MVP |
| TC-14 | No interpreter in outputs | The CI link-line check shows 0 interpreter objects (`cpu_interp`) on each output link line (REQUIREMENTS AR-07, OPR-06). A test link that adds the interpreter to an output must give a CI failure. <!-- owner decision 6, 2026-12-05 --> | MVP v0.2 |

### 2.4 Maintainability and observability

| ID | Criterion | Threshold | Window |
|----|-----------|-----------|--------|
| TC-30 | Warnings | 0 compiler warnings on zig cc, gcc, clang and MSVC at the selected level. | MVP |
| TC-31 | Mismatch data | Each oracle mismatch writes the two frames, a difference image and the two machine states (OR-03). A test that forces a mismatch does a check of this. | MVP |
| TC-32 | Single instruction source | The interpreter and the translator build from one micro-op definition (MR-01). An inspection does a check of this at v0.1. From v0.2, TC-04 also does a check of it at each port. <!-- owner decision 6, 2026-12-05 --> | MVP v0.1 |

---

## 3. Test plan: criteria to proof

| Criterion | Test | Data source | Threshold | When it runs |
|-----------|------|-------------|-----------|--------------|
| BC-01 | `tests/port_reference_set` | Reference set images (local) | 20/20 port | Each release |
| BC-02 | Manual play session | `tests/play_log.md` | 18/20 same | Each release |
| BC-03, TC-05, TC-08 | `sallyport batch` on the corpus | `background/ROMs` (local) | 80%, classes | Monthly and each release |
| BC-04 | Manual screenshot compare | `tests/enhance_log.md` | 15/20 better | Each vNext release |
| BC-05 | Clean-VM run (VM is acceptable for this check) | Built outputs | Runs alone | Each release |
| TC-01 | `tests/determinism` | Homebrew titles (CI), reference set (local) | Identical hashes | Each commit (CI), each release |
| TC-02 | `tests/cpu_single_step` | Public per-instruction 6502 test set | 100% | Each commit |
| TC-03 | `tests/oracle_match` with libatari800 | Input recordings in `tests/recordings/` | 0 mismatched frames | Each commit (homebrew), each release (reference set) |
| TC-04 | `tests/cosim` (also in the port command) | Capture runs and one recording | 0 differences | Each port, from v0.2 <!-- owner decision 6, 2026-12-05 --> |
| TC-06 | `tests/acid800` | Acid800 ATR (MIT) | No regression | Each release |
| TC-07 | `tests/enhance_invariance` | Reference set recordings | Identical memory hashes | Each release |
| TC-10, TC-11, TC-15 to TC-17 | `tests/perf` | Reference set, reference PC | As in 2.2 | Each release |
| TC-12 | `tests/capture_coverage` | Test recordings (`--no-capture`) of the MVP reference set (local) | 0 missed-code stops, rounds reported | Each release, from v0.3 <!-- owner decision 6, 2026-12-05 --> |
| TC-13 | Capture statistics in `sallyport batch` | Capture databases of the corpus (local) | Reported, no threshold | Each release, from v0.4 |
| TC-14 | CI link-line check | Output link lines | 0 interpreter objects | Each commit, from v0.2 |
| TC-20 | `tests/fuzz` | Generated inputs, corpus bad files | 0 crashes | Nightly (CI) |
| TC-21 | Network monitor run | Tool and one output | 0 connections | Each release |
| TC-22 | CI hygiene task | Repository | 0 files | Each commit |
| TC-30 | CI build task | Source tree | 0 warnings | Each commit |
| TC-31 | `tests/forced_mismatch` | Homebrew title with a changed frame | Files written | Each commit |

---

### 3.1 Requirements to criteria

<!-- AI review 20261205-162138: openai, xai -->

Each requirement group maps to the criteria that prove it. A requirement with no criterion here is proven by inspection at its milestone gate.

| Requirements | Criteria |
|--------------|----------|
| FR-01, FR-03, FR-06 (port command, report, overrides) | BC-01, TC-17 |
| FR-02, FR-10 to FR-18 (formats) | TC-03, TC-05, TC-20, BC-03 |
| FR-04 (cross-target build) | BC-05, TC-01 (Windows and Linux hashes agree) |
| FR-05 (batch) | TC-05, TC-08, BC-03 |
| FR-20 (CPU) | TC-02 |
| FR-21 to FR-25c (chips, memory models) | TC-03, TC-06 |
| FR-26 (determinism) | TC-01 |
| FR-30 to FR-34 (OS services) | TC-03, TC-05 (per class), BC-01 |
| FR-40, FR-46 (capture) | TC-04, TC-12, TC-13 |
| FR-41, FR-42, FR-44 (translation, interrupts) | TC-04, TC-03, TC-32 |
| FR-43, FR-49 (guards, operand-dynamic code, variants) | TC-04, TC-03, TC-13 |
| FR-45, FR-47, FR-48 (`sallyport play`, missed-code stop, capture database) | TC-12, TC-05 (levels c to f) |
| FR-50 to FR-55 (window, input, audio) | BC-02, TC-11, TC-15, TC-16 |
| FR-60 to FR-67 (enhancement) | TC-07, BC-04 |
| FR-70 (disk writes) | TC-05 (disk-write class) |
| NFR-01 to NFR-08 | TC-10, TC-11, TC-15, TC-16, TC-17, BC-05 |
| SR-01 | TC-20 |
| SR-02, SR-08 | TC-21 |
| SR-09 | Inspection at v0.2, plus a test with an image with internal names that hold path characters |
| SR-03, SR-05, SR-06, SR-07 | Inspection at the milestone gate, plus TC-20 for SR-07 image-size quotas with crafted images. From v0.2, a port test that goes above each translation quota must stop with a clear error. |
| SR-04 | TC-22 |
| IR-01, IR-02 | TC-03, TC-05 |
| IR-03, IR-04, IR-05 | BC-01 (each port compiles with zig), BC-05, inspection of the "about" text |
| IR-06 | TC-06 |
| DR-01 to DR-06 | TC-01 (DR-02), TC-04 (DR-02, DR-03), TC-08 (DR-04), inspection |
| OR-01 to OR-04 | TC-31, inspection |
| OPR-05 | CI link-line check (each commit) |
| OPR-06, AR-07 (no interpreter in outputs) | TC-14 |
| AR-01 to AR-06, MR-01 to MR-04 | TC-30, TC-32, TC-07 (AR-05), TC-04 (AR-03, AR-04), inspection |
| TR-01 to TR-06 | TC-02, TC-03, TC-04, TC-06, TC-20, section 4 |

## 4. What does NOT count as success

Previous projects declared success on weak data because of these patterns. None of them counts here.

> "No iteration, MVP, or version is "shipped," "closed," or "complete" until at least one real call against the real external service has returned data. Stub-based tests are wiring checks, not validation."

For SallyPort, the "real external service" is the actual oracle (`libatari800` or Altirra) with the actual image. It is also the actual compiler, which builds an actual executable that runs on the actual OS. Specifically:

1. **A port that compiles is not a port that works.** A port counts only when its frames agree with the oracle (TC-03 or TC-05).
2. **Co-simulation alone does not prove correct operation.** The translated executable and the development emulator share the hardware library. A co-simulation pass (TC-04) proves only that the translation is equal to the interpreter. Oracle match is also necessary. <!-- owner decision 6, 2026-12-05 -->
3. **"It boots" is not a match.** A title screen on the display is not a frame match. Only TC-03 and TC-05 count.
4. **An oracle with a different OS does not give an applicable test.** If the oracle uses the Atari OS and the port uses AltirraOS, the test is not applicable. The configuration of the two must agree.
5. **Stub cores, mocked oracles and fake frame data do not count.** A test that replaces the core, the oracle or the compiler with a stub is a wiring check.
6. **A demonstration on hand-picked titles is not corpus success.** BC-03 uses the full corpus status database.
7. **A Linux test in Wine, or a Windows test in a Linux VM, is not a target test.** Do the test of each target on its actual OS. Use a VM only for the BC-05 clean-install check.
8. **Visual "looks good" is not proof for TC criteria.** Owner judgment counts only for BC-02 and BC-04, and the logs record it.
