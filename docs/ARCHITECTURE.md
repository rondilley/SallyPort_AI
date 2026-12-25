# SallyPort - Architecture

**Author:** Ron Dilley (with design work by Claude)

**Date:** 2026-12-05

**Status:** Native port, no embedded emulator. The hardware library, the translator, the runtime and the port tool operate on Windows and Linux. The Android target (A1) operates from 2026-12-13. Milestone v0.4 is in progress. Section 18 shows the subsequent milestones.

**Companion documents:** [`VISION.md`](VISION.md), [`REQUIREMENTS.md`](REQUIREMENTS.md), [`SUCCESS_CRITERIA.md`](SUCCESS_CRITERIA.md)

This document tells *why* each primary design decision is as it is. Code-level instructions go in module headers. Each section gives the decision, the alternative, the reasons, and how the decision can be incorrect. Requirement IDs (FR-nn and others) refer to REQUIREMENTS.md.

---

## 1. The shape of the system

SallyPort is two programs that share one library.

- **The port tool** (`sallyport`, a C command-line program) reads an image and finds the correct machine settings. It runs the game in its development emulator to capture the code that runs. It translates that code to C, and it starts zig cc to compile and link one executable.
- **The output executable** (one for each game and each OS) contains the translated program, the dispatcher, the hardware library, the embedded image, the replacement OS images and the SDL3 platform layer. It contains no 6502 interpreter (AR-07).
- **The hardware library** (`libsally`, folder `core/`) is the cycle-accurate Atari machine without a CPU interpreter. It has the bus, the 64-bit cycle counter and the memory map. It also has ANTIC, GTIA, POKEY, PIA, the event queue, the register log and the OS service traps. The two programs link it.

The port tool also links the interpreter (`core/cpu_interp.c`). The hardware library plus the interpreter is the **development emulator**. The port tool uses it for the settings probe, the capture, the co-simulation reference and `sallyport play`.

The interpreter does not link into an output executable. A local CTest link-line check enforces this (AR-07, OPR-06, TC-14).

A third program, **the oracle harness** (`sp-oracle`), links `libatari800` (GPL) for tests. It does not link into an output executable (AR-06).

**Translation is the product.** On 2026-12-05 the owner rejected the earlier hybrid design (an emulator with optional translation). The executable runs the game as native code. If it gets to code that the port tool did not capture, it stops with a clear error (section 6).

SallyPort is different from a general emulator because each output is one game, translated and examined for that game. The output has no CPU emulation. The per-scan-line register log is also available to the renderer.

SallyPort is different from a static recompiler because it does not find the code from the file. The capture runs the game in a cycle-accurate development emulator. Thus it sees code that loaders and decompressors write to RAM. The translated code does the same bus accesses at the same cycles as the interpreter, because the two come from one micro-op definition (section 3).

```mermaid
flowchart LR
    Image[User image]
    Rec[Input recordings]
    subgraph PortTool
        Tool[sallyport CLI]
        Dev[Development emulator]
        Cap[Capture database]
        Xlate[Translator]
    end
    Lib[libsally hardware library]
    Interp[Interpreter tool only]
    Gen[Generated C]
    CC[zig cc]
    RT[Prebuilt runtime libs]
    Exe[Game executable]
    Oracle[sp-oracle harness]
    Lib800[libatari800]
    Image --> Tool
    Rec --> Dev
    Tool --> Dev
    Dev --> Lib
    Dev --> Interp
    Dev --> Cap
    Cap --> Xlate
    Xlate --> Gen
    Gen --> CC
    RT --> CC
    Lib --> CC
    CC --> Exe
    Oracle --> Lib800
    Oracle --> Dev
```

In the executable (no interpreter):

```mermaid
flowchart TB
    Platform[SDL3 platform layer]
    Disp[Dispatcher and guards]
    Prog[Translated program]
    Stop[Missed code stop and snapshot]
    Bus[Bus and memory map]
    Antic[ANTIC]
    Gtia[GTIA]
    Pokey[POKEY]
    Pia[PIA]
    OS[AltirraOS image as data and traps]
    Media[Embedded image as data]
    Log[Register log]
    Render[Renderer stage 1]
    Platform --> Disp
    Disp --> Prog
    Prog --> Disp
    Disp --> Stop
    Stop --> Platform
    Prog --> Bus
    Bus --> Antic
    Bus --> Gtia
    Bus --> Pokey
    Bus --> Pia
    Bus --> OS
    OS --> Media
    Gtia --> Log
    Antic --> Log
    Log --> Render
    Render --> Platform
    Pokey --> Platform
```

---

## 2. Decision: native translation on a cycle-exact hardware library

**Decision.** Each executable runs the game as native code. This code is the translation of all 6502 code that the port tool captured. A cycle-exact hardware library gives the bus, the chips and the timing.

The core stays the source of truth for timing. In this design, "the core" is the hardware library plus the shared micro-op definition (section 3). The interpreter and the translated code use the two, thus they give the same cycles.

**Alternative 1.** An embedded emulator: the executable holds the core with its interpreter, and translated blocks only make it faster (the earlier "hybrid" design). The owner rejected it: "I dont want to run an emulator embedded in an executable."

**Alternative 2.** Static-only recompilation from the file, with no capture (the first plan for the project). It cannot see code that the game loads or writes at run time.

**Alternative 3.** Frame-level or line-level timing in the translated code: run the code for a frame, then draw the frame. It does not show mid-line register changes, DLI timing and WSYNC (section 4). The owner selected cycle-exact timing, thus SallyPort rejects this alternative.

**Why.**

1. The exact cycle of each CPU bus access controls the Atari display effects:
   - ANTIC DMA removes cycles from the CPU.
   - WSYNC stops the CPU until cycle 105.
   - DLIs start at set cycles.
   - GTIA writes have their effect at a set color clock.

   Translated code must keep all of this, thus it cannot remove the cycle-level model. Thus the hardware library must be there and be correct first. The interpreter in the development emulator lets SallyPort make the hardware library correct before the translator is available (v0.1).
2. Most of the corpus loads code at run time. Only a capture from a run sees that code. The capture database, operand-dynamic translation and code variants process it (section 6).
3. Prior work agrees. Kelley (2013) did not accept pure static recompilation. NESRecomp (2026) changed its only backend to generated code for each cycle (A.6). SallyPort uses the same form: generated code that does a bus access for each cycle.

**How it can be incorrect.**

- The capture can miss code that a player gets to subsequently. With no interpreter, the executable cannot continue. **Mitigation:** the missed-code stop writes a snapshot, and `--resume-capture` adds the missed code and builds the executable again (section 6). TC-12 counts the rounds that are necessary for each reference title.
- The executable can be too slow on a low-end PC, because each instruction does a bus access for each cycle. **Mitigation:** TC-10 measures the hardware library with the interpreter at v0.1. Translated code does not decode opcodes, thus it can be faster than the interpreter. NFR-01 applies to the executable.

A 1.79 MHz 6502 with chip models is a small load on a modern x86-64 CPU. The f64OS NASM core used 2.4 ms for each frame in QEMU with no KVM (sibling project measurement). This shows that there is a large margin.

---

## 3. Decision: one micro-op definition, two users

**Decision.** Each 6502 opcode is a list of bus-cycle micro-ops in one C header (`core/cpu_ops.h`, X-macro form). The definition has two users (MR-01, FR-42):

- The interpreter (`core/cpu_interp.c`) goes through the list one step at a time. It runs only in the development emulator and in tests. It does not link into an output (AR-07).
- The translator emits C that uses the same micro-op macros in the same sequence. This C runs in the executable.

**Alternative.** A hand-written interpreter, and a different code generator with its own instruction semantics.

**Why.**

1. Two definitions become different after some time. The co-simulation test (TC-04) finds these differences, but one definition prevents most of them. NESRecomp generates its interpreter and its translator from the same templates for this reason. TC-04 is mandatory for each port, thus each port compares the two users.
2. A micro-op for each bus cycle is the unit that the Atari timing must have (section 4). Each micro-op does one bus read or one bus write, and it moves the machine forward by one cycle. This includes the dummy reads and the double writes of read-modify-write instructions. These are important when the target is a hardware register.
3. The translator gets speed from the values that it can set at generation time (the opcode, the addressing mode, constant operands, the next PC). It does not get speed from different semantics.
4. The executable must not contain the interpreter. Thus `cpu_ops.h` must not use interpreter state. The translated code includes `cpu_ops.h` and the hardware library headers, not `cpu_interp.c`.

**How it can be incorrect.** X-macro code can be hard to read and to debug. **Mitigation:** a small generator test prints the micro-op list of each opcode. TC-02 compares each opcode with the public per-instruction test set (the SingleStepTests 65x02 "6502" set, which records each bus cycle). At v0.1, make sure of the set and its coverage of the NMOS undocumented opcodes.

---

## 4. Decision: a bus-driven timing model with lazy catch-up

**Decision.** The machine has one 64-bit cycle counter, and the CPU controls time. Each micro-op sends its access to the bus, and the bus moves the counter forward. The other chips catch up at three times: when the CPU accesses them, at line boundaries, and at scheduled events. (AR-02.)

These rules are in the hardware library. They apply equally to the interpreter in the development emulator and to the translated code in the executable. The two do their bus accesses through the same bus functions (section 3).

**Alternative 1.** Move all chips forward on each cycle. **Alternative 2.** Run the CPU for a full scan line, then the video for the line (line-based emulation).

**Why.**

1. A step of each chip on each cycle is correct, but it uses time on hardware that does no work. Line-based emulation is fast. But it does not correctly show mid-line register changes and exact DLI and WSYNC timing, and the corpus must have these.
2. Lazy catch-up gives the cycle-level result at a lower cost. The result is the same if each chip is at the current cycle before a CPU access to that chip. Each chip must also be at the current cycle before an event that changes the CPU state (an interrupt).

**Mechanism.**

The rules below refer to the Altirra Hardware Reference Manual (HRM), 2026-01-02 edition. Each rule gets a `HWREF` comment in code (MR-02).

- **ANTIC DMA stops the CPU on all cycles.** ANTIC is the only other bus master. It stops the 6502 "whenever it needs access to the memory bus for DMA or memory refresh" (HRM chapter 2). The 400 and 800 use an NMOS 6502 with external halt circuits. Subsequent models use the 6502C, which has the HALT logic built in (HRM chapter 3). Thus the steal map applies to read cycles and write cycles equally.

  The HRM does not say directly that the CPU stops on a write cycle. The Altirra source and the HRM DMA charts agree with this rule.

  Before each CPU bus cycle, the bus looks at the map. If ANTIC owns the cycle, the counter moves to the next free cycle, and the CPU cycle occurs there.

  Exception: playfield DMA cycles at cycle 106 or after are "virtual DMA". They do not stop the CPU. But ANTIC reads the data bus on these cycles and uses the value as playfield data (HRM 4.7 and 4.14).

  (The first draft of this document said that only read cycles stop. That is the rule for RDY, which WSYNC uses. It is not the rule for DMA. Two reviewers found the error.)
- **ANTIC fetches occur in cycle sequence, before subsequent CPU cycles.** ANTIC reads the display list, screen memory, character data and player/missile data on its DMA cycles. Before the bus does a CPU access at cycle c, ANTIC catch-up does all DMA fetches at cycles before c. It keeps the bytes in its line buffers (the character name buffer of a mode line, the playfield shift data, the player/missile graphics latches).

  Thus a CPU write to screen memory at cycle c does not change a byte that ANTIC fetched before. GTIA catch-up does not draw earlier pixels from current memory. GTIA draws only from data that ANTIC fetched before. (Gemini found this "time travel" defect in the first draft.)
- **The steal map.** At the start of each scan line, ANTIC makes a 114-entry map from these inputs (HRM 4.11 to 4.14):
  - The display list mode, and if the line is the first line of its mode line.
  - The display list fetch at cycle 1, and the LMS or jump address fetch at cycles 6 and 7.
  - The playfield width.
  - The horizontal scroll.
  - The player/missile DMA. It occurs only on scan lines 8 to 247.
  - The refresh DMA.

  The CPU can change the map in the middle of a line. A DMACTL or HSCROL write changes the playfield start and stop limits (HRM 4.11). A change of player/missile DMA has an effect 2 cycles after the write (HRM 4.13). Thus the map is a start value. A write to DMACTL or HSCROL makes ANTIC calculate the rest of the line again.

  When playfield DMA blocks a refresh cycle, the refresh occurs on the next free cycle. Only one refresh cycle can wait at a time. ANTIC drops the other blocked refresh cycles (HRM 4.14).
- **WSYNC uses RDY, not HALT.** A write to WSYNC pulls RDY low, which "causes it to extend the next read cycle until RDY goes high again" (HRM 4.9). The rules (HRM 4.9):
  - A write at cycle 103 or before stops the CPU until cycle 105 of the current line. A write at cycle 104 or after stops the CPU until cycle 105 of the next line.
  - One more cycle goes by after the write, and then the CPU stops. If that cycle is free, the CPU does the first cycle of the next instruction. Thus that instruction seems to start at cycle 104.
  - If DMA uses the cycle after the write, the next instruction starts at cycle 105. If playfield DMA uses cycle 105, the restart moves by one cycle. If refresh DMA uses cycle 105 or 106, the restart moves by one or two cycles.
  - A read-modify-write instruction (for example INC WSYNC) writes two times. The 6502 does not respond to RDY on a write cycle. Thus the second write occurs at all times, and the next instruction starts at cycle 105.

    The two writes must occur by cycle 103. If they occur at cycles 103 and 104, the next instruction starts at cycle 105, but its second cycle waits until cycle 105 of the next line.
  - If an NMI comes near the start of the WSYNC write instruction, the CPU waits on the interrupt sequence, not on the next instruction (HRM 4.9).
  - Thus WSYNC is a stall condition in the CPU. The CPU does its current read cycle again and again until the restart cycle. WSYNC does not put a new value in the counter, and it does not move the counter back.
- **GTIA.** Each write to a GTIA register goes to the register log with its line and color clock. Before GTIA applies the write, it renders the line from the data that ANTIC fetched, up to the current color clock. The delay for each register is a table in `core/gtia.c`, from HRM 6.10 table 18.

  Some PRIOR bits have a range, not one value. The owner selects one value for each range to agree with the oracle. A GRAFPn write has an effect only at the next object trigger.
- **POKEY.** POKEY keeps its own counters in cycles. It catches up on each access and at the end of each line. Timer IRQs and keyboard IRQs go into the event queue with their exact cycle. The HRM gives a minimum delay of 2 to 3 unhalted cycles from the IRQST signal to the CPU response.
- **Console keys and Reset.** START, SELECT and OPTION are GTIA inputs (the CONSOL register, $D01F). The keyboard matrix is POKEY. On the 800, the Reset key causes an NMI through ANTIC (RNMI). On the XL and XE, the Reset key asserts the system reset line (HRM 2.4 and 4.8). (Gemini found that the first draft put the console keys in the incorrect chip.)
- **Events and interrupts.** The event queue holds the next event cycle (DLI, VBI, POKEY IRQ, serial events). The CPU polls the interrupt lines at the point in each instruction where the 6502 polls them. The micro-op list marks that point. The CPU accepts interrupts only at instruction boundaries.

  The special cases in HRM 3.4 and 4.8 are also rules:
  - The delay after CLI and PLP, and SEI after the acknowledge.
  - The delay of a taken branch.
  - An NMI that replaces an IRQ or BRK sequence.
  - An NMI that the CPU does not accept when an IRQ starts at cycle 4.

**Catch-up invariants.** These invariants are tests in `tests/core/`:

1. A read of a register that the CPU can see does not give chip state that is older than the current cycle.
2. The CPU does not read an interrupt line before the chip that drives that line is at that cycle.
3. The CPU does not read a collision register before GTIA draws up to the current color clock.
4. The core does not read a POKEY timer, IRQ or audio state before its cycle.
5. A CPU write to memory does not occur before ANTIC does all DMA fetches at earlier cycles.
6. WSYNC stalls and DMA stalls do not skip a pending side effect of a chip.

**HRM check.** Each rule above was compared with the HRM text before the core code started. Each core function that models hardware has a `HWREF` comment with its HRM section (MR-02).

**How it can be incorrect.** A catch-up path can miss a side effect that a step on each cycle shows. **Mitigation:** the invariants above, Acid800 (TC-06) and the oracle (TC-03).

---

## 5. Decision: the frame buffer format agrees with the oracle

**Decision.** The hardware library writes a frame buffer of 8-bit GTIA color indexes (hue in the high 4 bits, luminance in the low 4 bits). The resolution is hires (one pixel for each half color clock). Its size and display area are the same as the `libatari800` screen buffer (atari800 uses 384 x 240. At v0.1, make sure of this value in `screen.h`). Palette conversion occurs after the compare, in the renderer.

**Alternative.** An RGB frame buffer.

**Why.**

1. A compare on indexes is exact, and the palette settings do not change it (SUCCESS_CRITERIA "Frame match").
2. The enhancement stages use the indexes and the register log, not RGB.

**How the frames align.** SallyPort (the development emulator or the translated executable) and the oracle start from a cold boot. A frame ends at the same scan line in the two (the line where `libatari800_next_frame` gives control back). Measure this line one time at v0.1, and set it as a constant in `harness/align.h`.

**Frame compare.** The oracle compare uses these items:

1. The oracle build: the exact atari800 release tag or commit, the build flags, and the SHA-256 of the AltirraOS and Altirra BASIC images in it. "7.2.x" is not sufficiently accurate for frame identity.
2. The screen buffer API and format of `libatari800` (pointer, width, height, bytes for each pixel, meaning of the palette index).
3. The display area: the color clocks and scan lines that the 384 x 240 buffer (to examine) covers, for NTSC and PAL. The full line is 228 color clocks, thus the buffer is a crop. The hardware library renders the same crop for the compare.
4. The frame-end scan line.
5. The policy for artifact colors and GTIA mode changes. Compare the indexes as GTIA gives them. Artifacting is a renderer effect, and it is not part of the compare.
6. What to compare when atari800 and Altirra do not agree (SUCCESS_CRITERIA oracle disagreement policy).

`libatari800` is the regression oracle and the corpus oracle. It is not the hardware specification. Hardware behavior comes from the HRM and Acid800 (MR-02, IR-06).

**How it can be incorrect.** atari800 can draw some edge conditions with simplifications that are different from hardware (artifact colors, GTIA mode changes in a line). **Mitigation:** the oracle disagreement policy (SUCCESS_CRITERIA definitions) sends these conditions to Altirra.

---

## 6. Decision: the capture-driven translator with variants, guards and a missed-code stop

**Status.** The translator is the product, from v0.2 (FR-40 to FR-44, FR-46). The capture database and the missed-code loop come at v0.3 (FR-45, FR-47, FR-48). Operand-dynamic translation, variants and page-version guards come at v0.4 (FR-43, FR-49).

**Decision.** The port tool runs the game in the development emulator (the capture, FR-46). It records each basic block that runs, with its address, bank key and code bytes (DR-03). The translator generates one C function for each block.

At run time, a dispatcher runs a translated block only if its guard passes. If no translated variant agrees with the code bytes in memory, the executable stops with a clear error (FR-47).

**Alternative 1.** Static disassembly from the file. It cannot see run-time code. **Alternative 2.** Translation with an interpreter for missed code (the earlier hybrid design). The owner rejected it, because that interpreter is an embedded emulator.

**Why capture-driven.** The capture sees the code that runs. This includes code that a loader or decompressor wrote to RAM (apple2recomp and GB Recompiled precedent).

**Capture.** The port tool runs the image in the development emulator with these inputs:

- Attract mode (no input).
- The class input scripts and seeded random input (FR-46).
- Input recordings that the user supplies, or records with `sallyport play` (FR-45). `sallyport play` opens an SDL window in the tool, where the owner plays the game in the development emulator. The tool records the session as an input recording.

During each run, the capture records these items:

- Each basic block that runs: its address, bank key and code bytes.
- Each write to a byte that a captured block uses as code.
- Each target of an indirect jump, RTS, RTI and interrupt vector.

**Capture database (FR-48).** Captures go into one database for each image, with the image SHA-256 as its key (`<out>/.sallyport-capture/<image SHA-256>.db`). This is in the output folder (SR-09), and the tool does not delete it after a port. Each run adds to the database, and no run removes data. The translator uses the union of all runs.

**OS and BASIC code.** The AltirraOS and Altirra BASIC code goes through the same capture, because it is 6502 code too. These ROMs are fixed and known. Thus the tool can also translate the full ROMs statically, one time, and keep the result with the pinned images (section 7).

**Block model.**

- A block starts at a PC that the capture saw as a target of a jump, branch, RTS, RTI or interrupt. It ends at one of three points:
  - The next control transfer.
  - A write to a page that the code of the block occupies.
  - A length limit of 64 instructions.
- Each block is a C function `uint16_t blk_<bank>_<addr>(Machine *m)`. Its result is the next PC. Translated blocks do not start other translated blocks. All control goes back to the dispatcher (AR-03). This keeps the host stack flat, and it lets the dispatcher accept interrupts.
- Each instruction in a block is the same micro-op macro sequence as in the interpreter. Each bus access moves the cycle counter through the hardware library, as in the interpreter. After each instruction, a boundary check (`if (m->cycle >= m->next_event) return pc_next;`) stops the block when an event is due. Thus interrupts occur at the same cycle as in the interpreter (FR-44).
- When the dispatcher accepts an interrupt, it does the interrupt sequence through the hardware library. Then it starts the translated handler at the address in the vector.

**Bank key (AR-04).** The key is the address plus the machine state that selects the memory at that address. That state is the cartridge bank for $8000 to $BFFF. It is also the PIA port B bits that select the XL OS, BASIC and the 130XE extended bank. The dispatcher calculates the key from the current memory map only when the map changes (a bank write). It does not calculate the key on each lookup.

**Operand-dynamic translation (FR-49).** A frequent type of self-modifying code changes only the operand bytes of an instruction (for example, the address of an `LDA abs` instruction in a loop). The capture can show writes only to the operand bytes of an instruction. Then the translator emits code that reads the operand from memory at run time. One translation then covers all operand values. The guard of the block does not compare these operand bytes.

**Code variants (FR-49).** The capture can show different code bytes at one address (loaders, overlays, decompressed code). For each different byte pattern, the translator emits one variant. The key of a variant is the address, the bank key and a hash of its code bytes.

**Guards (FR-43).** Each 256-byte page of the address space has a version counter. Each CPU write and each loader or SIO write to a RAM page increases the counter. Each translated block records the pages that it occupies (one or two). At run time, each block keeps a copy of the page versions from its last byte check. The dispatcher does these steps on block entry:

1. If the current versions are equal to the cached versions, the block runs.
2. If not, the dispatcher compares the bytes of the block in memory with the bytes that it translated (approximately 200 bytes at the maximum). It does not compare operand-dynamic bytes.
3. If the bytes agree, the dispatcher updates the cache and runs the block. If not, it tries the other variants for that address and bank key. If no variant agrees, the executable does the missed-code stop.

ROM pages do not change version, thus their check is one compare. This design uses dirty state in the emulated memory map, not a per-block hash on each entry.

Before v0.4, there are no page versions. Then the dispatcher does the full byte compare on each entry to a block in RAM. This is slow, but it is correct.

**Code in page 0 and page 1.** Code in zero page or in the stack page increases its page version on almost each instruction. The translator translates code in these pages too, but only with operand-dynamic or variant handling.

**Self-modifying code in a block.** A write micro-op that hits a page of the current block sets a flag. The block stops after that instruction. The dispatcher then does the guard check again, and it selects a variant again if the write changed an opcode.

**Missed-code stop (FR-47).** The executable can get to code that the port tool did not capture. This is a PC with no translated block for its bank key, or code bytes that agree with no variant. The executable then does these steps:

1. It stops the machine at the instruction boundary.
2. It shows a window message that gives the name of the report file.
3. It writes a report to its user data folder (SR-03). The report holds the PC, the bank key, the code bytes, the frame number and a full machine snapshot (RAM, hardware library state, cycle counter).

`sallyport port --resume-capture <report>` loads the snapshot into the development emulator. It captures from that point, with more input if the user gives it. It adds the result to the capture database and builds the executable again. The tool parses the report as untrusted input, and it makes sure of all lengths (SR-01).

The port report gives the coverage: the captured blocks, the variants and the known missed entries. This replaces the FR-47 rule of the hybrid design ("translation must not block a port") and its interpret-only path.

**Co-simulation in the port (TC-04, mandatory).** The port tool runs each capture recording and one more recording in two configurations:

- In the development emulator.
- In the headless `--verify` mode of the built executable (`game --verify <recording>`), which prints frame hashes and memory hashes.

The two hash lists must agree. If they do not agree, the port stops with an error, and the port report gives the first difference. A cross-target build (for example a Linux output on a Windows host) cannot run on the host. Thus the port report marks it "not verified on target", unless the user runs the `--verify` mode on the target.

**The v0.2 code (2026-12-06).** The v0.2 translator (`tool/sallyport.c`) is different from the block model above in these items:

- **One C function for each 256-byte page, not for each block.** The function `pg_XX` has a `switch` on the PC with one label for each translated instruction. A transfer to an address in the same page is a `goto`. A transfer to a different page returns to the dispatcher. No translated function calls a different translated function, thus AR-03 is satisfied.
- **The boundary check.** After each instruction, the check `SP_GEN_STOP` returns to the dispatcher in four conditions: an NMI or an IRQ is pending, the CPU is halted, a WSYNC repoll is due, or the frame is complete. The dispatcher then does the same steps as the interpreter loop. Thus interrupts occur at the same instruction boundary (FR-44).
- **The bank key (AR-04) is always 0.** v0.2 supports only standard 8K and 16K cartridges, which have no banks.
- **Banks from v0.5 (2026-12-20).** The bank key is not in the capture data. The translator uses the bank state that the hardware library has at run time:
  - **XEGS cartridges (FR-12).** ROM bytes cannot change. Thus the tool translates each 8K bank of the image, not only the captured banks (the ROM scan). Page XX of bank K is the function `pgKkk_XX`, and the dispatcher selects it from the table `pgK_XX[b->cart_bank]`. The last bank at $A000 does not change. Thus a missed bank is not possible.
  - **130XE extended RAM (FR-25c).** The extended banks are RAM. The guard for RAM code reads the opcode from the byte that the CPU sees (main RAM or the selected extended bank, the macro `SP_RAM`). A different opcode in a different bank is one more variant (FR-49). Thus a bank switch can cause a missed-code stop, but not an incorrect result.
  - The capture database file of a 130XE port has the suffix `-130xe`. The file format does not change.
- **The guard for RAM code.** Each translated instruction in RAM compares the opcode in memory with the captured opcode. If they are different, the executable does the missed-code stop. From v0.4, a RAM address with more than one captured opcode gets one variant for each opcode (FR-49). A switch on the opcode in memory selects the variant. The operand bytes are read from memory at run time, so the guard compares only the opcode, and there are no page-version counters (FR-43).
- **The ROM scan.** ROM bytes cannot change. Thus the tool translates an instruction at each ROM address, after the capture and the static flow. A data byte that the tool translates has no effect, because the CPU does not run it. Then only RAM code can cause a missed-code stop.
- **Why the ROM scan.** The owner found the problem with Defender: a jump table got to ROM code at $B485, which the capture and the static flow did not find. The cost of the ROM scan is a larger generated C file (Defender: 26704 instructions, not 7633) and a longer compile.
- **The RAM scan.** The tool also translates an instruction at each RAM address of the pages that have captured code or XEX data. The opcode comes from the RAM at the end of the attract run, where the game code is after a move (not pages 0 and 1). The guard for RAM code stops each translation that has a different opcode at run time. Thus an incorrect guess causes a missed-code stop, not an incorrect result. The option `--no-rom-scan` stops the two scans and the RAM flow.
- **The RAM flow.** A game can put different code into the same RAM at different times. At each 30 frames of a capture run, the tool follows the branches, jumps and calls that the run did not use. It uses the RAM bytes of that time.
- **Code that the game changes.** Bosconian writes an `RTS` on top of an instruction, calls that code, and then puts the instruction back. The address comes from a table. Thus each page of RAM code has one shared translation of `RTS`, and each guard that finds an `RTS` in RAM goes to it. When known code loads a constant and stores it at the address of a known instruction, the constant also becomes a variant.
- **The exploration (`--explore-rounds`).** Input that starts at power-on does not get to the subsequent levels. In each cycle, 16 worker processes play from saved states and keep each state that has new code or a new combination of slow RAM values. The best states go to the next cycle.
  - One branch in three first changes RAM values that the game reads, for example a level or an object type. The code of such a branch becomes only guarded translations. It does not go into the capture database.
  - The gap of a cycle is the count of instructions that ran and that had no translation before the cycle. In the log and the options, the name of a cycle is `round`. The exploration ends after a minimum of 6 cycles, with a gap of 0 in the last two. If it does not get there, the report has a warning.
  - If the CPU halts, the tool does not count the last code of that branch. It saves the state and the input as `crash_*.sprep` and `crash_*.rec` in the work folder.
- **The limit.** A gap of 0 is a good sign, not proof. A game can make code in RAM that no run and no rule found. Then the executable does the missed-code stop.
- **The capture data (DR-03)** goes into `<out>.work/capture.txt`: blocks with start, length, code bytes, hash, execution count and first frame, then the writes to code bytes and the indirect targets. The capture database (FR-48) comes at v0.3.
- **Key capture (FR-59, `tool/keys.c`).** One capture run presses each Atari key. The tool examines the bus cycles of each instruction that is not in the OS ROM. The game reads the keyboard if such an instruction reads one of these:
  - KBCODE
  - SKSTAT, while a key is down
  - CH or BRKKEY, after the OS put a key or Break there

  This also finds a read through a pointer (Miner 2049er). A list of the instructions with a keyboard address does not show such a read.

  If the game reads the keyboard, the tool loads saved machine states. From each state it runs 90 frames for each key press. It stops when two rounds one after the other find no new instruction, or when it used all states. TC-04 does not do these short runs. It does three full recordings with key presses, and the capture does not use the third one.
- **Co-simulation.** The port runs the attract mode, a scripted run, each user recording and 4 seeded random runs. It also runs one more seeded run that the capture does not use. If a hash is different, the tool writes the executable and the report, and it gives exit code 3.

**How it can be incorrect.**

- The translated code can be slower than the CPU budget, because each instruction uses the bus for each cycle. **Mitigation:** TC-10 and TC-11 measure the executable against NFR-01. The generator can fold the steal-map lookup for runs of cycles on one line where the generator knows the map. But it does this only after TC-04 passes with the simple form.
- The capture can miss code that a player gets to. **Mitigation:** more capture runs, `sallyport play`, the missed-code stop and `--resume-capture`. TC-12 counts the rounds for each reference title.
- Code in page 0 or page 1 can cause a byte compare on almost each block entry. **Mitigation:** operand-dynamic handling removes most compares. TC-13 measures the cost at v0.4.
- Code that changes its opcodes, not only its operands, can make a large number of variants (for example code that a game generates). **Mitigation:** the SR-07 quotas stop the port with a clear message, and the port report gives the addresses. Section 19 keeps this as an open question.

---

## 7. Decision: AltirraOS code is translated, with traps for OS functions

**Decision.** The executable embeds the AltirraOS ROM image (800 build for the 800 model, XL build for XL and XE models). It also embeds Altirra BASIC when the title must have BASIC. The images stay in the executable as data.

The port tool captures and translates the OS code as it does game code. The full OS and BASIC ROMs are fixed and known, thus the tool can also translate them statically (section 6). Native functions attach by **PC traps**, not by ROM patches. (FR-30, FR-31, IR-05.)

**Alternative 1.** High-level C replacements for all OS functions. **Alternative 2.** Patch the OS ROM with escape opcodes, as atari800 does.

**Why.**

1. The OS code of the replacement OS keeps the OS behavior that games use. This includes the undocumented behavior that AltirraOS copies.
2. PC traps keep the ROM bytes unchanged. Patched bytes cause a bad XL OS checksum, and the OS then goes to self-test (f64OS lesson). Patched bytes also change the data that a game reads if it reads the OS.

**Trap mechanism.** Each page has a "has trap" bit. The dispatcher (in the executable) can start a block on a page with the bit set. The interpreter (in the development emulator) can fetch an opcode from a page with the bit set. Then each looks for the PC in a small trap table.

A trap runs native code that changes the machine state (registers, memory, cycles). Then execution continues at the address that the trap gives. Pages with no trap have no added cost.

**Traps that SallyPort uses.**

- **SIOV ($E459) disk and tape service (FR-31).** The trap reads sectors from the embedded ATR, or records from the embedded CAS. It writes the result where the OS looks for it. This includes the STATUS byte at $0030 and Y (f64OS lesson: AltirraOS reads $0030).

  It moves the cycle counter forward by the same time as the SIO patch of the oracle. Thus frames and memory stay the same after a load.

  The v0.5 entry gate measures the atari800 patch timing (cycles from the SIOV entry to the exit, for each command). Section 12 records the value.

  A time model of a physical drive is a different setting for serial bus mode. (Gemini: a difference of one cycle here causes the compare to show a difference.)
- **XEX loader (FR-33).** This is not an OS trap, but a native loader state machine. It loads each segment into memory. A segment can set INITAD. Then the loader pushes an address onto the stack that points to a trap page, and it starts the INIT code.

  When the INIT code ends, it goes to that trap, and the trap continues the load. After the last segment, the loader jumps to RUNAD. This copies the DOS loader behavior without a DOS disk.
- **Serial bus mode (FR-32).** Some titles use their own serial code. For these titles, the SIOV trap is off. The hardware library then models the POKEY serial port, the PIA command line and a disk drive with its timing. The settings probe (section 9) selects the mode.

**The v0.5 code (2026-12-20).** `runtime/sp_sio.c` is the SIOV service. The port tool, the harness and each output executable compile the same file.

- It operates only when the PC is at SIOV, the OS ROM is mapped at $E400, and no interrupt is pending. After the service, the CPU does one RTS from SIOV. Thus the service costs the cycles of one RTS and no other time.
- This is the behavior of the oracle disk SIO patch (Altirra 4.40, `siomanager.cpp` and `disk.cpp`, read as an oracle only). The service writes the same POKEY registers, OS variables, registers and flags as that patch. Drive 1 gives the read, status, put and write commands. Put and write give status $90 (the disk is read-only). A sector that is not on the disk gives NAK ($8B). A different device gives a timeout ($8A).
- The v0.5 entry gate measurement of the atari800 timing is not necessary: Altirra is the arbiter (section 12), and its patch has zero emulated time.
- The disk is write-protected: the port does not change the image. The oracle runs with `/bootro`, thus a write gives status $90 on the two sides.
- The status command gives the state of the oracle drive: the FDC status ($DF after a cold reset, $FF after a good read, $BF after a write), the error flag of the last command, and the motor bit. A read or a write starts the motor, and it stops after 3.06 s. Karateka shows the status bytes on its title screen. Thus TC-03 found a difference when the FDC status was always $FF.
- Not modeled: the serial SIO path of Altirra when the I flag is set or when the buffer is on TIMFLG. Also, the motor stops on an exact cycle, but Altirra stops it on a line boundary. Section 19 keeps these as open questions.

**The v0.2 code (2026-12-07).** The owner told Claude to port Joust, which the corpus has only as XEX and ATR files. Thus the XEX loader (FR-11, FR-33) is in v0.2, before the v0.3 milestone. `runtime/sp_xex.c` has the loader. The port tool (with the interpreter) and each output executable (with translated code) compile the same file.

- **Start of the load.** The machine is the 800 48K with no cartridge. The AltirraOS cold start opens the screen and then starts the disk boot at DSKINV ($E453), at frame 21. The boot trap is at DSKINV.
- **Boot variables.** The trap first sets the values of a disk boot that worked: BOOT? ($09) = 1, COLDST ($0244) = 0, and DOSINI ($0C) at the first RTS byte of the OS ROM. Joust sets DOSINI to its init code and then jumps to the OS warm start.

  The OS warm start calls DOSINI only if BOOT? bit 0 is set, and it does a cold start if COLDST is not 0.
- **Segments.** The trap writes each segment directly into RAM, with no bus cycles. After a segment that writes INITAD ($02E2), it pushes a return address to $E000 (the OS character set, never code) and starts the INIT code. The trap at $E000 continues the load. After the last segment, the trap jumps to RUNAD ($02E0), or to the start of the first segment if no segment wrote RUNAD.
- **The same boundary.** The trap runs after the WSYNC repoll and the interrupt checks, before the opcode fetch, in the interpreter step and in the dispatcher. In the generated page functions, a trap address goes back to the dispatcher when the trap applies, and no `goto` or fall-through gets to it directly. TC-04 shows that the two paths agree.
- **Limits.** Each segment must be in $0000-$BFFF. An ATR or CAS image gives an error. The load takes no time, thus the frames after the load are not the frames of a DOS load. For TC-03, the oracle must load at the same frame (section 19, question 16).

**Source of the OS images.** The tool pins the exact AltirraOS and Altirra BASIC images that `libatari800` uses as its built-in ROMs, with a SHA-256 for each (IR-05). If the images are different, the frame compare is different at boot. The license notice goes into the "about" text of the executable.

Open question: the atari800 source file that holds these arrays is in a GPL repository. Make sure that the arrays have the Altirra all-permissive notice. Or, build the images from the Altirra source package (section 15).

**User-supplied OS (FR-34, v0.8).** The tool can embed an OS ROM file that the user gives at port time, for the OS-B class. The tool does not ship or download an OS ROM.

**How it can be incorrect.** Some titles do not run with AltirraOS (approximately 225 OS-B tags in the corpus). **Mitigation:** the oracle uses the same OS. Thus these titles show as "needs Atari OS" in the two, not as SallyPort defects (TC-08). FR-34 is the alternative for the user.

---

## 8. Decision: the tool embeds images as data and parses them one time, at port time

**Decision.** The port tool parses and validates the image (SR-01). The executable embeds the unchanged image bytes as a C array of numeric literals (SR-05, DR-01). It also embeds a small parsed descriptor (format, cartridge type, segment table, sector size). At run time, the executable trusts only its own descriptor, which the tool made.

The image stays as data. Translated code replaces only the CPU execution. Graphics, tables, code bytes that programs read, checksums and the guard compare all use the embedded bytes.

**Alternative.** Parse the image again at run time.

**Why.**

1. If the tool parses untrusted data one time, in one location, there is one attack surface to fuzz (TC-20).
2. The embedded bytes stay unchanged. Thus code that makes a checksum of itself continues to operate.

**Format detection (FR-02)** uses the content first, in this sequence:

1. `CART` header.
2. ATR signature $96 $02.
3. CAS `FUJI` chunk.
4. XEX $FF $FF header.
5. Raw cartridge size.

`tools/corpus_scan.py` uses the same sequence. In the corpus, it found an .atr file that is a XEX, and a .bin file that is a XEX.

**k-file ATR (FR-13a).** A k-file disk boots through the usual OS boot path with the SIOV trap. Its loader reads the XEX from the disk through SIOV. Thus k-file support must have the SIO trap, but no special k-file parser. A direct XEX extraction is an optimization that is not mandatory. Correctness does not use it.

**Class authority.** `sallyport batch` is the only authority for compatibility classes and denominators (BC-03). It gives a class from the detected format, the boot sector, the DOS directory and the capture data. For example, a disk with a boot loader that reads one XEX file is k-file.

It uses file-name tags only as hints. `tools/corpus_scan.py` gives only a developer estimate.

**DOS-file ATR (FR-13c, v0.8).** A DOS 2 compatible disk boots its DOS through the usual boot path. If the disk has an `AUTORUN.SYS` file, the DOS runs it, and the title is in the class.

Some titles must get a typed DOS command. For these, the settings probe tries a short list of boot scripts (for example the DOS menu "L" command with the only executable file in the directory). If no script gets to level c, the title is in the "needs user command" class. BC-03 denominators do not include this class. The design of directory parsing and of the DOS versions that SallyPort supports is a v0.8 entry task.

**Disk writes (FR-70, v0.8).** Writes go to an overlay file in the user data folder. The name of the file comes from the image SHA-256. The embedded image does not change.

---

## 9. Decision: the settings probe finds the machine configuration

**Decision.** Before the capture, the port tool runs short headless trials in the development emulator. It selects the first configuration that gets to an interactive condition (TC-05 level c). The configuration has these parts:

- Machine model (800 48K, XL 64K, 130XE).
- Region (NTSC or PAL).
- BASIC on or off.
- SIO trap or serial bus mode.

File-name tags (for example `(PAL)`, `[OSb]`, `[Basic]`) set the sequence of the trials, not the result. The user can override each setting (FR-06). The port report records the trials.

**Alternative.** Settings from file-name tags only, or a manual setting for each title.

**Why.**

1. Most files have no tags that tell the machine model. BC-01 specifies one command with default settings.
2. `libatari800` has an equivalent procedure that finds settings.

**Boot scripts.** Some titles must get typed input to start (CAS titles that use `CLOAD` and `RUN`, BASIC programs, DOS menus). The probe tries a short list of class scripts.

For example, for tapes: "hold START at power on, then press RETURN", as in the f64OS test scripts. The executable embeds the selected script. The executable and the oracle play it again at start.

**How it can be incorrect.** The detection of an "interactive state" can select a configuration that shows a menu, but then does not operate. **Mitigation:** level e (gameplay agrees with the oracle) is the gate that counts. The probe only sets the sequence of the work.

---

## 10. Decision: SDL3 platform layer, stage 1 renderer and audio pacing

**Decision.** The runtime uses SDL3 3.4.x, linked statically (IR-04), for the window, input, audio and timing. The stage 1 renderer changes the index frame buffer to RGBA with a palette that it makes from parameters. It scales the result with integer steps and the correct pixel aspect ratio (FR-60). The first renderer uses the SDL render API. The optional CRT shader (FR-61) uses the SDL GPU API in a subsequent step.

**Alternative.** raylib or sokol. The two are permissive. But SDL3 has the controller database, hot-plug and audio streams with rate control.

**Audio and pacing.**

- POKEY output is fixed-point at the machine clock. A band-limited step synthesizer resamples it to the device rate. The synthesizer is new code, not blip_buf, which is LGPL. The fixed-point stage is part of the determinism hash (FR-26). The float stages after it are not.
- The executable runs one Atari frame for each 1/59.92 s (NTSC) or 1/49.86 s (PAL). The frequency ratio of the audio stream changes by small steps to keep the buffer at its target fill. The display shows the newest complete frame. Thus a 60 Hz or 144 Hz display does not change the game speed (FR-55).
- The runtime reads the input one time for each Atari frame, at the same point in the frame. Each change goes into the input recording format (DR-02).

**Audio enhancement stages (2026-12-06).** The audio gets better in stages, as the picture does. Enhancement off gives the exact original sound. No stage changes the game logic or the timing (AR-05, TC-07).

The core gives three inputs to the audio stages. Each input is fixed-point and has the cycle of each change:

- The mixed level log (0 to 60). `core/pokey.c` writes it at this time.
- A level log for each of the four channels (FR-69).
- The POKEY register writes in the register log: AUDF1 to AUDF4, AUDC1 to AUDC4, AUDCTL, STIMER and SKCTL (FR-69).

These inputs are in the determinism hash (FR-26). The float stages after them are not. The audio stages read these inputs only (AR-05). The user turns each stage on and off with a key (FR-67).

| Stage | Milestone | Content |
|---|---|---|
| Off | v0.2 | The linear sum of the channel levels, resampled to the device rate (FR-53). This is the reference output for TC-07. |
| Stage 1 | v0.2 | Band-limited step synthesis from the level changes, so that there is no aliasing that the user can hear. A table for the POKEY non-linear mixer, and a model of the analog output filter (FR-68). |
| Stage 2 | A v0.x after v0.2 (the owner selects it) | Band-limited synthesis for each channel into a left and a right output, with a stereo position for each channel. Optional room reverb (FR-70). |
| Stage 3 | v1.x | A voice classifier reads the register log for each frame: pitch, distortion and volume. It replaces each tone voice that it identifies with a synthesized instrument. Each other channel keeps the stage 1 sound (FR-71). |

Rules for the stages:

1. Two channels that AUDCTL links into one 16-bit timer are one voice. Two channels that the high-pass filter joins are also one voice. Stage 2 gives one voice one stereo position. Stage 3 classifies one voice, not two channels.
2. Stage 3 does not classify a channel in volume-only mode (sample playback). It also does not classify a channel that changes AUDC or AUDF too many times in a frame. These channels keep the stage 1 sound.
3. The mixer table and the filter values come from the HRM (section 5.3) or from measurements, with a `HWREF` comment. Altirra is GPL, so SallyPort does not copy its code or its tables (AR-06).

**How the audio stages can be incorrect.**

- The HRM possibly does not give sufficient data for the mixer curve and the filter. **Mitigation:** measure them, or use a linear mixer in stage 1 and record the open item.
- Stage 3 can identify an incorrect pitch for a channel with the 1.79 MHz clock or with a 16-bit timer. **Mitigation:** rule 2, a per-channel fallback, and a test for each AUDCTL mode.
- A game can use a channel for sound effects and for music at different times. **Mitigation:** stage 3 classifies each voice again on each frame.

**Console keys and Reset (FR-51).** The platform layer maps host keys (default F2 START, F3 SELECT, F4 OPTION, F5 RESET) to the GTIA CONSOL inputs and to the reset path of the model (section 4). Game controller buttons map to the joystick, the fire button and the console keys.

**Focus (FR-55).** When the window is not in focus, the runtime pauses the machine and audio (default on, with a setting to change it). A pause stops the Atari frame clock, thus it does not change determinism.

**Owner notice (OPR-04).** The notice "this executable contains a translation of a game image and is for the owner of that image only" goes into three locations:

- The about text (F1).
- The `--about` command-line output.
- The port report.

The AltirraOS and Altirra BASIC notices are in the same about text.

**Keyboard.** Key presses go to a queue. The runtime gives POKEY a maximum of one new key press in each set number of frames. Thus POKEY gets a press and a release that occur in one frame (f64OS lesson).

**The v0.2 code (2026-12-06).** `platform/sp_sdl.c` and `platform/sp_audio.c` are different from the text above in these items:

- **Scaling (FR-60).** F8 selects one of three modes: integer scale with the correct aspect (default), integer scale with square pixels, and the full window with the correct aspect. The SDL render API draws the texture into a calculated rectangle, with the pixel-art scale mode.
- **CRT scan lines (FR-61).** The render API draws a dark band at the bottom of each Atari line (F7). The SDL GPU API is not used at v0.2.
- **Audio stage 1 (FR-68).** A windowed-sinc step kernel (16 taps, 64 phases) puts each level change at its exact cycle. The mixer curve is a fit to the three HRM 5.3 points (sum 15, 30 and 60). The HRM gives no values for the analog filter, thus the filter is a one-pole low-pass at 15 kHz and a one-pole high-pass at 20 Hz (open item, section 19).

  The unit test `test_audio` measures the alias of a 19.9 kHz square wave: -62.5 dB with stage 1, -22.0 dB with stage 1 off. F6 turns stage 1 on and off.
- **Audio pacing.** The runtime does not change the frequency ratio of the audio stream. It keeps a maximum of 100 ms of sound in the queue and does not add more.
- **Keys (FR-51, FR-67).** F2 or Enter is START, F3 SELECT, F4 OPTION, F5 the Reset key, and F9 a cold restart. The 400/800 Reset key gives the Reset NMI in the core (ANTIC /RNMI, HRM 2.4 and 4.8). Host letters, digits and punctuation go to the Atari key codes of HRM 5.8 Table 11. Each Atari frame gets a maximum of one key event from the queue. P pauses, F11 or Alt+Enter selects full screen, F1 shows the help and the notices.
- **Focus (FR-55).** The option `--run-in-background` stops the pause when the window is not active.

**Touch controls (FR-56, FR-56a, FR-58, 2026-12-14).** `platform/sp_touch.c` has the layout and the finger logic, with no SDL calls. Thus the unit test `touch` can examine it on the host. `platform/sp_sdl.c` draws the controls and sends their result through the shared input path (AR-05).

- The joystick is in the left panel and fire is in the right panel. The console keys are at the top of the panels. The exit button is at the top right corner of the screen, not on the picture.
- For a game that reads the keyboard, or with the port option `--touch-keyboard`, the port sets the macro `SP_TOUCH_KEYBOARD`. The game then has a KEYS button, which opens an Atari keyboard with 58 keys. The picture becomes smaller, so the keys do not cover it.
- Each key from a touch is down for a minimum of 4 frames and up for 2 frames. A queue holds 16 keys. Thus a short tap gets to a game that does not read the keyboard on each frame.
- **Real devices (FR-56a, 2026-12-20).** SDL3 does not report keyboards on Android. Also, SDL3 opens each device with a direction-key source as a joystick. Thus `SallyActivity.java` finds the devices with its own rules:
  - It does not use a virtual device (id -1 or `isVirtual`).
  - A keyboard has the keyboard source and the type `KEYBOARD_TYPE_ALPHABETIC`. The buttons of the tablet (power, volume, touch screen, pen) are not alphabetic.
  - A controller has the gamepad source, or the joystick source and is not an alphabetic keyboard. The Bluetooth keyboard of the owner (AK820) has the sources `KEYBOARD | DPAD | MOUSE | JOYSTICK`, and it is a keyboard.
  - An `InputDeviceListener` updates the result. `sp_sdl.c` reads it through JNI four times in each second, and calls `sp_touch_devices`. From 2026-12-24, each keyboard or controller hides all touch controls, and `sp_touch.c` gives the picture the full output. A finger then has no function. With a controller, Back held for 1.5 seconds closes the game, because the exit button is not on the screen.
  - SDL3 also gives a gamepad mapping to the AK820, thus the first gamepad is possibly not the game controller. `sp_sdl.c` opens a maximum of 8 gamepads and 8 other joysticks, and the input is the OR of all of them.

**How it can be incorrect.** The SDL render API possibly does not give exact integer scaling with aspect correction on all drivers. **Mitigation:** render to an intermediate texture at an integer scale. Then do one last aspect-correct scale with linear filtering. Do a test on the two OSes at v0.2.

---

## 11. Decision: a mandatory port-time compiler (zig cc by default), with prebuilt runtime libraries

**Decision.** A compiler at port time is mandatory, because it compiles the translated program.

The port tool starts `zig cc` (zig 0.17.x, pinned), which compiles the generated C. It links the result with prebuilt static libraries for each target: `libsally` (hardware library), the runtime, and SDL3. It does not link `libsally_interp` (AR-07).

The Linux target links dynamically to an older glibc (for example `x86_64-linux-gnu.2.28`), with SDL3 static, not static musl. The user can select clang, gcc or MSVC (IR-03). (2.3.)

**Alternative 1.** Make the compiler of the user mandatory, or bundle TinyCC.

**Alternative 2 (rejected by the owner).** No compiler at port time: append the image to a prebuilt runtime executable as a data section.

The translated program is the content of each executable, and only a compiler can make it. Thus this alternative is not possible.

**Why.**

1. One zig install builds for the two targets from a Windows host or a Linux host (FR-04), with no MSVC install.
2. With prebuilt runtime libraries, each port compiles only the generated C and the embedded image. This keeps the port time low (NFR-04).
3. Static musl cannot load the host GPU drivers that SDL uses.

**Offline (SR-08).** `third_party/manifest.toml` pins these items by SHA-256:

- The zig archive.
- The SDL3 source.
- The controller database.
- AltirraOS and Altirra BASIC.
- The test suites.

A setup command does a check of them. No step downloads files.

**The v0.2 code (2026-12-06).** The tool target `sallyport` builds only on a Windows host with zig.

Each port writes a response file (`<out>.work/link.rsp`) for `zig cc`. The link line holds the generated C, `runtime/sp_runtime.c`, `platform/sp_sdl.c`, `platform/sp_audio.c`, `libsally.a` and a static `libSDL3.a`. The tool compiles the runtime from source on each port, not from a prebuilt library. SDL3 3.4.22 builds one time with the native CMake, Ninja and `cmake/zig-toolchain.cmake` (zig cc and zig c++, precompiled headers off) into `build/sdl3-zig-windows`.

`tools/check_link_lines.py` reads each port response file in the build folder, and each file given with `--port-rsp` (TC-14). The tool also refuses to write a link line with the interpreter. A Linux output and a cross build (FR-04) are not available at v0.2 on Windows.

**Subsequent changes (v0.4).** The tool also builds on a Linux host. From v0.4 it makes a Windows or a Linux output on each of the two hosts (FR-04).

**The macOS host and target (decision 30, 2026-12-23).** The tool builds on a Mac with Apple Silicon and makes arm64 executables for macOS 11.0 or a newer version.

- `tools/build_sdl3_macos.sh` builds SDL3 with the Apple clang. The cause is that the macOS parts of SDL3 are Objective-C code. zig cc compiles all other code and links the executable, as on the other hosts (IR-03).
- zig supplies libSystem. The Apple frameworks come from the SDK of Xcode or of the Command Line Tools, so the link line has `-F` and `-L` paths into that SDK (`SALLY_MACOS_SDK`). Thus a port needs the SDK, and the other hosts cannot make a macOS output.
- The zig linker puts an ad-hoc signature in the file. Apple Silicon does not start a file with no signature.
- The window uses a high pixel density. Without this, macOS stretches the picture on a Retina display.
- The oracle `sp_oracle` (TC-03) does not build on macOS: the Mach-O linkers have no `--wrap`.

**The Android target (A1, decision 22, 2026-12-13).** `tool/android.c` makes the APK. `docs/ANDROID.md` has the procedure for the user.

- The tool compiles the same generated C two times. zig cc makes a host executable for the co-simulation (TC-04). The NDK clang makes the ARM64 code, because SDL3 and the app must link the Android system libraries.
- `libmain.so` holds the translated code, libsally, the runtime, the platform layer and a static SDL3. The interpreter is not on this link line (AR-07). `--no-undefined` stops the link if a symbol is missing.
- A second ARM64 program has no window. With `--device`, the tool sends it to the device with adb and compares its hashes with the development emulator (TC-33). This does not show that the app itself starts.
- `--abi armeabi-v7a` (decision 29) selects the 32-bit NDK target, the SDL3 library in `build/android/sdl3-armeabi-v7a/` and the `lib/` folder of the APK. The generated C is the same for the two ABIs. `--serial` selects the device for `--device`.
- On a device with no touchscreen (FR-56b), `SallyActivity.java` sets the bit `DEV_NO_TOUCH`. Then `sp_sdl.c` does not draw the touch controls. The manifest also has the launcher category for TV devices.
- The tool calls aapt2, zipalign and apksigner directly. It does not use Gradle. `tools/build_android_deps.py` builds SDL3, the Java classes and the local signing key one time. The script compiles the Java classes again each time that it runs. With `--target android`, the tool gives a warning if `SallyActivity.java` is newer than `build/android/classes.dex`, because the APK then does not have the change.
- The package name comes from the image SHA-256, and the app name comes from the output file name. No string from the image goes into the manifest (invariant 6).
- The app version is the SallyPort version (`project()` in `CMakeLists.txt`). The version code is the first number x 10000 + the second number x 100 + the third number, so 0.4.1 gives 401. Android installs an APK only if its version code is not lower than the code of the installed app.

**How it can be incorrect.**

- Zig changes quickly between versions. **Mitigation:** pin one version. A toolchain update is a deliberate change with a full test run.
- A large game gives a large generated C file, and the compile time can go above the SR-07 quota. **Mitigation:** divide the generated C into units that compile in parallel. Measure at v0.2 (section 19 item 12).

---

## 12. Decision: the oracle harness is a different program

**Decision.** `sp-oracle` links `libatari800` and the SallyPort development emulator (hardware library plus interpreter). It gives the two the same image, settings and input recording. It compares each frame, and it compares the memory at set frames (TR-02). It writes the data for each mismatch (OR-03). Altirra is the timing arbiter (IR-02, "Altirra arbiter" below).

For a translated executable, the harness reads the frame hashes and memory hashes from its `--verify` mode. TC-03 applies to the translated executable from v0.2.

**Alternative.** Compare with screenshots that an emulator saved.

**Why.**

1. `libatari800` gives a step for each frame and full access to the machine state. Thus the harness can compare memory, not only pictures.
2. A different program keeps GPL code out of the outputs (AR-06). It also keeps atari800 code out of the port tool, so that a change of license or a dual license stays possible. (xAI recommended that the port tool include the oracle as a verify command. That links `libatari800` into the tool. SallyPort did not accept this recommendation.)
3. A local CTest check enforces the boundary. The link lines of the runtime and of the outputs must not contain `libatari800` or other GPL objects (OPR-05).

**RANDOM values.** atari800 7.2.1 calculates RANDOM from its own horizontal position, which is 1 or 2 cycles different from the hardware cycle. For a compare, the harness records each RANDOM value that the atari800 CPU reads, and the core CPU gets the same values. On Linux, the linker flag `--wrap=POKEY_GetByte` makes the record. zig 0.17.1 for Windows does not support it, so for a Windows target `harness/oracle/wrap_symbol.cmake` renames the symbol in a copy of `libatari800.a` in the build folder (with `objcopy`). The result is the same as `--wrap`, and atari800 does not change.

**atari800 modes from v0.5.** `sp_oracle` has `--atr`, `--xe` and `--pal`, and `--cart` accepts the XEGS CART types (with `--xl`). For `--atr`, atari800 attaches the disk as read-only and uses its own SIO patch (an ESC instruction at SIOV), with the H:, P: and R: patches off. The ESC opcode uses 2 cycles and the SIO service of the ports uses none, thus a wrapper on `SIO_Handler` (as for RANDOM) removes the 2 cycles.

The fixed configuration `harness/probe/oracle.cfg` turns off the disk LED and the sector counter, because atari800 draws them in the screen buffer. Known differences of the atari800 SIO patch: it writes CDEVIC, CCOMND, CAUX1 and CAUX2, and its status command gives other bytes than the Altirra drive. The ports follow Altirra (section 7).

**Trace build.** If the folder `third_party/cache/build-libatari800-trace` is available (atari800 with a larger CPU history), CMake also builds `sp_oracle_trace`. It compares the two instruction streams (PC and beam position) and gives the first difference. The `SP_TR_*` environment variables select more logs. Use it for diagnosis only.

**Altirra arbiter.** `tools/altirra_build.py` builds Altirra 4.40 for Windows from the pinned source package. It adds one debugger command, `.sp_run` (`harness/altirra/sp_hook.inc`), and a RANDOM log. The build stays in `third_party/cache/`, which git ignores. It does not link into the port tool, the runtime or an output. The harness uses the official Windows Altirra, which IR-02 lets it use, not AltirraSDL.

The command does a cold reset with zeroed RAM and no accelerations (fast boot, floating-point and SIO patches off).

For a disk title, the environment variable `SP_SIOPATCH=1` sets the disk SIO patch on again, because each port uses the SIOV service (settings parity). For PAL, the extended PAL overscan is off, thus the row index is the scan line, as on NTSC. It applies the input record at line 0 of each frame. It writes 240 row hashes for each frame in the TC-03 window. `harness/sp_rows` writes the same hashes for the core. It gets each RANDOM value from the Altirra log, for the same cause as with atari800.

`tools/altirra_compare.py` runs the two and compares the hashes. The two sides use the AltirraOS 800 kernel that the Altirra build assembles. The frame index of Altirra is the core frame index plus 1, because Altirra counts a frame at vertical blank.

**Settings parity.** The harness sets the oracle to the same configuration as the port: machine model, region, OS image, BASIC condition, SIO patch mode and boot script. A test with different settings is not applicable (SUCCESS_CRITERIA section 4 item 4).

**How it can be incorrect.** The oracle has its own defects. atari800 records Acid800 failures in WSYNC, DLI and POKEY timer tests. The v0.5 traces found these approximations in atari800 7.2.1 (Altirra agrees with the core in each case):

- It copies the bytes of a mode line in one block at the first draw of the line. It does not read each byte at its DMA cycle.
- It does each instruction in one step, thus a write in the last cycle of an instruction can occur before a DMA cycle.
- It runs full instructions to its NMI cycle and then starts the NMI. On line 248 it starts the VBI NMI at xpos 12 and adds the refresh cycles in one block.
- It changes VCOUNT at cycle 114 and does not give $83 on the last line.
- It does no playfield DMA on line 248 when the last mode line continues after line 247. **Mitigation:** the oracle disagreement policy and the Altirra adapter.

---

## 13. Decision: the corpus pipeline is a first-class tool command

**Decision.** `sallyport batch <folder>` ports and tests each image. It writes one row for each image to a SQLite database (DR-04). The row holds the hash, name, class, settings, highest TC-05 level, oracle result, failure class (TC-08) and tool version. The command is available from v0.3.

**TC-13 in the batch (v0.4).** Each row also holds the TC-13 counts from the JSON report of its port. The batch report gives the TC-13 counts for each class. The capture of a batch port is short, so these counts are lower than the counts of a full port.

**Alternative.** Ad hoc scripts.

**Why.** The success criteria apply to each class across approximately 2830 titles (BC-03). Only a command that gives the same procedure each time, with stored results, makes that evidence trustworthy (VISION Bet 5).

**Level detection.**

- Level b: a stable first frame (the frame hash stops its changes, or starts a cycle).
- Level c: a run with input is different from a run with no input.
- Level d: the class input script gets to a condition where the screen and the memory change as the script specifies. For example, a score area in memory changes.

Level d is heuristic. The batch report shows it, but BC-03 uses level e. Level e must have the oracle agreement after level d.

---

## 14. Cross-cutting topics

**Determinism (FR-26, TC-01).** The hardware library and the translated code use only integer arithmetic. It does not read the host clock, a random source or an uninitialized value. The power-on RAM pattern is a fixed constant. Input comes only from the input recording or from the platform layer, which reads it one time for each frame.

**Error handling.** Parsers give an error code and a message (SR-01). The core does not stop the host program on bad guest behavior. A CPU JAM opcode stops the CPU as on hardware, and the overlay shows it. A missed-code stop is a controlled stop with a report (section 6). On toolchain errors, the tool stops with a clear message and records the errors in the port report.

**Security.**

- Untrusted input comes in only through the parsers (section 8), the missed-code report loader (section 6) and the pack loader (vNext, data only, SR-06).
- Generated C contains only numeric literals and generated identifiers (SR-05). No string from the image goes into generated code.
- Quotas (SR-07). The parser sets these limits at v0.1, and it does a check of the image size before all other steps: cartridge 1 MB, XEX 1 MB, ATR 16 MB, CAS 2 MB.

  Capture: 36000 frames (10 minutes of machine time) for each run, set at v0.2. Translation (from v0.2): 50000 translated blocks, 32 MB generated C, 300 s compiler time.
- Tool writes and compiler starts (SR-09). The tool writes only in two locations:
  - The output folder that the user names. This includes the capture database (`<out>/.sallyport-capture/`). The tool does not delete it after a port (section 6).
  - A work folder that the tool makes in the output folder (`<out>/.sallyport-work/<image SHA-256>/`).

  It makes all file names from internal values (the image hash, fixed names). It starts the compiler with an argument vector, not through a shell. The environment is clean and holds only the variables that zig uses. After a satisfactory port, it deletes the work folder, unless the user sets `--keep-work`.
- No network code links into the tool or the executable (SR-02).
- The executable writes only to its user data folder (SR-03): the SDL preference path for "SallyPort/<image SHA-256>".

**Observability.** The tool logs each step with its duration (OR-01). The debug overlay of the executable shows frame time, audio fill, guard checks and variant selections (OR-02). A crash report holds the hardware library state and the last part of the register log (OR-04).

**Hardware citations (MR-02).** Each core function that models hardware behavior has a `HWREF: <document> <section>` comment, for example `HWREF: Altirra HRM 4.9`. A local CTest check counts the core functions that have no `HWREF`, and it shows them in each build report.

**Local tests (OPR-02, OPR-05, OPR-06).** The project has no CI service (owner decision, 2026-12-08). The owner runs `ctest --preset <name>` on Windows and on Linux. The CTest run has these steps:

- Build the two targets.
- Unit tests, `tests/cpu_single_step` and determinism.
- The oracle test on the freely licensed titles (MVP reference set).
- Fuzz smoke tests.
- The link-line check for GPL objects.
- The link-line check for the interpreter: no output link line contains `libsally_interp` or `cpu_interp` (AR-07, OPR-06, TC-14).
- Co-simulation (TC-04) on the MVP reference set.
- The `HWREF` count.
- The repository hygiene check (TC-22).

The oracle harness is a different build target. The corpus runs (TC-05, BC-03) are only local, because the corpus is not in the repository.

**Cost.** No cloud services. The only costs are the time of the owner and machine time.

---

## 15. Module layout

```
sallyport/
  core/            libsally hardware library: the machine without a CPU interpreter (no platform calls, AR-01)
    cpu_ops.h      micro-op definitions, one per bus cycle (MR-01); the interpreter and the translator use it
    cpu_interp.c   interpreter over the micro-op lists; port tool and tests only, never in an output (AR-07)
    bus.c          memory map, page versions, trap bits, bank keys
    antic.c        display list, steal map, DLI, VBI, WSYNC
    gtia.c         players, missiles, priority, collisions, catch-up render
    pokey.c        audio, timers, keyboard, serial port
    pia.c          joysticks, port B memory control (console keys are in gtia.c, CONSOL)
    carts.c        cartridge types and bank switching (MR-04)
    sched.c        event queue
    reglog.c       per-scan-line register log (FR-62)
    machine.c      models (800, XL, 130XE), power on, reset
    state.c        save and load of full machine state, snapshots, hashes
  media/           parsers: detect, cart, xex, atr, cas, missed-code report (SR-01)
  os/              AltirraOS and Altirra BASIC images, NOTICE, traps, SIO service, XEX loader
  capture/         capture runs, capture database, resume capture
  translate/       block finder, operand-dynamic analysis, variants, C generator
  runtime/         dispatcher, guards, missed-code stop and snapshot, verify mode, executable main
  platform/        SDL3 video, audio, input, overlay, touch controls; android/ has the Java activity
  render/          stage 1 (palette, scaling, shader); stage 2 and 3 later
  audio/           audio stages 1 to 3 (band-limited output, stereo, voices); reads the audio log and the register log only
  tool/            sallyport CLI: detect, probe, port, play, batch, report, toolchain driver
  harness/         sp_run (core alone: hashes, speed), sp-oracle (links libatari800, never linked into outputs), altirra/ (Altirra arbiter hook and sp_rows), compare, align, probes
  tests/           unit tests, cpu single-step, determinism, oracle, cosim, fuzz, perf, link-line checks
  third_party/     pinned sources and manifest.toml (SR-08)
  tools/           developer scripts (corpus_scan.py)
```

Build: CMake builds the hardware library, runtime and SDL3 static libraries for each target, with zig cc as the compiler. The interpreter is a different static library (`libsally_interp`). Only the port tool and the tests link it. After this, the port tool uses only zig cc and these libraries.

---

## 16. Data flow: one port

```mermaid
sequenceDiagram
    participant U as User
    participant T as sallyport
    participant D as Development emulator
    participant Z as zig cc
    participant E as Game executable
    U->>T: port image
    T->>T: detect and validate image
    T->>D: settings probe trials
    D-->>T: first interactive configuration
    T->>D: capture runs with scripts and recordings
    D-->>T: blocks and code writes and targets
    T->>T: merge into capture database
    T->>T: translate blocks and embed image data
    T->>Z: compile and link with hardware library
    Z-->>T: executable
    T->>E: verify mode with recordings
    E-->>T: frame and memory hashes
    T->>D: replay of the same recordings
    D-->>T: frame and memory hashes
    T->>T: compare and write port report
    T-->>U: executable and report
```

The verify step is mandatory for each port (TC-04). The headless `--verify` mode of the built executable (`game --verify <recording>`) must give the same frame hashes and memory hashes as the development emulator. A cross-target output cannot run on the host. Thus the report marks it "not verified on target" until the user runs the `--verify` mode on the target.

If co-simulation finds a difference, or a step goes above a quota, the port stops with an error. The port report gives the reason. There is no interpret-only build.

The missed-code loop:

```mermaid
sequenceDiagram
    participant U as User
    participant E as Game executable
    participant T as sallyport
    participant D as Development emulator
    U->>E: play
    E->>E: missed code stop
    E-->>U: message and report with snapshot
    U->>T: port with resume capture report
    T->>D: load snapshot
    D-->>T: new blocks from that point
    T->>T: add to capture database
    T->>T: translate and compile and co-simulate
    T-->>U: new executable and report
```

---

## 17. Failure modes

| Failure | What shows it | Recovery |
|---------|---------------|----------|
| Missed code (the executable gets to code that the capture did not see) | Missed-code stop: window message, report with snapshot | `sallyport port --resume-capture <report>`. Add input with `sallyport play`. |
| Hardware library timing defect (incorrect steal map, incorrect WSYNC restart) | TC-03 mismatch, Acid800 failure, mismatch data files | Repair the hardware library. Add a regression recording. |
| Translator defect | TC-04 difference in the port | The port stops with an error. Repair the generator. |
| Guard miss (code changed, block ran) | TC-04 difference, incorrect frames in play | The design prevents this. The debug overlay counts guard checks. Repair the defect and add a test. |
| Too many variants (code that changes its opcodes) | SR-07 quota stop, port report | Report the addresses. Section 19 item 13. |
| Interpreter on an output link line | Local CTest link-line check (OPR-06, TC-14) | The test fails. Repair the build. |
| Title must have proprietary OS behavior | Same failure in oracle and SallyPort with AltirraOS | Status "needs Atari OS". User alternative FR-34. |
| Oracle defect | Oracle disagreement (Altirra is different from atari800) | Altirra arbiter policy. |
| Settings probe selects an incorrect model | Level e failure after level c pass | Override (FR-06). Improve the sequence of the trials. |
| Malformed or hostile image or report | Parser error, quota stop | Clear error message (SR-01, SR-07). |
| Toolchain is missing, or it has an incorrect version | The setup check shows a failure | Clear message with the pinned version. |
| Audio underrun or drift | Overlay, TC-16 | Adjust the buffer target and the rate control. |
| Cross-target output that SallyPort did not examine on the target | Port report flag | The user runs the `--verify` mode on the target. |

---

## 18. Version boundary

| Version | In | Waits |
|---------|----|-------|
| v0.1 Truth | Sections 2 to 5, 12. Hardware library and interpreter (the development emulator), headless. 800 48K NTSC. AltirraOS 800. The 5 standard cartridges match the oracle (TC-03 on the development emulator). Entry gate E1 to E5 | All other items |
| v0.2 First native port | Section 6 for standard 8K/16K cartridges (capture and translation), sections 10 and 11, port command, register log, audio stage 1, the two OS targets. Output executable with the hardware library and no interpreter. Gate: TC-04 with 0 differences, TC-03 on the translated executable for the 5 cartridges, TC-14 link-line check | Other formats |
| v0.3 XEX | XEX loader (section 7). Capture database (FR-48). `sallyport play` (FR-45). Missed-code stop and `--resume-capture` (FR-47). Section 13 batch. XL 64K | Self-modifying code, disks |
| A1 Android | APK for arm64-v8a (and armeabi-v7a from decision 29), touch controls, pause in the background, the check on the device (sections 10 and 11) | Other device types |
| v0.4 Self-modifying code | Operand-dynamic translation, variants, page-version guards (FR-43, FR-49). Corpus statistics of run-time code (TC-13) | Disks |
| v0.5 | XEGS, SIOV trap, k-file ATR boot, 130XE, PAL | Serial bus mode |
| v0.6 | Bootable ATR, serial bus mode | Tapes, BASIC |
| v0.7 | CAS, BASIC, boot scripts | DOS-file ATR, writes |
| v0.8 | DOS-file ATR, write overlay, user-supplied OS | Stage 2 |
| v1.0 | Corpus targets (BC-03) | Stage 2 |
| v1.x | Stage 2 and 3 renderers, packs, audio stage 3, multi-disk, paddles, lightgun | |

Note: section 8 moves the SIOV trap (FR-31) to v0.5, because k-file ATR titles boot through it. REQUIREMENTS FR-31 has this milestone.

---

## 19. Open questions

**v0.1 entry gate.** Close questions 1 to 4 before the work on the core loop code starts (section 4 and section 5 entry gates).

1. **AltirraOS image source.** Closed on 2026-12-05. SallyPort uses AltirraOS 3.11 and Altirra BASIC 1.58 from atari800 7.2.1. MADS 2.1.9 builds the three images from the `emuos/` source files of atari800, and the result is byte-identical to the `src/roms/` arrays. The source files and the arrays have the all-permissive notice. `third_party/manifest.toml` gives the hashes.
2. **Frame contract.** `DOC/README.libatari800` (examined on 2026-12-05) gives the buffer as "an array of 384x240 bytes in scan line order". Each byte is a palette index, with the hue in the high 4 bits and the luminance in the low 4 bits. This agrees with section 5. Make sure of the crop and the frame-end scan line (section 5).
3. **Timing rules.** Closed: each rule in section 4 was compared with the HRM text. The DMA halt rule (all cycles) and the WSYNC rules agree with HRM chapter 2 and 4.9.
4. **Single-step test set.** Make sure of the SingleStepTests 65x02 set, and how it processes the undocumented opcodes that are not stable (for example $8B, $AB).
5. **Translation and speed.** Is the translated executable in its CPU budget (NFR-01, TC-10, TC-11) with a boundary check for each instruction and a bus access for each cycle?
6. **Stage 2 sprite identity.** How to give a stable identity to a multiplexed player across DLI bands. Do a research spike before v1.x. Candidate heuristic (Gemini): monitor the adjacent vertical segments of each player across DLI bands. Give each segment an identity from its graphics bytes, its color and the history of its position.
7. **Multi-disk change key and disk-write user interface.** Make a decision at v0.8 and v1.x.
8. **Project folder name.** Closed on 2026-12-06: the folder is `SallyPort_AI`.
9. **SIO patch timing.** Measure the cycles that the atari800 SIO patch uses for each command (v0.5 entry gate, section 7).
10. **Serial bus mode size.** Serial bus mode with drive timing is a large quantity of work (OpenAI). Find its size before v0.6 starts.
11. **Capture coverage for each class.** How much of the code that a player gets to does the capture find, for cartridges, XEX and k-file ATR? How many resume-capture rounds are necessary for each title (TC-12)?
12. **Size of translated programs.** How large are the generated C, the compile time and the executable for each class? Do they stay in the SR-07 quotas?
13. **Operand-dynamic detection and opcode changes.** How does the detection process code that changes its opcodes, not only its operands (for example code that a game generates, or a branch that the game changes)? At what number do the variants become too many?
14. **Analog audio filter values.** The HRM (section 5.3) gives no values for the analog output filter. Audio stage 1 uses a one-pole low-pass at 15 kHz and a one-pole high-pass at 20 Hz (section 10). Measure an Atari 800, or find a source that the project can cite, and change the two values.
15. **Port time with the ROM scan.** A Defender port took 11 minutes on the owner computer (8 runs of 18000 frames in the development emulator, a compile of 26704 instructions, and 8 verify runs). Measure each part, and find which part to make faster (NFR-04).
16. **Oracle compare of a XEX load.** The v0.2 loader trap loads all segments at frame 21 with no bus cycles. The atari800 and Altirra loaders use a different path and time. Find an oracle mode that loads at the same frame and with the same RAM. Or, start the TC-03 compare for XEX titles at the first frame after the load.

---

## Appendix A. Requirements to architecture

Each MUST group and the section that satisfies it. SUCCESS_CRITERIA section 3.1 maps the same groups to tests.

| Requirements | Architecture sections |
|--------------|-----------------------|
| FR-01, FR-03, FR-06 | 1, 9, 16 |
| FR-02, FR-10 to FR-15, FR-13a to FR-13c | 7, 8 |
| FR-04 | 11 |
| FR-05 | 13 |
| FR-20 to FR-26 | 2, 3, 4, 5, 14 |
| FR-30 to FR-34 | 7 |
| FR-40 to FR-44, FR-46 | 6, 16 |
| FR-45 (`sallyport play`), FR-47 (missed-code stop), FR-48 (capture database) | 1, 6, 16 |
| FR-49 (operand-dynamic translation, variants) | 6 |
| FR-50 to FR-55 | 10 |
| FR-60 to FR-62, FR-67 | 4 (register log), 10 |
| FR-63 to FR-66 (vNext) | 19 item 6 (open) |
| FR-68 to FR-71 (audio enhancement) | 10 |
| FR-70 | 8 |
| NFR-01 to NFR-08 | 2, 10, 11 |
| SR-01, SR-05, SR-07 | 6, 8, 14 |
| SR-02, SR-08 | 11, 14 |
| SR-03, SR-09 | 6, 14 |
| SR-04 | 14 (local hygiene test) |
| IR-01, IR-02, IR-06 | 12 |
| IR-03, IR-04 | 10, 11 |
| IR-05 | 7 |
| DR-01 to DR-06 | 6, 8, 10, 13 |
| OR-01 to OR-04 | 14 |
| OPR-01 to OPR-06 | 11, 14 |
| AR-01 to AR-07 | 1, 3, 4, 6, 10, 12, 15 |
| MR-01 to MR-04 | 3, 14, 15 |
| TR-01 to TR-06 | 3, 6, 12, 14 |
| TC-04, TC-12, TC-14 (SUCCESS_CRITERIA) | 6, 14, 16 |
