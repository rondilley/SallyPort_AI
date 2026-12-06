# SallyPort - Requirements

**Status:** Draft v0.1, before the multi-AI inspection
**Author:** Ron Dilley
**Last updated:** 2026-12-05
**Companion documents:** [`VISION.md`](VISION.md), [`SUCCESS_CRITERIA.md`](SUCCESS_CRITERIA.md), [`ARCHITECTURE.md`](ARCHITECTURE.md), [`2026-12-05_Atari8bit_Native_Port_Research.md`](2026-12-05_Atari8bit_Native_Port_Research.md), [`../tasks/discovery_notes.md`](../tasks/discovery_notes.md)

Each requirement has an ID, one RFC 2119 keyword (MUST, SHOULD, MAY) and a scope tag:

- **[MVP]** Foundation, milestones v0.1 to v0.3 (VISION 5.1).
- **[Scale]** Breadth, milestones v0.4 to v1.0 (VISION 5.2).
- **[vNext]** Beauty, v1.x or a subsequent version (VISION 5.3).

There is no conditional tag. Translation is the product (scope record, decision 6), and each translation requirement has a milestone tag. <!-- AI review 20261205-163343: openai, gemini --> <!-- owner decision 6, 2026-12-05 -->

If a requirement starts at a specified milestone, the tag names it, for example [MVP v0.2]. Section 11.1 has the full milestone map. <!-- AI review 20261205-162138: openai, gemini, xai -->

Terms: "Atari OS ROM" and "Atari BASIC ROM" mean the proprietary Atari images. AltirraOS and Altirra BASIC are free replacement images with an all-permissive notice. <!-- AI review 20261205-162138: openai -->

"Origin" points to the source of the requirement: the brief (`background/Recart_Project_Notes.txt`), the scope record (`background/scope_decision.md`), the discovery notes (DN section), or the research report (RS section).

---

## 0. Context and scope

SallyPort is a command-line porting tool plus a native hardware library. The tool reads an Atari 400/800/XL/XE game image that the user supplies. It makes one native executable for that game for Windows 11 x86-64 or Linux x86-64. <!-- owner decision 6, 2026-12-05 -->

The executable contains the C translation, compiled to x86-64, of all 6502 code that the port tool captured. It also contains the hardware library and the unchanged image and replacement OS (AltirraOS, Altirra BASIC) as data. It contains no 6502 interpreter. <!-- owner decision 6, 2026-12-05 -->

Terms for the native port: <!-- owner decision 6, 2026-12-05 -->

- **Hardware library** (`libsally`, folder `core/`): bus, cycle counter, memory map and banking, ANTIC, GTIA, POKEY, PIA, the queue of scheduled hardware changes, the register log and OS service traps. It links into each output and into the port tool.
- **Interpreter** (`core/cpu_interp.c`): runs 6502 code from the micro-op definition (MR-01). It links only into the port tool and the tests (AR-07).
- **Development emulator**: the hardware library plus the interpreter, in the port tool. It does the capture runs, the co-simulation reference, the settings probe and `sallyport play`.
- **Capture**: a run in the development emulator that records the executed code (FR-40). The capture database keeps the result for each image (FR-48).
- **Missed-code stop**: the executable stops with an error and a report when it gets to code that it does not have in translated form (FR-47).

MVP boundary: v0.1 (truth) is the hardware library, the interpreter and the oracle harness, headless. v0.2 is the first native port of standard cartridges, with no interpreter in the output. v0.3 is XEX titles and the capture loop: capture database, `sallyport play`, missed-code stop and `--resume-capture`. <!-- owner decision 6, 2026-12-05 -->

The owner first selected a hybrid engine (scope record, decision 1) and then gated translation on core speed (decision 5). Decision 6 replaces decision 5 and the hybrid part of decision 1. Co-simulation (TR-03) and oracle frame match (TR-02) of the translated executable are the release gate for each title. <!-- AI review 20261205-163343: openai, gemini --> <!-- owner decision 6, 2026-12-05 -->

The words "native executable" in this document mean a self-contained, per-game native host executable. It holds translated 6502 code, the hardware library, and the image and replacement OS as data. <!-- AI review 20261205-162138: openai --> <!-- owner decision 6, 2026-12-05 -->

---

## 1. Functional requirements

### 1.1 Port command

- **FR-01 [MVP v0.2]** The tool MUST make a native executable from one image with one command, for example `sallyport port <image> --target windows|linux`. Origin: brief "Porting a new supported game is one command".
- **FR-02 [MVP v0.1]** The tool MUST detect the image format from its content in this sequence: CART header, ATR signature $96 $02, CAS "FUJI" chunk, XEX header $FFFF, then raw cartridge size <!-- AI review 20261205-163343: openai -->, not only from the file extension. Origin: DN 4.
- **FR-03 [MVP v0.2]** The tool MUST write a port report (text and JSON) for each port: image hash, detected format, machine model, OS selected, capture coverage (captured blocks, variants, known missed entries), co-simulation result, oracle result and each warning. Origin: VISION Bet 5. <!-- owner decision 6, 2026-12-05 -->
- **FR-04 [Scale v0.4]** The tool MUST build for the other OS target from each of the two hosts (Windows host to Linux output, and Linux host to Windows output). Origin: RS 4 item 8.
- **FR-05 [MVP v0.3]** The tool MUST have a batch mode that ports and tests a folder of images. The batch mode MUST write one status row for each title. Origin: VISION Bet 5.
- **FR-06 [MVP v0.2]** The tool MUST let the user override detected configuration values (machine model, NTSC/PAL, OS build, BASIC on or off) on the command line. It MUST record the override in the port report. Origin: DN 9 item 4.

### 1.2 Image formats

- **FR-10 [MVP v0.1]** The tool MUST accept standard 8K and 16K cartridges (CART types 1 and 2, and raw 8K/16K images). Origin: brief scope for version 1.
- **FR-11 [MVP v0.3]** The tool MUST accept XEX (Atari DOS binary load) files, also with INITAD segments that run between segments. Origin: scope record, RS 3.2.
- **FR-12 [Scale v0.5]** The tool MUST accept XEGS bank-switched cartridges (CART types 12, 13, 14 and 33, 34, 35). Origin: DN 4, RS Part II C.13.
- **FR-13a [Scale v0.5]** The tool MUST accept k-file ATR images through the OS boot process with the SIO service (FR-31). No special k-file parser is necessary.

  The tool MAY add a direct load of the XEX in the image as an optimization. Origin: DN 4 (2455 k-file names), ARCHITECTURE section 8. <!-- AI review 20261205-162138: openai -->
- **FR-13b [Scale v0.6]** The tool MUST accept read-only bootable ATR images (single, enhanced and double density) through the OS boot process. Origin: scope record, DN 4. <!-- AI review 20261205-162138: openai -->
- **FR-13c [Scale v0.8]** The tool MUST accept ATR images with a DOS file system, if the image has a boot-time autorun. The user starts the program in these images from DOS.

  Titles where the user must type a DOS command are a different class. Origin: DN 4 (about 1141 DOS directories). <!-- AI review 20261205-162138: openai -->
- **FR-14 [Scale v0.7]** The tool MUST accept CAS tape images. Origin: scope record.
- **FR-15 [Scale v0.7]** The tool MUST run BASIC titles (disk or tape programs that need a BASIC cartridge) with Altirra BASIC. Origin: DN 4 (about 315 BASIC titles).
- **FR-16 [vNext]** The tool SHOULD accept the other cartridge types in the corpus (SpartaDOS X type 11, raw 64K). It SHOULD also accept the other types in the atari800 cartridge table that the corpus does not contain. Origin: scope record.
- **FR-17 [vNext]** The tool SHOULD accept multi-disk and multi-side titles and give the player a key to change disks. Origin: DN 9 item 6.
- **FR-18 [vNext]** The tool MAY accept ATX images (disk timing for copy protection). Origin: RS 5 item 6.

### 1.3 Machine model (the core)

In this section, "the core" is the hardware library plus the micro-op definition (MR-01). The interpreter and the translator get the 6502 behavior of FR-20 from that definition. <!-- owner decision 6, 2026-12-05 -->

- **FR-20 [MVP v0.1]** The core MUST emulate the NMOS 6502 (SALLY) with all documented and undocumented opcodes and NMOS decimal mode. Origin: brief step 2, f64OS precedent.
- **FR-21 [MVP v0.1]** The core MUST emulate ANTIC at the cycle level: display list, character and map modes 2 to F, and horizontal and vertical fine scroll. It MUST also emulate DMA cycle stealing for each mode and width, WSYNC, DLI, VBI and player/missile DMA. Origin: brief step 2, RS 3.1.
- **FR-22 [MVP v0.1]** The core MUST emulate GTIA: players, missiles, priority, collisions, GTIA modes 9, 10 and 11 and color register changes in a scan line at the correct color clock. It MUST also emulate the CONSOL console key inputs (START, SELECT, OPTION). Origin: brief step 2, RS Part II C.6.
- **FR-23 [MVP v0.1]** The core MUST emulate POKEY: four audio channels, polynomial counters, high-pass filters, timers and timer IRQs, keyboard scan and the serial port. Origin: brief step 2.
- **FR-24 [MVP v0.1]** The core MUST emulate the PIA (the joystick ports and, for XL/XE models, the memory control port). FR-22 covers the console keys. Origin: brief step 2. <!-- timing contract 2026-12-05: D10 -->
- **FR-25a [MVP v0.1]** The core MUST support the 800 with 48K and NTSC timing. Origin: DN 9 item 4. <!-- AI review 20261205-162138: openai -->
- **FR-25b [MVP v0.3]** The core MUST support the XL with 64K (memory control through PIA port B). Origin: DN 9 item 4.
- **FR-25c [Scale v0.5]** The core MUST support the 130XE with 128K and PAL timing. Origin: DN 4 (112 PAL tags).
- **FR-26 [MVP v0.1]** The core MUST be deterministic: the same image, configuration and input log MUST give the same frames, audio samples and memory on each run and on the two OS targets. Origin: SUCCESS_CRITERIA TC-01.

### 1.4 OS service functions

- **FR-30 [MVP v0.1]** Each executable MUST supply the OS service functions without an Atari OS ROM. The default is the AltirraOS ROM image (XL build, or 800 build for 800-model titles). The port tool translates the AltirraOS and Altirra BASIC code as it translates game code, and it can translate these fixed, known ROMs statically. Origin: brief step 3, RS 3.3. <!-- owner decision 6, 2026-12-05 -->
- **FR-31 [Scale v0.5]** The runtime MUST replace the OS SIOV entry with a native disk and tape service that reads the embedded image. Origin: RS Part II D.6.
- **FR-32 [Scale v0.6]** The core MUST also emulate the serial bus (POKEY serial port, PIA command line and a disk drive) for titles that use their own serial code. Origin: RS Part II D.7.
- **FR-33 [MVP v0.3]** The tool MUST load XEX files directly into memory, with no DOS disk. The load MUST have the same segment and INITAD behavior as the Atari DOS loader. Origin: RS 3.3.
- **FR-34 [Scale v0.8]** The tool SHOULD let the user supply an Atari OS ROM file at port time for titles that fail with AltirraOS. The port report MUST record that the output contains a user-supplied OS.

  The tool MUST NOT ship, download or embed an Atari OS ROM by default. Origin: VISION Bet 4, brief constraints. <!-- AI review 20261205-162138: openai, gemini -->

### 1.5 Capture and translation (native port)

<!-- owner decision 6, 2026-12-05: this section replaces the trace, interpret-only and translation-trigger text of decisions 1 and 5. -->

- **FR-40 [MVP v0.2]** The port tool MUST have a capture mode that runs the title in the development emulator. A capture run MUST record each executed basic block with its address, bank key and code bytes. It MUST also record each write to a code byte and each indirect jump or branch target.

  The translator uses this data. The corpus pipeline also uses it to measure run-time code (RS 5 item 1, TC-13). Origin: scope record decision 6. <!-- AI review 20261205-163343: openai --> <!-- owner decision 6, 2026-12-05 -->
- **FR-41 [MVP v0.2]** The port tool MUST translate the captured blocks into C code, one C function for each block. Each bus access in the C code MUST increase the cycle counter through the hardware library, with the same micro-ops as the interpreter. Thus each instruction has the same cycle count and bus timing as in the interpreter. Origin: RS 3.1, RS 4 item 1. <!-- owner decision 6, 2026-12-05 -->
- **FR-42 [MVP v0.2]** The translator and the interpreter MUST come from one instruction definition (one source of 6502 semantics and cycle timing). Origin: RS Part I A.4, NESRecomp precedent. <!-- owner decision 6, 2026-12-05 -->
- **FR-43 [Scale v0.4]** Before a translated block runs, the dispatcher MUST make sure that the code bytes in memory agree with one translated variant (FR-49). It checks page-version counters first and then compares the bytes. If no variant agrees, the executable MUST do the missed-code stop (FR-47). Origin: RS Part I implication 4. <!-- owner decision 6, 2026-12-05 -->
- **FR-44 [MVP v0.2]** The executable MUST let interrupts (NMI, IRQ) and DMA occur between instructions of translated code, at the same cycles as in the interpreter. After each instruction, a boundary check MUST go back to the dispatcher when an interrupt or a DMA change is due. Interrupts MUST enter the translated handler at the vector address. Origin: RS 3.1. <!-- owner decision 6, 2026-12-05 -->
- **FR-45 [MVP v0.3]** The port tool MUST have the command `sallyport play`, which runs the title in the development emulator in an SDL window. The tool records the session as an input recording and adds its capture to the capture database (FR-48).

  With `--no-capture`, the tool records a test recording and does not add it to the capture database (SUCCESS_CRITERIA TC-12). Origin: scope record decision 6. <!-- owner decision 6, 2026-12-05: replaces the "interpret only" build option -->
- **FR-46 [MVP v0.2]** The capture runs MUST use attract mode, scripted input (start, joystick sweeps, fire) and seeded random input. The capture runs MUST also use each input recording that the user supplies or records with `sallyport play` (FR-45). Origin: VISION Bet 3. <!-- owner decision 6, 2026-12-05 -->
- **FR-47 [MVP v0.3]** If the executable gets to code that it does not have in translated form, it MUST stop with a clear error. This includes code bytes that agree with no translated variant. The executable MUST show a window message and write a report to the user data folder.

  The report MUST contain the PC, the bank key, the code bytes, the frame number and a full machine snapshot (RAM, hardware library state, cycle counter). From v0.2, the dispatcher MUST stop with an error at a PC that has no translated block (origin: scope record decision 6). <!-- AI review 20261205-162138: openai --> <!-- owner decision 6, 2026-12-05: replaces "translation must not block a port" and the interpret-only fallback -->
- **FR-48 [MVP v0.3]** The port tool MUST keep one capture database for each image, with the image SHA-256 as the key. It MUST merge each capture run into it. `sallyport port --resume-capture <report>` MUST load the snapshot from a missed-code report (FR-47) into the development emulator. It MUST then capture from that point, with optional input, add the result to the database and build the executable again (origin: scope record decision 6). <!-- owner decision 6, 2026-12-05 -->
- **FR-49 [Scale v0.4]** The translator MUST translate self-modifying and loaded code with two methods. If capture shows that only the operand bytes of an instruction change, the C code MUST read the operand from memory at run time. If capture shows different code bytes at one address, the translator MUST make one variant for each byte pattern. The key of a variant is the address, the bank key and the code hash.

  Code in pages 0 and 1 gets the same two methods and has no special exclusion. Origin: scope record decision 6. <!-- owner decision 6, 2026-12-05 -->

### 1.6 Window, input and audio

- **FR-50 [MVP v0.2]** The executable MUST open a resizable window and support full screen. Origin: brief goal.
- **FR-51 [MVP v0.2]** The executable MUST map keyboard keys to the Atari keyboard, joystick, fire button and the Start, Select, Option and Reset console keys. Origin: brief constraints.
- **FR-52 [MVP v0.2]** The executable MUST support game controllers through the platform layer's controller database, with hot-plug. Origin: brief constraints.
- **FR-53 [MVP v0.2]** The executable MUST output POKEY audio at 48 kHz (or the device rate) with no sound interruptions that the user can hear in usual operation. Origin: brief "plays like the original".
- **FR-54 [vNext]** The executable SHOULD support paddles (analog stick) and lightgun (mouse) titles. Origin: brief "Paddle games are a later phase", DN 4.
- **FR-55 [MVP v0.2]** The executable MUST pause when the window is not active (configurable). It MUST NOT run the game faster or slower than the original frame rate. Origin: brief "plays like the original".

### 1.7 Enhancement

- **FR-60 [MVP v0.2]** Stage 1: the executable MUST give integer scaling, correct pixel aspect ratio (NTSC about 0.857:1, PAL about 1.04:1 for hires pixels), and NTSC and PAL palettes made from parameters. Origin: brief stage 1, RS Part III 1.8, 1.9.
- **FR-61 [MVP v0.2]** Stage 1: the executable SHOULD give an optional CRT-style shader. Origin: brief stage 1.
- **FR-62 [MVP v0.2]** The core MUST record each write to the color, position, graphics, size and scroll registers with its scan line and cycle (the register log). It MUST also record each write to the CHBASE, PMBASE, PRIOR, DMACTL and display list registers in the register log. Origin: RS 4 item 5.
- **FR-63 [vNext]** Stage 2: the executable MUST draw the screen as isolated layers (background and playfield, character tiles, player/missile segments) from the register log and memory, at the output resolution. Origin: brief stage 2.
- **FR-64 [vNext]** Stage 2: for each region that it cannot identify, the renderer MUST fall back to the stage 1 picture for that region. Origin: VISION Bet 2 mitigation.
- **FR-65 [vNext]** Stage 3: the executable MUST load an optional art pack that replaces the tiles and sprite segments that have a match in the pack. A match key MUST use the glyph or graphics bytes plus the colors in effect on that scan line, with a data-only fallback rule. Origin: brief stage 3, RS 3.4.
- **FR-66 [vNext]** Stage 3: the executable MAY interpolate sprite positions between frames in the renderer only. It MUST be off by default. Origin: RS Part III 1.5.
- **FR-67 [MVP v0.2]** The executable MUST let the user turn each enhancement on and off at run time with a key. Origin: brief success "With enhancement on, the same games ...".

### 1.8 Save data

- **FR-70 [Scale v0.8]** Disk writes by the game (saved games, high scores) MUST go to a writable overlay file in the user data folder, not to the embedded image. The overlay file name MUST come from the image SHA-256, not from names in the image.

  The success denominators do not include titles that write to disk until FR-70 is complete. Origin: DN 9 item 7. <!-- AI review 20261205-162138: openai -->

---

## 2. Non-functional requirements

- **NFR-01 [MVP]** The executable MUST run at full speed (59.92 Hz NTSC, 49.86 Hz PAL frame rate) with stage 1 on, on a reference PC. It MUST use less than 25% of one CPU core. The reference PC is the owner's x86-64 desktop, and SUCCESS_CRITERIA will name it. Origin: brief "plays like the original". <!-- owner decision 6, 2026-12-05 -->
- **NFR-02 [MVP]** With stage 1 on, the input latency MUST NOT be more than the original hardware latency plus 2 display frames. The input latency is the time from a key press to the first frame that can show its effect. Origin: brief "plays like the original".
- **NFR-03 [MVP]** The executable MUST start to the first game frame in less than 2 seconds on the reference PC. Origin: owner usability.
- **NFR-04 [Scale]** A port of one title, with the capture runs and the compile, SHOULD be complete in less than 5 minutes on the reference PC. Origin: owner usability.
- **NFR-05 [MVP]** One executable SHOULD be less than 20 MB. Origin: owner usability.
- **NFR-06 [MVP]** The Linux executable MUST run on Ubuntu 22.04 LTS and newer x86-64 desktops with X11 or Wayland. It MUST run with only the packages of a usual desktop installation. Origin: RS Part III 2.3.
- **NFR-07 [MVP]** The Windows executable MUST run on Windows 11 x86-64 with no runtime installs. Origin: brief constraints.
- **NFR-08 [Scale]** Audio and video MUST stay in sync for a 60-minute session with no drift correction artifacts that the user can hear. Origin: RS Part III 2.1.

---

## 3. Security requirements

- **SR-01 [MVP]** The tool MUST process each image as untrusted input. Each parser (CART, XEX, ATR, CAS, pack files) MUST check all lengths and offsets and MUST reject a malformed image with a clear error, not a crash. Origin: DN 4 (58 bad XEX files, 15 ATR files with a bad or wrong header in the corpus).
- **SR-02 [MVP]** The tool and the executables MUST NOT access the network. Origin: brief "no ROM download", RS Part II D.4.
- **SR-03 [MVP]** The tool MUST write only in its output folder and its work folder. The executable MUST write only in its user data folder. Origin: defensive engineering.
- **SR-04 [MVP]** The project repository MUST NOT contain game images or Atari ROMs. `.gitignore` MUST contain rules that keep them and the API key files out of the repository. Origin: brief constraints, key hygiene.
- **SR-05 [MVP]** Generated C MUST NOT contain text from the image in a form that the C compiler can interpret as code. The tool MUST write all image bytes as numeric literals in the planned data arrays. Origin: defensive engineering.
- **SR-06 [vNext]** Art packs MUST be data only (images and rule text). The executable MUST NOT load code from a pack. Origin: defensive engineering.
- **SR-07 [MVP v0.1 for image sizes, MVP v0.2 for the rest]** The tool MUST enforce quotas, with values set in ARCHITECTURE. The quotas are the maximum image size for each format and the maximum capture time. The parser checks the image size before all other steps. From v0.2, the quotas also include the maximum translated blocks, the maximum generated C size and the maximum compiler time.

  If a port goes above a quota, the tool MUST stop with a clear error. There is no interpret-only output. <!-- owner decision 6, 2026-12-05 -->

  The tool MUST record the quota in the port report. Origin: first multi-AI inspection. <!-- AI review 20261205-162138: openai --> <!-- AI review 20261205-163343: xai, openai -->
- **SR-08 [MVP]** The build, the port, the tests and the executables MUST operate offline. All dependencies (zig, SDL3, AltirraOS, Altirra BASIC, the controller database, test suites) MUST be pinned with a recorded hash and be on the machine before use. Origin: SR-02, first multi-AI inspection. <!-- AI review 20261205-162138: openai -->
- **SR-09 [MVP v0.2]** The tool MUST build each path that it writes or gives to the compiler from canonical, internal values. These values are the output folder that the user names, a work folder that the tool makes, and generated file names.

  The tool MUST NOT put a string from the image into a path, a compiler argument or an environment variable. It MUST start the compiler with an argument list (no shell). Origin: second multi-AI inspection. <!-- AI review 20261205-163343: openai -->

---

## 4. Integration requirements

- **IR-01 [MVP] Oracle: libatari800.** The test harness MUST drive `libatari800` (atari800 7.2.x) through its C API: one frame for each call, input injection, screen and state access. The harness MUST configure the oracle with the same OS build (AltirraOS) and machine model as the port.

  Latency budget: none (offline). Error semantics: an oracle failure marks the test as "oracle error", not as a pass or a SallyPort failure. Origin: RS Part II C.11.
- **IR-02 [Scale] Oracle: Altirra.** The harness SHOULD drive AltirraSDL in headless mode (bridge protocol) or official Altirra, for the timing tests where atari800 records Acid800 failures. Origin: RS Part II C.10, C.12.
- **IR-03 [MVP] Compiler.** The port tool MUST have a zig toolchain (0.17.x, bundled or user-installed) at port time, because it compiles the translated program (there is no output path without a compiler). The tool MAY also accept clang, gcc or MSVC if the user selects one. The tool MUST record the compiler name and version in the port report. <!-- owner decision 6, 2026-12-05 --> Origin: RS Part III 2.2.
- **IR-04 [MVP] Platform layer.** The runtime MUST use SDL3 (3.4.x) for the window, input, audio and timing, linked statically. Origin: RS Part III 2.1.
- **IR-05 [MVP] Replacement OS.** The tool MUST get the AltirraOS and Altirra BASIC ROM images from a pinned source with a recorded hash. It MUST keep their copyright and permission notice in each executable (an "about" text). Origin: RS Part II D.1.
- **IR-06 [Scale] Acid800.** The test harness MUST run the Acid800 suite in the core and record the result. Origin: RS Part II C.12.

---

## 5. Data requirements

- **DR-01 [MVP]** The executable MUST embed the unchanged image bytes and the image hash (SHA-256). It MUST also embed the AltirraOS and Altirra BASIC images. Only the CPU execution is native, and the images stay as data (graphics, tables, code bytes that programs read, checksums and the guard compare). Origin: scope record decisions 2 and 6. <!-- owner decision 6, 2026-12-05 -->
- **DR-02 [MVP]** Input recordings MUST use one documented format: frame number and the full input state for each change. The same recording MUST replay in the development emulator, the translated executable and the oracle. <!-- owner decision 6, 2026-12-05 --> Origin: SUCCESS_CRITERIA TC-01.
- **DR-03 [MVP v0.2]** The capture data MUST record, for each block: start address, bank key, length, code bytes, code-byte hash, execution count and first frame seen. It MUST also record each write to a code byte and each indirect jump or branch target. Origin: FR-40, FR-48. <!-- owner decision 6, 2026-12-05 -->
- **DR-04 [Scale]** The corpus status database MUST record, for each image: hash, file name, format, configuration, port result, oracle result, failure class and tool version. Origin: VISION Bet 5.
- **DR-05 [vNext]** The art pack format MUST have a version number. Its match-key hash format MUST NOT change after the first public pack. Origin: RS Part III 3 item 1.
- **DR-06 [MVP]** Port reports and status rows MUST NOT contain the image bytes. Origin: SR-04.

---

## 6. Observability requirements

- **OR-01 [MVP]** The tool MUST log each port step (detect, load, capture, translate, compile, embed, verify) with its duration and result. Origin: FR-03.
- **OR-02 [MVP]** The executable MUST have a debug overlay (off by default) with frame time, audio buffer fill, dispatcher block count and guard checks. Origin: VISION Bet 1. <!-- owner decision 6, 2026-12-05 -->
- **OR-03 [MVP]** On a frame mismatch, the harness MUST save the two frames, a difference image, the frame number and the two machine states. Origin: SUCCESS_CRITERIA 3.
- **OR-04 [Scale]** The executable MUST have a function that writes a crash report (core state, last PC, recent register log) to the user data folder. Origin: defensive engineering.

---

## 7. Operational requirements

- **OPR-01 [MVP]** The project MUST build from one source tree on Windows 11 and on Linux with one documented command for each. Origin: brief constraints.
- **OPR-02 [MVP]** CI MUST build the two targets and run the unit tests, the core tests and the oracle tests. It MUST run them on homebrew and public-domain images that the repository can hold. Origin: brief "Test with public-domain and homebrew ROMs".
- **OPR-03 [Scale]** Corpus runs MUST run locally on the owner's machine, because the corpus is not in the repository. Origin: SR-04.
- **OPR-04 [MVP]** Each executable and the README MUST tell the user that output executables contain translated game code and are only for the image owner. Origin: RS Part II D.10.
- **OPR-05 [MVP v0.1]** CI MUST give a failure result if a runtime, core or output link line contains `libatari800` or a different GPL library or object. The oracle harness MUST be an isolated build target. Origin: AR-06, second multi-AI inspection. <!-- AI review 20261205-163343: openai -->
- **OPR-06 [MVP v0.2]** CI MUST give a failure result if an output link line contains the interpreter object (`cpu_interp`). Origin: AR-07, scope record decision 6. <!-- owner decision 6, 2026-12-05 -->

---

## 8. Architectural requirements

- **AR-01 [MVP]** The core (the hardware library, `libsally`) MUST be a library with no platform calls. The platform layer (SDL3) MUST be an isolated module. It MUST be possible for the harness to run the core with no window. Origin: IR-01, FR-26.
- **AR-02 [MVP]** The core MUST update ANTIC, GTIA and POKEY one or more times for each CPU cycle that can change the picture or sound. If not, it MUST give the same result by an exact catch-up method. Origin: RS 3.1.
- **AR-03 [MVP v0.2]** Translated code MUST be a set of block functions that return to one dispatcher. Translated code MUST NOT call other translated blocks as nested C calls that can increase the host stack size without limit. Origin: RS Part I A.1 (vic20recomp).
- **AR-04 [MVP v0.2]** The dispatcher MUST key blocks on address, bank key and code hash (the variant, FR-49). Origin: RS Part I B.4. <!-- owner decision 6, 2026-12-05 -->
- **AR-05 [MVP]** The enhancement renderer MUST read core state and the register log only. It MUST NOT write to core state. Origin: brief "Only the picture and sound output change".
- **AR-06 [MVP]** The license decision is deferred (scope record decision 3). To keep all license selections open, the core, the runtime and the generated code MUST NOT contain code copied or adapted from GPL projects (atari800, Altirra emulator, GPL shaders).

  GPL emulators MAY be used as external test oracles in the test harness, which does not link into output executables. Hardware behavior MUST come from documentation (for example the Altirra Hardware Reference Manual) and from tests. Origin: scope record, first multi-AI inspection. <!-- AI review 20261205-162138: openai -->
- **AR-07 [MVP v0.2]** An output executable MUST NOT contain a 6502 interpreter. The interpreter object MUST NOT be on an output link line. Only the port tool and the tests link the interpreter. Origin: scope record decision 6. <!-- owner decision 6, 2026-12-05 -->

---

## 9. Maintainability requirements

- **MR-01 [MVP]** The 6502 instruction definition MUST be one table or one generator input that makes the interpreter and the translator. Origin: FR-42. <!-- owner decision 6, 2026-12-05 -->
- **MR-02 [MVP]** Each hardware behavior in the core MUST have a comment of the form `HWREF: <document> <section>`. The comment MUST cite the section of the Altirra Hardware Reference Manual or other document that defines the behavior.

  A CI check MUST count core functions with no `HWREF` and report them. Origin: defensive engineering, second multi-AI inspection. <!-- AI review 20261205-163343: openai -->
- **MR-03 [MVP]** Code MUST compile with no warnings at the selected warning level on zig cc, gcc, clang and MSVC. Origin: OPR-01.
- **MR-04 [Scale]** A new cartridge bank-switching type MUST cause changes in one module only. Origin: FR-16.

---

## 10. Testing requirements

- **TR-01 [MVP]** Each 6502 opcode MUST pass a per-instruction test suite that checks registers, flags, memory and cycle count (for example the public single-step 6502 test sets). Origin: FR-20.
- **TR-02 [MVP]** The oracle test MUST compare each frame (pixel-exact, before enhancement) and the memory at set frames for a recorded input session. Origin: brief success "verified frame by frame".
- **TR-03 [MVP v0.2]** Each port MUST pass the co-simulation test. The headless `verify` mode of the translated executable and the development emulator MUST give the same frame and memory hashes. The test uses the capture runs and one more input recording. <!-- owner decision 6, 2026-12-05 --> Origin: FR-42, RS Part I implication 7.
- **TR-04 [Scale]** The project MUST record the Acid800 results for each release. A release MUST NOT have more failures than the previous release. Origin: IR-06.
- **TR-05 [MVP]** Parser fuzz tests MUST run on each image parser for a set time in CI. Origin: SR-01.
- **TR-06 [MVP]** A test MUST NOT count as a pass if it used a stub for the core, the oracle or the compiler. Origin: SUCCESS_CRITERIA 4.

---

## 11. Out of scope and version map

### 11.1 Version map

<!-- AI review 20261205-162138: openai, gemini, xai -->

Each milestone has a gate. The next milestone does not start until the gate passes on actual images with the actual oracle (SUCCESS_CRITERIA section 4).

<!-- owner decision 6, 2026-12-05: map rewritten for the native port. Translation is on the map from v0.2. -->

| Version | Window | Contents | Gate |
|---------|--------|----------|------|
| v0.1 | Foundation: truth | Development emulator, headless: hardware library (ANTIC, GTIA, POKEY, PIA, bus, memory map) plus the interpreter from the micro-op definition. 800 48K NTSC, AltirraOS 800, 8K/16K cartridges, libatari800 oracle harness, determinism. Entry gate E1 to E5 in `tasks/todo.md` | TC-02, TC-01 (headless), TC-03 on the 5 standard cartridges on the development emulator, TC-10 measured, TC-32 inspection |
| v0.2 | Foundation: first native port | Capture (FR-40, FR-46) and translator (FR-41, FR-42, FR-44, AR-03, AR-04) for standard 8K/16K cartridges. Output executable with the hardware library and no interpreter (AR-07, OPR-06). SDL3 window, input, audio, stage 1, register log, port command, Windows and Linux builds | TC-04 at 0 differences. TC-03 of the translated executable on the 5 standard cartridges. TC-14 (no interpreter on an output link line). BC-05, TC-11, TC-15, TC-21, TC-22, TC-30, owner play session on the MVP cartridges |
| v0.3 | Foundation: XEX and capture loop | XEX loader trap (no DOS disk), capture database across runs (FR-48), `sallyport play` (FR-45), missed-code stop with snapshot and `--resume-capture` (FR-47, FR-48), batch mode, XL 64K model, corpus status levels | TC-03 and TC-04 on the MVP reference XEX titles. TC-12 for the MVP reference set. TC-05 levels reported for cartridges and XEX. TC-20 for CART and XEX |
| v0.4 | Breadth: self-modifying code | Operand-dynamic translation and code variants (FR-49), guards (FR-43), corpus statistics of run-time code (TC-13), cross-target build (FR-04) | TC-13 statistics for the MVP reference set and the cartridge and XEX classes. TC-03 and TC-04 at 0 differences on the reference titles that TC-13 shows to have run-time code |
| v0.5 | Breadth | XEGS cartridges, SIO service (SIOV trap), k-file ATR through OS boot, 130XE, PAL | TC-03 and TC-04 on the Scale reference titles of these classes |
| v0.6 | Breadth | Read-only bootable ATR, serial bus mode for custom loaders | Same, for bootable ATR |
| v0.7 | Breadth | CAS and BASIC titles | Same, for CAS and BASIC |
| v0.8 | Breadth | DOS-file ATR, disk write overlay, user-supplied OS file, OS-B class | Same, for OS-B and write classes |
| v1.0 | Breadth end | All classes above on the two targets | Section 1 and 2 criteria for Scale |
| v1.x | Beauty | Stage 2, stage 3, multi-disk, paddles, lightgun and other cartridge types | vNext criteria |

All milestones from v0.2 gate on the translated executable, not on the development emulator. Each port must pass co-simulation (TC-04) and oracle frame match (TC-03 or TC-05). <!-- AI review 20261205-163343: openai, gemini --> <!-- owner decision 6, 2026-12-05 -->

### 11.2 Out of scope

| Item | Reason | Re-entry point |
|------|--------|----------------|
| Atari 2600, 5200, 7800 | Brief | A new project |
| macOS, ARM64, web output | Not in brief | After v1.0, owner decision |
| Atari ROMs that the tool ships or downloads | Brief, copyright | Never |
| Cheats, trainers, logic changes | Brief "logic stays exact" | Never |
| AI-generated art | VISION 6 | Owner decision |
| A license decision | Owner: "DONT WORRY ABOUT LICENSES NOW" | Before the first public release |
| Network play, achievements | Not in brief | Owner decision |
