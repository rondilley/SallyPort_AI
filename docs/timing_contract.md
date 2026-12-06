# SallyPort timing contract

- **Status:** v0.1 entry gate E1, closed by the owner on 2026-12-05 (decision 9). The DMA chart compare (open item 10) moves to slice S4.
- **Date:** 2026-12-05
- **Source:** Altirra Hardware Reference Manual (HRM), 2026-01-02 edition, by Avery Lee. Get it from <https://www.virtualdub.org/altirra.html>.
- **Scope:** the timing rules that the SallyPort core (`core/`) must obey. The v0.1 machine is the 800 with 48K, NTSC, and standard 8K and 16K cartridges.

**License note.** The HRM license lets users copy the HRM only verbatim, and only for non-commercial use. Thus this file does not copy HRM text. It gives each rule in different words, with the numbers, and it gives the HRM section. Read the HRM for the full text. Some quoted fragments have a small number of words.

**How to read the tables.**

- Each rule has an identifier (CPU-nn, ANT-nn, GTI-nn, POK-nn). Use the identifier in the `HWREF` comment of the code, together with the HRM section (MR-02).
- "Cycle" is a machine cycle (one CPU clock). A scan line has cycles 0 to 113. "Color clock" (cc) is a half cycle. A scan line has 228 color clocks.
- "Line" is a scan line. The first line of a frame is line 0.
- This file calls the three playfield widths narrow, standard and wide. The HRM name for the standard width is `normal`.
- The column "Core effect" gives the core module and one of these three values:
  - **Covered:** ARCHITECTURE section 4 gives this rule correctly.
  - **Correction:** ARCHITECTURE section 4 gives this rule, but the text is incorrect or not complete. Refer to the section "Disagreements with ARCHITECTURE.md section 4".
  - **New:** ARCHITECTURE section 4 does not give this rule.

---

## 1. CPU (6502)

| ID | Rule | HRM section | Core effect |
|---|---|---|---|
| CPU-01 | The NTSC machine clock is 1.789773 MHz (master clock 14.31818 MHz divided by 8). The PAL machine clock is 1.773447 MHz (14.18757 MHz divided by 8). | 3.3 "Clock speed". 4.2, Table 6. | `machine.c`, `platform/` audio pacing. New. |
| CPU-02 | The 6502 does a bus access on each cycle, also on dummy cycles. Dummy cycles are the second cycle of an implied instruction, the ALU cycle of a read-modify-write (RMW) instruction, and the second-to-last cycle of indexed modes. DMA cannot use a dummy cycle. ANTIC must halt the CPU for these cycles too. | 3.3 "Dead memory cycles". | `cpu_ops.h`: each micro-op does one bus access. New. |
| CPU-03 | The modes abs,X, abs,Y and (zp),Y do a read at the address without the carry when the index crosses a page. Then they do the read again at the correct address, in one more cycle. Stores and RMW instructions in these modes always do the dummy read first. The zp,X, zp,Y and (zp,X) modes stay in page zero with no more cycles. JMP (abs) has no more cycles and does not cross the page ($xxFF, then $xx00). | 3.3 "Crossing page boundaries". | `cpu_ops.h`. New. The dummy read can hit the PIA ($D300 to $D3FF) and the cartridge control area ($D500 to $D5FF). |
| CPU-04 | The dummy cycle of an RMW instruction is a write cycle. Thus an RMW instruction writes to its address two times. The HRM does not give the data of the first write. | 3.3 "Dead memory cycles" and "Crossing page boundaries". | `cpu_ops.h`. New. Refer to Open item 2. Applies to all write-strobe registers (WSYNC, STIMER, HITCLR, NMIRES, $D5xx). |
| CPU-05 | A taken branch uses 3 cycles. A taken branch that crosses a page uses 4 cycles. The page cross is from the address of the next instruction to the target, not from the address of the branch. Other control instructions (JMP, JSR, RTS, RTI) do not get one more cycle for a page cross. | 3.3 "Crossing page boundaries", Note. | `cpu_ops.h`. New. |
| CPU-06 | The longest documented instruction uses 7 cycles. An undocumented RMW instruction in (zp,X) or (zp),Y mode (for example opcode $13) uses 8 cycles. The interrupt sequence (IRQ, NMI, BRK) uses 7 cycles. A merged RMW plus ALU instruction (DCP, ISB, SLO, RLA, SRE, RRA) has the cycle count of the RMW instruction. | 3.4 "Interrupt timing". 3.5. | `cpu_ops.h`. New. |
| CPU-07 | The CPU accepts an interrupt only at an instruction boundary. It does not stop an instruction in the middle. | 3.4 "Interrupt timing". | `cpu.c`. Covered. |
| CPU-08 | IRQ is level-triggered. The CPU accepts the IRQ while the line stays asserted and the I flag is clear. NMI is edge-triggered. If a second NMI comes before the CPU acknowledges the first, the CPU runs the NMI handler only one time. | 3.4, first subsection (level and edge interrupts). | `cpu.c`, `sched.c`. New. |
| CPU-09 | An IRQ waits because the I flag is 1. When CLI or PLP clears the I flag, the IRQ starts after the next instruction, not directly after CLI or PLP. After an RTI that clears the I flag, the IRQ can start directly. | 3.4 "Clearing I with an interrupt pending". | `cpu.c`. New. |
| CPU-10 | Pairs CLI then SEI, and CLI then PLP: the IRQ can start after the second instruction. The pushed status byte then has the I bit set. This does not occur for CLI then RTI, for PLP then SEI, RTI or PLP, or for RTI then SEI, RTI or PLP. For those pairs, no IRQ starts. | 3.4 "Setting the I flag with an interrupt pending". | `cpu.c`. New. |
| CPU-11 | After a taken branch that does not cross a page, the CPU does not accept an interrupt directly. It accepts it after the next instruction. A branch that crosses a page (4 cycles) does not cause this delay. JMP, JSR, RTS and RTI do not cause this delay. | 3.4 "Taken branch delay". | `cpu.c`, `cpu_ops.h` (poll mark). New. |
| CPU-12 | An NMI can change an IRQ or BRK sequence that started into an NMI sequence. The CPU then uses the NMI vector. After a BRK, the pushed status byte has the B flag set. HRM Figure 2 gives the result for each offset between IRQ and NMI. On the Atari, this occurs when a BRK starts at cycles 4 to 8 of a line with a DLI or VBI. | 3.4 "Overlapping interrupts", Figure 2. | `cpu.c`. New. |
| CPU-13 | The CPU does not acknowledge an interrupt directly after an interrupt sequence. The first instruction of the handler always runs. Exception: if that first instruction is BRK, an interrupt that waits can change the BRK into an interrupt sequence. | 3.4 "Consecutive interrupts". | `cpu.c`. New. |
| CPU-14 | The 6502 must have two cycles to acknowledge an NMI. The HRM does not give the poll cycle in each instruction. | 4.8 "DLI timing" (cites MOS76). | `cpu_ops.h` poll mark. New. Refer to Open item 1. |
| CPU-15 | ANTIC is the only other bus master. It halts the CPU when it must have the bus for DMA or for memory refresh. The CPU then cannot use the bus while ANTIC does its read cycle. A CPU write cycle also waits for a free cycle (the RMW write to WSYNC occurs "on the next available cycle"). The 400 and 800 use the NMOS 6502 with external halt circuits. Later models use the 6502C (SALLY), which has the halt logic in the chip. | Chapter 2 "ANTIC". 3.3 "DMA contention". Chapter 3 introduction. 4.9 "Read-modify-write instructions". | `bus.c`. Correction (citation and CPU type). Refer to Disagreement D5. |
| CPU-16 | RDY (used by WSYNC) makes the 6502 extend the next read cycle. The NMOS 6502 does not stop on a write cycle when RDY is low. | 4.9. | `cpu.c`, `antic.c`. Covered. |

---

## 2. ANTIC

### 2.1 Frame and line geometry

| ID | Rule | HRM section | Core effect |
|---|---|---|---|
| ANT-01 | A line has 114 cycles on NTSC and on PAL. An NTSC frame has 262 lines (29,868 cycles). A PAL frame has 312 lines (35,568 cycles). The frame is not interlaced. | 3.3 "Clock speed". 4.2, Table 6. | `antic.c`, `sched.c`. Covered (114). New (frame counts). |
| ANT-02 | The NTSC line rate is 15.69975 kHz and the frame rate is 59.92271 Hz. The PAL line rate is 15.55655 kHz and the frame rate is 49.86074 Hz. | 4.2, Table 6. | `platform/` audio and frame pacing. New. |
| ANT-03 | The display list runs from line 8 to line 247 (240 lines maximum, also on PAL). Vertical blank starts at line 248. At line 248, ANTIC stops the display list. It continues at line 8 of the next frame. | 4.6 "Valid display list range". 4.8. | `antic.c`. New. |
| ANT-04 | ANTIC sends vertical sync to GTIA on lines 251 to 253 (NTSC) and lines 275 to 277 (PAL). | 6.2 "Blanking and sync regions". | `antic.c`, `gtia.c`. New. |
| ANT-05 | VCOUNT ($D40B) gives bits 1 to 8 of the line counter: $00 to $82 on NTSC and $00 to $9B on PAL. The CPU can read the new value from cycle 111 of the line before. On the last line of the frame, a read at cycle 111 gives $83 (NTSC) or $9C (PAL). From cycle 112, it gives $00. | 4.10. | `antic.c`. New. Refer to Open item 3. |

### 2.2 DMA steal map

| ID | Rule | HRM section | Core effect |
|---|---|---|---|
| ANT-06 | Each line has 9 refresh cycles, at cycles 25, 29, 33, 37, 41, 45, 49, 53 and 57, also in vertical blank. If playfield DMA uses a refresh cycle, the refresh moves to the next free cycle. Only one refresh can wait at a time, and ANTIC drops the subsequent blocked refresh cycles. This occurs only on the first line of modes 2 to 5, where only 1 or 2 refreshes occur. In wide character modes, the last refresh can move to cycle 105 or 106. | 4.14 "Memory refresh DMA". | `antic.c` steal map. Correction. Refer to Disagreement D3. |
| ANT-07 | During refresh, the RAM does not drive the data bus. The memory configuration sets the bus value. It is the pull-up value or a value that floats. | 4.14 "Memory refresh DMA". | `bus.c`. New. |
| ANT-08 | Missile DMA occurs at cycle 0. The display list instruction fetch occurs at cycle 1. Player DMA occurs at cycles 2 to 5. An LMS or jump instruction fetches its address at cycles 6 and 7. These fetches occur at the start of the line where the mode line starts. | 4.13 "P/M DMA timing". 4.14 "Display list DMA". | `antic.c` steal map. Correction (input not in the list of five). Refer to Disagreement D2. |
| ANT-09 | ANTIC fetches the display list instruction only on the first line of a mode line. It fetches a JVB instruction only one time, not on each line until vertical blank. | 4.14 "Display list DMA". | `antic.c`. New. |
| ANT-10 | P/M DMA occurs only on lines 8 to 247. DMACTL ($D400) bit 3 enables player DMA. Bit 2 enables missile DMA. When player DMA is on, missile DMA is also on. One-line and two-line resolution use the same DMA cycles. Only the address is different. | 4.13. | `antic.c`. New. |
| ANT-11 | A change to P/M DMA in DMACTL must occur a minimum of 2 cycles before the DMA cycle. A write at cycle 113 does not stop the missile DMA at cycle 0 of the next line. | 4.13 "P/M DMA enable timing". | `antic.c` steal map. Correction. Refer to Disagreement D1. |
| ANT-12 | Playfield fetch window: narrow 64 cycles, standard 80 cycles, wide 96 cycles. All three have the same center. Each wider setting adds 8 cycles on each side. | 4.14 "Playfield DMA". | `antic.c`. Covered (input). |
| ANT-13 | Fetch rate: one fetch each 8 cycles for modes 8 and 9. One fetch each 4 cycles for modes 6, 7, A, B and C. One fetch each 2 cycles for modes 2 to 5 and D to F. | 4.11 "Fetch rates". 4.12, Table 7. | `antic.c`. Covered (input). |
| ANT-14 | First fetch cycle (narrow, standard, wide): bitmap modes 28, 20, 12. Character name fetch 26, 18, 10. The character data fetch occurs 3 cycles after its name fetch. | 4.11 "Fetch rates". 4.14 "Mapped mode playfield DMA" and "Character mode playfield DMA". | `antic.c`. Correction (first-line state not in the list of five). Refer to Disagreement D2. |
| ANT-15 | Bitmap modes fetch data only on the first line of the mode line. Character modes fetch names only on the first line, and fetch character data on each line. Modes 5 and 7 also fetch character data on each line. A 48-byte line buffer keeps the names or the bitmap data. | 4.11 "Line buffering". 4.14. | `antic.c`. Correction (first-line state). Refer to Disagreement D2. |
| ANT-16 | Horizontal scroll (HSCROL, $D404): with scroll on, the fetch window becomes one step wider (narrow to standard, standard to wide). Wide stays wide. The fetch moves one cycle after its usual cycle for each increase of 2 in HSCROL. An odd value adds one more color clock of delay in ANTIC. Even and odd values have the same DMA cycles. | 4.7 "Effects on playfield DMA". 4.14 "Playfield DMA". | `antic.c`. Covered (input). |
| ANT-17 | Hardware stop: a playfield fetch at cycle 106 or after does not use the bus and does not halt the CPU ("virtual DMA"). But ANTIC reads the data bus on that cycle and uses the value as playfield data. ANTIC also increments the memory scan counter. This occurs only at wide fetch width. | 4.7 "Effects on playfield DMA". 4.14 "Virtual DMA cycles", Figure 5. | `antic.c`, `bus.c`, `gtia.c`. Correction. Refer to Disagreement D4 and Open item 4. |
| ANT-18 | Mid-line playfield width changes (DMACTL bits 1 and 0): the last cycle for a write that changes the playfield start is 24 (narrow), 16 (standard) or 8 (wide). The last cycle for a write that changes the stop is 88, 96 or 104. With horizontal scroll, add 1 cycle for each increase of 2 in HSCROL. A write on these cycles has an effect. A write after them does not. | 4.11 "Dynamic changes to playfield width". 4.14 Figure 6. | `antic.c` steal map. Correction. Refer to Disagreement D1. |
| ANT-19 | If playfield DMA is off before the playfield starts, the memory scan counter and the line buffer do not change. If it goes off after the playfield starts, the counter continues and the line buffer loads the bus value at the usual times. The playfield shows the background color while DMA is off. | 4.11 "Line buffering" and "Disabling playfield DMA". | `antic.c`, `gtia.c`. New. |
| ANT-20 | The HRM gives the DMA cycle map for each mode, width and HSCROL value as charts. The text copy of the HRM does not keep the charts. Slice S4 compared the core with the charts in the PDF. | 4.14 "DMA timing charts". | `antic.c`. Compared. Refer to Open item 10 and section 6.3. |

### 2.3 NMI (DLI and VBI)

| ID | Rule | HRM section | Core effect |
|---|---|---|---|
| ANT-21 | VBI: ANTIC starts the NMI at the start of line 248. DLI: ANTIC starts the NMI at the start of the last line of a mode line that has bit 7 set. A DLI bit on a JVB instruction ($C1) gives a DLI on each line until line 248. If vertical scroll makes a mode line shorter, the DLI occurs on the last line of the shorter mode line. | 4.8 "Enabling interrupts" and "Triggering a DLI". | `antic.c`, `sched.c`. Covered (event). New (line rules). |
| ANT-22 | NMIST ($D40F) bits 7 (DLI) and 6 (VBI) become 1 from cycle 7. ANTIC pulls the NMI line at cycle 8. The CPU starts the 7-cycle NMI sequence at the first instruction boundary at cycle 10 or after. The earliest first handler instruction is at cycle 17, without DMA. | 4.8 "Reading interrupt status", "Interrupt dispatch timing" and "DLI timing". 4.14 Figure 6. | `antic.c`, `cpu.c`. New. |
| ANT-23 | NMIEN ($D40E): a write that enables an NMI must occur by cycle 7. A write that disables it must occur by cycle 8. If the enable write occurs on cycle 7 (the last permitted cycle), the NMI sequence starts at cycle 11, not 10. | 4.8 "Enabling interrupts" and "Interrupt dispatch timing". | `antic.c`. New. The disable deadline: refer to Disagreement D13. |
| ANT-24 | NMIEN does not change the NMIST bits. ANTIC sets the status also for a disabled NMI. ANTIC clears the DLI bit at line 248. A DLI clears the VBI bit. The reset bit (bit 5) stays 1 until a write to NMIRES ($D40F). A write to NMIRES clears the status bits but does not stop an NMI. | 4.8 "Reading interrupt status". Chapter 14, NMIST and NMIRES. | `antic.c`. New. |
| ANT-25 | If the CPU starts an IRQ sequence at cycle 4, the NMI of cycle 8 does not occur. NMIST changes as usual. If the CPU starts an IRQ sequence at cycles 5 to 9, the NMI replaces that sequence and runs before its usual cycle. An instruction that is not an interrupt sequence (also a 7-cycle instruction) cannot cause the loss. | 4.8 "Interrupt dispatch timing" and "Missed NMIs". 3.4 Figure 2. | `cpu.c`, `antic.c`. New. |
| ANT-26 | A write to VSCROL ($D405) that changes if a DLI occurs on the current line must occur by cycle 5. A write after cycle 5 changes only the height of the mode line. | 4.8 "DLIs and writes to VSCROL". | `antic.c`. New. |
| ANT-27 | On the 400 and 800, the Reset key drives RNMI on ANTIC. The Reset NMI occurs only if the key stays down across the start of vertical blank. It occurs together with the VBI. NMIST bits 5 and 6 become 1 together. NMIEN cannot mask this NMI. | 4.8 "System Reset NMI". | `antic.c`, `machine.c`. Covered (route). New (timing). |

### 2.4 WSYNC

| ID | Rule | HRM section | Core effect |
|---|---|---|---|
| ANT-28 | A write to WSYNC ($D40A) on cycle 103 or before makes the CPU wait until cycle 105 of the same line. A write on cycle 104 or after makes the CPU wait until cycle 105 of the next line. | 4.9 "Deadline for writes to WSYNC". 4.14 Figure 6. | `antic.c`, `cpu.c`. Covered. |
| ANT-29 | WSYNC pulls RDY low. One more cycle goes by after the write. If that cycle is free, the CPU does the first cycle of the next instruction there. Then it waits until cycle 105. Thus the next instruction seems to start at cycle 104. | 4.9. | `cpu.c`. Covered. |
| ANT-30 | The restart moves to a subsequent cycle in these conditions: if DMA uses the cycle after the write, the next instruction starts at cycle 105. If playfield DMA uses cycle 105, add 1 cycle. If refresh uses cycle 105, add 1 cycle. If playfield DMA uses 105 and refresh moves to 106, add 2 cycles. The total range is 3 cycles. | 4.9. 4.14 "Memory refresh DMA". | `antic.c`, `cpu.c`. Covered. |
| ANT-31 | RMW to WSYNC (for example INC WSYNC): the 6502 does the second write also when RDY is low. Thus the next instruction starts at cycle 105, also when DMA uses the cycle after the write. The two writes must occur by cycle 103. If the writes occur at cycles 103 and 104, the next instruction starts at cycle 105. But its second cycle waits until cycle 105 of the next line. | 4.9 "Read-modify-write instructions". 4.14 Figure 6 note 3. | `cpu.c`, `antic.c`. Correction. Refer to Disagreement D6. |
| ANT-32 | While RDY is low, the CPU does its current read cycle again and again. This read is the first or second byte of the next instruction. A read-sensitive address sees many reads. | 4.9 "Bus activity during WSYNC". | `cpu.c`, `bus.c`. Covered. |
| ANT-33 | WSYNC and interrupts: the CPU cannot accept an interrupt until the WSYNC wait stops. Usually the CPU does the write to WSYNC, then the next instruction, then the interrupt sequence. Exception: an NMI can come before the poll point of the instruction that writes WSYNC. Then the CPU waits on the interrupt sequence, and the handler runs directly after the WSYNC write. | 4.9 "Interrupt delays due to WSYNC". 3.4 "Interrupt timing". | `cpu.c`. Correction. Refer to Disagreement D7. |

---

## 3. GTIA

| ID | Rule | HRM section | Core effect |
|---|---|---|---|
| GTI-01 | A line has 228 color clocks (2 for each cycle). The displayed range is $22 to $DD (188 color clocks). Position $80 is the first color clock to the right of the center. | 6.2 "Horizontal positions". | `gtia.c`. New. |
| GTI-02 | Playfield positions: narrow $40 to $BF (128 cc), standard $30 to $CF (160 cc), wide $20 to $DF (192 cc). ANTIC clips the wide playfield to $2C to $DD. In the clipped part, the background color shows, but players and missiles can show in $22 to $2B. | 6.2 "Horizontal positions". 6.5 "Player/missile positioning". | `gtia.c`. New. |
| GTI-03 | Anchor for cycle to color clock: the HRM gives one point. A color register write on cycle 65 shows at $81, with a delay of 1 color clock. Thus cycle 65 aligns with position $80. The HRM does not give a general formula. The slice S5 measurement gives position = 2 x cycle + delay, with a color write on cycle 65 at $83 (open item 7). | 6.10 "Color register changes", Table 18. | `gtia.c`, `reglog.c`. Refer to Open item 7 and section 6.4. |
| GTI-04 | Each class of GTIA register has a delay from the write to its effect on the display. Table GTI-04 below gives the values. | 6.10, Table 18. | `gtia.c` delay table. Correction (citation, and the ranges). Refer to Disagreement D8 and section 6.1. |
| GTI-05 | A write to GRAFPn or GRAFM changes the image only at the next trigger of that object, when its shift register loads. A size change has an effect immediately, with the current shift state. | 6.5 "Shift triggering and timing" and "Mid-image size changes". 6.10. | `gtia.c`. New. |
| GTI-06 | GTIA compares the object position with its horizontal counter on each color clock. If the CPU moves an object to the left of the current position, the object does not trigger on that line. If the CPU moves it to the right, the object can trigger again. The shift registers run also in horizontal and vertical blank. | 6.5 "Player/missile positioning" and "Shift triggering and timing". | `gtia.c`. New. |
| GTI-07 | GTIA loads GRAFP0 to GRAFP3 and GRAFM from ANTIC DMA at the start of each line, if GRACTL ($D01D) bits 0 and 1 enable it. When GTIA does not load, the registers keep their last value. | 6.5 "Player/missile graphics DMA". | `gtia.c`. New. |
| GTI-08 | GTIA sets its horizontal counter again at the start of each horizontal blank from ANTIC. In vertical blank, the counter runs free with a period of 228 color clocks. | 6.2 "Blanking and sync regions" and "Effects on horizontal sync". | `gtia.c`. New. |
| GTI-09 | GTIA sets a collision bit only when its display logic processes the location on the line. Collisions occur only at positions $22 to $DD and on lines 8 to 247. The bits stay set until a write to HITCLR ($D01E). | 6.6 "Collision detection mechanism", "Horizontal and vertical blank" and "Resetting collision latches". | `gtia.c`. Covered (invariant 3). |
| GTI-10 | In modes 2, 3 and F, a 1 bit is PF2 for collisions. GTIA uses the two hires pixels of each pair as one pixel. | 6.6 "Playfield collisions". | `gtia.c`. New. |
| GTI-11 | CONSOL ($D01F): bits 0 to 2 are Start, Select and Option. Bit 3 is the console speaker. A 1 written to a bit pulls that line low, and the line then reads 0. The HRM gives no timing for CONSOL. | 6.11 "Console switches". | `gtia.c`. Covered (chip). Refer to Open item 9. |

**Table GTI-04.** Delay for a write on cycle 65 (HRM 6.10, Table 18). The positions in the right column are the HRM values. The core adds each delay to 2 x cycle, so its positions are 2 color clocks after these (open item 7, section 6.4).

| Register class | Delay | First changed position |
|---|---|---|
| Color registers | 1 cc | $81 |
| PRIOR ($D01B) bits 0 to 3 and 5 | 2 cc | $82 |
| PRIOR bit 4 | 2 to 3 cc. SallyPort uses 3 cc (owner decision 8). | $83 |
| PRIOR bits 6 and 7 | 3 to 5 cc, usually 4. SallyPort uses 3 cc (owner decision 8). | $83 |
| P/M graphics (GRAFPn, GRAFM) | 3 cc | $83 |
| P/M position and size | 5 cc | $85 |

---

## 4. POKEY

| ID | Rule | HRM section | Core effect |
|---|---|---|---|
| POK-01 | Clock bases: the machine clock (1.78977 MHz NTSC), the 64 kHz clock (machine clock divided by 28, 63.920 kHz NTSC) and the 15 kHz clock (machine clock divided by 114, 15.700 kHz NTSC). AUDCTL ($D208) bit 0 selects 15 kHz (1) or 64 kHz (0) for all channels. Bits 6 and 5 put channels 1 and 3 on the machine clock. Bits 4 and 3 link channels 1+2 and 3+4. | 5.3 "Countdown timers" and "Linked timers". 5.4, Table 9. | `pokey.c`. New. |
| POK-02 | The 64 kHz and 15 kHz clocks have no fixed phase to ANTIC. The phase starts when initialization mode stops (SKCTL, $D20F). The 15 kHz clock then stays at the same offset in each line. | 5.4. | `pokey.c`. New. Refer to Open item 8. |
| POK-03 | Timer period with AUDFn = N ($00 gives divisor 1): machine clock N+4 cycles. 64 kHz clock (N+1) x 28 cycles. 15 kHz clock (N+1) x 114 cycles. | 5.3 "Timer period". | `pokey.c`. New. |
| POK-04 | Linked timers (16-bit, N = low AUDF + 256 x high AUDF): machine clock N+7 cycles. 64 kHz and 15 kHz as in POK-03. The high timer fires 3 cycles after the low timer at the end of each high-timer period. The low timer fires (high AUDF + 1) times for each period of the high timer. | 5.3 "Linked timers" and "Linked timer fire timing". | `pokey.c`. New. |
| POK-05 | A timer loads AUDFn only at the start of each period, thus a write to AUDFn has an effect at the next reload. The first reload occurs 3 cycles after the STIMER write. A reload occurs 1 cycle before the timer IRQ bit changes in IRQST. Example: AUDF1 = 0 on the machine clock, with STIMER at cycle T. The reloads occur at T+3 and T+7, and the IRQST bit changes at T+8. In linked mode, the low timer reload moves 3 cycles after this. | 5.3 "Reload timing" and "STIMER preemption", Figure 8. | `pokey.c`. New. |
| POK-06 | STIMER ($D209 write): all timers reload, and the output flip-flops go to 1. STIMER does not fire a timer. It gives no IRQ and no clock pulse. It does not change the phase of the 64 kHz and 15 kHz clocks. An STIMER write stops the next underflow if it occurs 4 or more cycles before the IRQST change. | 5.3 "Resetting the timers" and "STIMER preemption". | `pokey.c`. New. |
| POK-07 | IRQEN ($D20E write) enables each source. IRQST ($D20E read) shows the pending sources. For a disabled source, the IRQST bit is always 1 (not pending), but not for bit 3. A disabled source does not keep an interrupt until a subsequent enable. Bit 3 (serial output complete) has no latch and follows the current state. POKEY keeps the IRQ line asserted until IRQEN clears all pending sources. | 5.7 "Interrupt enable/status". Chapter 14, IRQST. | `pokey.c`. New. Refer to Open item 5. |
| POK-08 | A write to IRQEN that enables a source must occur a minimum of 4 cycles before the source becomes active. A write that disables a source must occur a minimum of 2 cycles before. Thus there is a 1-cycle window where an IRQ can occur after the disable write. | 5.7 "Enable/disable timing". | `pokey.c`. New. |
| POK-09 | From the IRQST change to the start of the 7-cycle IRQ sequence, there are a minimum of 2 to 3 cycles that ANTIC does not halt. The current instruction and DMA make the delay longer. The value is 3 on most machines and 2 on some (machine and temperature). SallyPort uses 2 cycles, the atari800 value (owner decision 8). | 5.7 "Interrupt timing". 5.3 Figure 8. | `pokey.c`, `cpu.c`, `sched.c`. Covered. Refer to section 6.1. |
| POK-10 | IRQEN has no defined value at power-on, because POKEY has no reset pin. | 5.7 "Initial interrupt state". | `machine.c`. New. Refer to Open item 8. |
| POK-11 | Keyboard scan: the 15 kHz clock drives the scan. POKEY examines one key of 64 on each 15 kHz tick. A full scan uses 64 ticks (64 x 114 = 7,296 cycles, about 4 ms). With debounce on (SKCTL bit 0), a key must show on two scans before POKEY sets KBCODE ($D209 read), clears SKSTAT bit 2 and asserts the keyboard IRQ (IRQST bit 6). | 5.8 "Scan timing" and "Scan algorithm". | `pokey.c`. New. |
| POK-12 | The keyboard IRQ follows the 15 kHz clock. Thus the cycle where initialization mode stopped sets its offset in the line. If that occurred near cycle 32 of a line, keyboard IRQs can hit cycle 4 and cause the loss of an NMI (ANT-25). | 5.8 "Scan timing". | `pokey.c`. New. |
| POK-13 | The polynomial counters run at 1 bit for each machine cycle. RANDOM ($D20A read) shifts one bit each cycle. When initialization mode stops, the counters start from zero and count immediately. | 5.5. | `pokey.c`. New. |

---

## 5. Disagreements with ARCHITECTURE.md section 4

The HRM line numbers refer to the text copy of the HRM (`hw.txt`, from pdftotext) that this check used.

### 5.1 Contradictions

- **D1. ANTIC cannot make the steal map one time at the start of the line.**
  - ARCHITECTURE says: at the start of each scan line, ANTIC makes a 114-entry map.
  - The HRM shows that the CPU can change the DMA cycles in the line. A DMACTL write changes the playfield start up to cycle 24, 16 or 8, and the stop up to cycle 88, 96 or 104 (HRM 4.11 "Dynamic changes to playfield width", lines 3895 to 3916). An HSCROL write moves these limits. A P/M DMA change has an effect 2 cycles after the write (HRM 4.13, line 4298).
  - **Correction:** after a CPU write to DMACTL or HSCROL, ANTIC must calculate the map again from the current cycle to the end of the line.
- **D3. Blocked refresh cycles do not all move.**
  - ARCHITECTURE says that refresh DMA can move to subsequent cycles, and cites HRM 4.9.
  - HRM 4.14 (lines 4306 to 4310) says: the blocked refresh moves to the next free cycle, only one refresh can wait at a time, and ANTIC drops the subsequent blocked refreshes.
  - **Correction:** add the drop rule, and cite 4.14.
- **D4. Not all ANTIC fetch cycles halt the CPU.**
  - ARCHITECTURE says that ANTIC DMA stops the CPU on all cycles. It also says that GTIA draws only from data that ANTIC fetched from memory.
  - HRM 4.14 "Virtual DMA cycles" (lines 4370 and 4371) and HRM 4.7 (lines 3354 to 3357) say: a playfield fetch at cycle 106 or after does not halt the CPU, but ANTIC reads the bus value and uses it as playfield data. For these virtual cycles, the data is the value that the CPU puts on the bus on that cycle.
  - **Correction:** do not put virtual cycles in the steal map. Record the bus value of those cycles for ANTIC.
- **D5. The 800 does not use the 6502C.**
  - ARCHITECTURE says that the 6502C (SALLY) has the halt logic built in, and cites chapter 2.
  - The HRM chapter 3 introduction (lines 1765 to 1768) says that the 400 and 800 use the NMOS 6502 with external halt circuits, and that the 6502C came after them. The HRM gives no timing difference between the two. Also, chapter 2 (line 1177) does not say "write cycles". The HRM text that shows halt on write cycles is HRM 4.9 (lines 3788 to 3790): the RMW write occurs on the next available cycle.
  - **Correction:** change the CPU name for the 800 and add the 4.9 citation.
- **D6. RMW to WSYNC at cycles 103 and 104.**
  - ARCHITECTURE says that the second write occurs at all times and the next instruction starts at cycle 105.
  - HRM 4.9 (lines 3792 to 3795) and Figure 6 note 3 (line 4813) say: the two writes must occur by cycle 103. If the writes occur at 103 and 104, the next instruction starts at 105. But its second cycle waits until cycle 105 of the next line.
  - **Correction:** add this condition.

### 5.2 Omissions

- **D2. The steal map must have more than five inputs.** ARCHITECTURE gives five inputs. The HRM also makes these inputs necessary:
  - The first line of the mode line, or a subsequent line. Character data, character names and bitmap data change with this (HRM 4.11, lines 3846 to 3848. HRM 4.14, lines 4347 to 4366).
  - Display list DMA at cycle 1, and the LMS or jump address at cycles 6 and 7 (HRM 4.14, lines 4320 to 4322).
  - The line number. P/M DMA occurs only on lines 8 to 247 (HRM 4.13, line 4284), and the display list stops in vertical blank (HRM 4.6, lines 3275 to 3279).
- **D7. WSYNC with an NMI before the poll point.** ARCHITECTURE does not give the condition where the CPU waits on the interrupt sequence (HRM 4.9, lines 3771 to 3775).
- **D8. The GTIA delay table.**
  - ARCHITECTURE cites RS Part II C.6 for 1 to 5 color clocks. The values agree with HRM 6.10 Table 18 (lines 7688 to 7700). Cite HRM 6.10.
  - PRIOR bit 4 and bits 6 and 7 have a range, not one value. A GRAFPn write has an effect only at the next object trigger (line 7704).
- **D9. Interrupt special conditions.** ARCHITECTURE says only that the CPU polls at the 6502 poll point. Add the conditions of CPU-09 to CPU-13 and ANT-25 (HRM 3.4, lines 2037 to 2153. HRM 4.8, lines 3682 to 3688).
- **D10. Console keys in section 15.**
  - Section 4 puts CONSOL in GTIA. This agrees with HRM 6.11 (line 7748).
  - But section 15 gives "console keys" to `pia.c`, and REQUIREMENTS FR-24 gives console keys to the PIA. This is not a section 4 error. Correct section 15 and FR-24.

These rules in ARCHITECTURE section 4 agree with the HRM:

- The WSYNC deadlines 103 and 104, and the restart at 105 (4.9).
- The one-cycle run of the next instruction after a WSYNC write (4.9).
- The restart delays from DMA at cycles 105 and 106 (4.9).
- The CPU read that occurs again and again while WSYNC holds RDY low (4.9).
- The minimum IRQ delay of 2 to 3 cycles (5.7).
- The Reset paths on the 800 and on the XL (4.8, 2.4).
- Interrupts only at instruction boundaries (3.4).

---

## 6. Open items

1. **Interrupt poll cycle.** The HRM does not give the cycle in each instruction where the 6502 samples IRQ and NMI. It says only that the 6502 must have two cycles to acknowledge an NMI (4.8). Slice S2 (2026-12-05) uses this rule, from the HRM 3.4 and 4.8 examples and from Altirra 4.40 (`cpumachine.inl`, `cpu.cpp`):
   - Each instruction polls before its last cycle. A line counts if it was asserted on a cycle before the poll. This agrees with the HRM example "NMI at cycle 8, first handler cycle 10".
   - A branch polls before its second cycle. It polls again before its fourth cycle only if it goes to a different page (CPU-11).
   - In an IRQ or BRK sequence, an NMI that starts 2 or more cycles before the status push changes the sequence into an NMI sequence. The CPU does not see an NMI that starts on the cycle of the status push (CPU-12).
   - `tests/test_cpu_core.c` does a test of CPU-07 to CPU-14 with this rule.

   Altirra counts the two cycles of CPU-14 as cycles where ANTIC does not halt the CPU. Slice S4 (2026-12-06) added the DMA halt and found that the S2 poll rule gives the same result. The two cycles are always the second-to-last and the last CPU access of the instruction, because a DMA cycle is not a CPU access. Thus `bus.c` does not have to keep a different count.

   For the WSYNC wait, Altirra moves the NMI assert time when RDY goes high. The core polls again at the cycle where the held access occurs (`SP_REPOLL` in `core/cpu_ops.h`). `tests/test_antic.c` (`test_wsync_nmi`) does a test of this.

   One item stays open: do a test of CPU-11, ANT-22 and ANT-25 against the oracle.
2. **Data of the RMW dummy write.** The HRM says that the dummy cycle is a write (3.3). It does not give the data. Do a measurement in the oracle with INC on a write-strobe register.
3. **VCOUNT change cycle.** HRM 4.10 (line 3814) says that the new VCOUNT value shows from cycle 111. The note below HRM Figure 6 (line 4809) says "cycle 100 or later". These do not agree. Do a measurement with Altirra and atari800.
4. **Playfield DMA on cycle 105.** HRM 4.9 (lines 3738 to 3742) and 4.14 (line 4332) say that playfield DMA can use cycle 105, and that the stop is after cycle 105. HRM 4.12 (line 4028) says that playfield DMA is suppressed on cycles 105 to 111 and 0. These do not agree for cycle 105.

   Closed by slice S4 (2026-12-06). The DMA charts (open item 10) show a fetch that halts the CPU on cycle 105 and virtual fetches from cycle 106. Altirra 4.40 agrees (`UpdateDMAPattern` in `src/Altirra/source/antic.cpp` makes cycles 106 to 114 virtual). The core uses this rule.
5. **IRQST polarity.** HRM 5.7 (line 5930) says that the IRQST bit becomes 1 for an active interrupt. The IRQST register table in chapter 14 (lines 22959 to 22961) says 0 is pending, and 1 is not active or disabled. Use the chapter 14 table. Do a check against the oracle.
6. **Delays with a range.** Closed on 2026-12-05 by owner decision 8. Refer to section 6.1.
7. **Cycle to color clock formula.** The HRM gives only the anchor of GTI-03 (cycle 65 at $80). A formula of position = 2 x cycle - 2 agrees with the anchor, but the HRM does not give it. Do a measurement against the oracle frame buffer before `gtia.c` uses it.

   Closed by slice S5 (2026-12-06). The formula 2 x cycle - 2 does not agree with the oracle. The core puts the effect of a write on cycle C at position 2 x C + delay. Altirra 4.40 uses this formula (`src/Altirra/source/gtia.cpp`), and the atari800 frames agree with it. Refer to section 6.4. The constant is `SALLY_GTIA_WRITE_BASE` (0) in `core/gtia.h`.
8. **Power-on state.** The HRM does not give the power-on phase of the 64 kHz and 15 kHz clocks, the polynomial counters or IRQEN (5.4, 5.5, 5.7). The OS sets initialization mode, but the cycle where it stops sets the phase (POK-02, POK-12). The core must use a fixed power-on state. Make it agree with the oracle.

   RAM: slice S3 sets all RAM to $00 at power-on, as atari800 7.2.1 does (`MEMORY_dFillMem(0x0000, 0x00, ...)` in `src/memory.c`). HRM 2.3 does not give a specified power-on RAM content. Altirra 4.40 fills the RAM with a DRAM pattern by default.
9. **CONSOL timing.** The HRM gives no timing for CONSOL reads or for the speaker bit (6.11). Not given in the HRM.
10. **DMA charts.** HRM 4.14 gives the DMA cycle map for each mode, width and HSCROL value as charts on pages 90 to 96. The text copy does not keep them. Owner decision 9 moves this compare to slice S4: compare the steal map tables with the charts in the PDF before `antic.c` uses them.

    Closed by slice S4 (2026-12-06). Refer to section 6.3. Result: 340 rows (the 119 chart rows, for each mode of their group). No difference on a cycle that halts the CPU.
11. **Exact keyboard IRQ cycle.** The HRM gives the scan state machine (5.8), but not the cycle offset of the IRQ from the 15 kHz tick. Not given in the HRM. Do a measurement.
12. **External halt on the 800.** The HRM gives no timing difference between the 800 halt circuits and the 6502C (Chapter 3 introduction). The core uses one model. Do a check against the oracle in 800 mode.
13. **PAL vertical sync lines.** HRM 6.2 (lines 6656 and 6783) gives lines 275 to 277. HRM 4.7 (line 3321) gives 275 to 278. This is not v0.1 scope (NTSC only), but record it.
14. **Serial port scope.** REQUIREMENTS FR-23 puts the serial port in v0.1. Section 7 of this file defers the detailed serial timing. The owner must make a decision.


### 6.1 Values from the oracle (owner decision 8, 2026-12-05)

The owner wrote: "measure atari800's values and pick them".

The test program is `harness/probe/delay/delay.asm` (original code, assembled with MADS). The probe is `harness/probe/delay_probe.c`. The assembler command is `mads -d:TEST=t -d:SHIFT=s -d:NOPS=18 -o:delay_t<t>_s<s>.xex delay.asm`, for TEST 1 to 6 and SHIFT 0 and 1. On 2026-12-05, a Linux build (MADS 2.1.9 from source, libatari800 with zig cc for Linux) gave the same 12 results as the table below. Each scan line is a mode E line with a fixed delay after a WSYNC write. The probe reads the color index along row 100.

The table gives the first changed horizontal position for the same write cycle. Shift 1 moves the write one cycle after shift 0.

| Test write | Shift 0 | Shift 1 | Offset after a color register write |
|---|---|---|---|
| COLBK (reference) | $77 | $7B | 0 |
| PRIOR $10 (bit 4, fifth player) | $79 | $7D | 2 cc |
| PRIOR $01 to $04 (bits 0 to 3, playfield over missiles) | $79 | $7D | 2 cc |
| PRIOR $80 (bits 6 and 7, mode 10) | $79 | $7D | 2 cc |
| PRIOR $C0 (bits 6 and 7, mode 11) | $79 | $7D | 2 cc |

The source of atari800 agrees: `ANTIC_UpdateScanlinePrior` in `src/antic.c` adds 2 cc to the color register position for each PRIOR bit. The PRIOR $40 test (mode 9) shows no change, because mode 9 adds the data luminance to COLBK, and the test data is 0.

A color register write has an effect 1 cc after the write (GTI-04). Thus atari800 uses 3 cc for all PRIOR bits. The selected values are:

| Delay | HRM | Selected | Source of the value |
|---|---|---|---|
| IRQ (POK-09) | 2 to 3 cycles | 2 cycles | atari800 `src/cpu.c`. The CPU starts the IRQ sequence after the current instruction if the timer IRQ starts on or before the second-to-last cycle of the instruction. The 7-cycle sequence then starts 2 cycles after the IRQ. |
| PRIOR bit 4 | 2 to 3 cc | 3 cc | Measured (table above). |
| PRIOR bits 6 and 7 | 3 to 5 cc | 3 cc | Measured (table above). |

Notes:

1. The IRQ value comes from the atari800 source, not from a frame measurement. The frame buffer cannot show the IRQ delay apart from the POKEY timer model. The co-simulation tests of slice S5 will show it. Altirra 4.40 uses 3 cycles (`cycle - mIRQAssertTime >= 3` in `src/Altirra/source/cpu.cpp`).
2. **New disagreement D11, PRIOR bits 0 to 3 and 5.** The HRM gives 2 cc. atari800 gives 3 cc (measured).

   Altirra 4.40 also gives 2 cc. The color write goes to the renderer at X + 1 cc, and the PRIOR write goes to the priority logic at X + 2 cc (`src/Altirra/source/gtia.cpp`, where X is the beam position times 2).

   These bits do not have a range in the HRM, so decision 8 does not apply to them. The core uses 2 cc. A TC-03 compare against atari800 then has a 1 cc difference where a program changes the priority bits in a scan line. Altirra is the arbiter (SUCCESS_CRITERIA oracle disagreement policy).
3. **Oracle build defect.** The atari800 7.2.1 configure script sets `WANT_NEW_CYCLE_EXACT=yes` for the libatari800 target, but `config.h` does not get the macro `NEW_CYCLE_EXACT`. Without this macro, atari800 does not draw a register change in the middle of a scan line, and the timer IRQ cycle is not exact. The harness build must add `-DNEW_CYCLE_EXACT` (`docs/frame_contract.md` section 1). The E2 measurements give the same results with the corrected build.

### 6.2 Disagreement found in slice S3 (2026-12-06)

**D12, read from an address with no device.** On the 800, these addresses have no device: $C000-$CFFF, $D100-$D1FF, $D500-$D5FF (no cartridge control), $D600-$D7FF.

| Source | Value of the read |
|---|---|
| HRM 2.3 "Floating data bus" | The data bus floats on the 400/800. The read gives the byte of the previous cycle. On the 800, a second I/O data bus has its own floating value. |
| Altirra 4.40 | The last data bus value (`ReadFloatingDataBus`). The second I/O bus is a setting, off by default (`SetFloatingIoBusEnabled`). |
| atari800 7.2.1 | $FF. `src/memory.c` fills $C000-$CFFF with $FF, and the handlers for $D1xx, $D5xx and $D6xx give $FF. |

The core follows Altirra: one floating bus value (`sally_bus.data`). The field `sally_bus.unmapped_ff` selects the atari800 value. The oracle harness (slice S8) can set it when a TC-03 compare shows this difference. Slice S4 must put the data bus value of each ANTIC DMA cycle into `sally_bus.data`. Refresh cycles do not change it (HRM 2.3).

### 6.3 Results of slice S4 (2026-12-06)

**DMA chart compare (open item 10).** `tools/hrm_dma_charts.py` reads the chart cells from the HRM PDF that the user downloads. It runs `harness/probe/steal_map.c` (CMake target `sally_steal_map`) for the same mode, width, HSCROL value and line. The repository keeps no chart data (HRM license). Command:

    python3 tools/hrm_dma_charts.py <HRM.pdf> build/gcc/sally_steal_map

Notes:

1. The HRM rows show the fetch width after HSCROL makes the window wider. Thus a "normal" row with HSCROL is a narrow DMACTL with scroll on.
2. Result: 340 rows, 0 rows with a difference on a P/M, display list, playfield or refresh cycle.
3. 20 rows have a difference on virtual fetches only: modes 2 to 5, wide, first line, HSCROL 6 to 14. The core does virtual name fetches on cycles 107, 109 and 111. The charts do not mark them.

   Altirra 4.40 does them, so the core keeps them. They do not change the CPU timing. They change only the line buffer bytes at the right edge.

**D13, NMIEN disable deadline.** HRM 4.8 says that a write that disables an NMI must occur by cycle 8. Altirra 4.40 reads NMIEN at the start of cycle 7, before the CPU access of that cycle (`AdvanceSpecial` in `src/Altirra/source/antic.cpp`). Thus in Altirra, a disable on cycle 7 is too late, and the last cycle is 6.

The enable rule (ANT-23) is the same in the two sources. The core follows Altirra, the arbiter. Do a measurement in the oracle.

**Not in the S4 model.** These are not in `core/antic.c`. `core/antic.h` gives the list:

- the "abnormal DMA" of HRM 4.12
- phantom P/M DMA (HRM 4.13)
- the Reset key NMI (ANT-27)
- the light pen input
- vertical sync to GTIA (ANT-04)

### 6.4 Results of slice S5 (2026-12-06)

**Cycle to color clock (open item 7).** The test program `harness/probe/delay/delay.asm` (section 6.1) writes COLBK on one cycle of each mode E line. The core runs the program and records the write cycle in the register log:

| Item | SHIFT 0 | SHIFT 1 |
|---|---|---|
| Write cycle in the core | 59 | 61 |
| First changed position in atari800 (section 6.1) | $77 | $7B |
| 2 x cycle + 1 (Altirra 4.40 formula) | $77 | $7B |
| 2 x cycle - 2 + 1 (HRM point of GTI-03) | $75 | $79 |

Thus the core uses position = 2 x cycle + delay. The HRM point of GTI-03 is 2 color clocks earlier than the two oracles. This is disagreement D14. The core follows Altirra and atari800.

**Row compare with the oracle.** `harness/probe/gtia_row.c` (CMake target `sally_gtia_row`) runs a `delay.asm` XEX in the core with no OS. It prints the color changes of one frame buffer row in the format of `harness/probe/delay_probe.c`. The oracle runs the same XEX after the OS boot. Commands:

    third_party/cache/build-libatari800-linux/probe/delay_probe delay_t<t>_s<s>.xex 100 200
    build/gcc/sally_gtia_row delay_t<t>_s<s>.xex 100 10

Result for TEST 1 to 6 and SHIFT 0 and 1 (12 rows), in the compare window of `docs/frame_contract.md` section 3 (columns 24 to 359):

| Rows | Result |
|---|---|
| TEST 1, 2, 3 and 5 (8 rows) | The same. |
| TEST 6 (2 rows) | 1 color clock difference: the core changes the PRIOR bits 0 to 3 at $78 and $7C, atari800 at $79 and $7D. This is D11 (section 6.1). The core uses the Altirra value. |
| TEST 4 (2 rows) | 1 color clock difference at $2C (columns 24 and 25). atari800 shows COLPM0 there, but PRIOR is $00 at that point of the line. The core shows COLBK. This is the first column that atari800 draws. Do a check with Altirra (slice S8). |

Outside the window, atari800 writes 0 in columns 0 to 23 and 360 to 383 (frame contract section 3). The core writes COLBK from position $22 to $DD.

The `tests/test_gtia.c` test `test_delay_program` keeps the core side of this result. It runs the same CPU program. It must give the atari800 positions, and the D11 value for TEST 6.

**D14, cycle to color clock.** Refer to the table above.

**D15, size register delay.** HRM 6.10 Table 18 gives 5 color clocks for the P/M position and size registers. Altirra 4.40 uses 5 for position and 3 for size (`src/Altirra/source/gtia.cpp`). The core uses 5 for the two (Table GTI-04). Do a measurement in the oracle.

**Delays that the HRM does not give.** The core uses the Altirra 4.40 values:

- HITCLR: 3 color clocks after the write.
- P/M DMA load into GRAFPn and GRAFM: 3 color clocks after the DMA cycle.

**Not in the S5 model.** `core/gtia.h` gives the list:

- the GTIA mode change artifacts (HRM 6.10)
- the unusual pixels of a size change between double and quadruple width (HRM 6.10)
- player loads from the data bus when ANTIC does no P/M DMA (HRM 6.5)
- the FGTIA and the CTIA
- pictures on lines 0 to 7 and on line 248 and after (the hires fault of HRM 6.2)

The shift register lockup of HRM 6.5 is in the model, because the state machine of HRM 6.5 gives it. Section 7 does not list it at this time.

### 6.5 Results of slice S6 (2026-12-06)

**Model.** `core/pokey.c` does one machine cycle at a time, on demand. It does its cycles before each register access, before each CPU interrupt poll (the bus sync hook, catch-up invariant 2), and when the host changes an input. ARCHITECTURE section 4 gives an event queue for the POKEY IRQs. The sync hook gives the same IRQ cycles without the queue. `core/pokey.h` gives the timer pipeline.

**HRM examples that the tests use.** `tests/test_pokey.c` gives each value below. 40 deliberate defects in `pokey.c` and `bus.c` each gave a failure.

| Rule | HRM example | Core |
|---|---|---|
| POK-05 | STIMER on T, AUDF1 = 0: reloads on T + 3 and T + 7, IRQST on T + 8. AUDF1 = 5: IRQST on T + 13. | Same. |
| POK-06 | STIMER on T + 4 stops the IRQ of T + 8. STIMER on T + 5 does not. | Same. |
| POK-05 | AUDF write on T + 2 changes the first period. A write on T + 3 does not. | Same. |
| POK-04 | Linked, AUDF1 = AUDF2 = 0: timer 1 on T + 8, timer 2 on T + 11, period 7. | Same. |
| POK-08 | Enable 4 cycles before the IRQ, disable 2 cycles before, one-cycle window. | Same. |
| POK-02 | Period 0 IRQ 24 (64 kHz) and 83 (15 kHz) cycles after the SKCTL write. | Same. |
| POK-13 | STA SKCTL, LDA RANDOM gives $1F. 9-bit WSYNC samples 00 DF EE 16 B9. RANDOM table of chapter 14. | Same. |
| HRM 5.5 | The 4-bit and 5-bit bit patterns. | Same. |
| POK-11 | A key registers on its second scan. Two keys with debounce on do not register. | Same. |

A CPU test runs STA STIMER, STA IRQEN, CLI and NOP. The IRQ shows on cycle 25, and the 7-cycle sequence starts on cycle 28. This agrees with POK-09 and owner decision 8.

**RANDOM against atari800.** The 17-bit sequence of the core is the same sequence as the atari800 7.2.1 sequence (`src/pokey.c`), in the same time direction. Only the start point is different.

atari800 sets its start point from the host clock (`time(NULL)`) at start-up. Thus a game that reads RANDOM does not give the same frames on two atari800 runs. The `sp-oracle` harness (slice S8) must set the start point (`POKEY_SetRandomCounter`) before a TC-03 compare. atari800 does not reset RANDOM in initialization mode, and the core does (HRM 5.5).

**Open item 5.** The core uses the chapter 14 table: an IRQST bit is 0 for a pending interrupt.

**Open item 8, POKEY power-on.** The two oracles do not agree:

| Register | atari800 7.2.1 | Altirra 4.40 | Core |
|---|---|---|---|
| KBCODE | $FF | $00 | $00 |
| IRQST | $FF | $F7 | $F7 |
| SKSTAT | $EF | $7F | $FF |
| SKCTL | $00 | $00 | $00 (initialization mode) |

For SKSTAT, the core gives the value from its state (no error, no key, serial input line high). The OS writes these registers before it uses them.

**Open item 11.** The keyboard scan uses the 15 kHz clock 2 cycles after the timer clock: W + 81 + 114 k after the SKCTL write W. This is the Altirra 4.40 value. Do a measurement.

**Choices where the HRM gives no rule.**

- Two IRQEN writes in 4 cycles: a bit latches only if IRQEN has the bit 4 cycles and 2 cycles before the IRQST change. This model gives the two HRM rules of POK-08.
- In keyboard state 2, a key that is down again goes back to state 3, as in Altirra 4.40.
- IRQEN bit 3 asserts the IRQ line on the cycle of the write.

**Not in the S6 model.** `core/pokey.h` gives the list:

- the serial port: SEROUT has no effect, and the serial output does not send data (IRQST bit 3 is 0). The OS SIO routine does not operate.
- two-tone mode and asynchronous receive
- the 1.5-cycle high-pass delay, and the DAC and mixer non-linearity (section 7)
- phantom keys of the key matrix
- the stereo POKEY

The audio output is the sum of the volumes of the channels with output 1 (0 to 60), with the cycle of each change. The band-limited resampler is in the runtime (ARCHITECTURE section 10).

### 6.6 Results of slices S8 and S9 (2026-12-06)

**Method.** `harness/oracle/sp_oracle.c` runs the core and libatari800 (atari800 7.2.1, the build of `docs/frame_contract.md`) with the same OS image, cartridge and input recording. After each frame, it compares the compare window (columns 24 to 359, all 240 rows) and RAM. `docs/frame_contract.md` section 9 gives the details.

**D16. PENV at power-on.** atari800 sets PENV to $00. The HRM and Altirra 4.40 give $FF. The core keeps $FF. The harness sets $00 in the core before a compare.

**D17. RANDOM is not cycle-exact in atari800.** atari800 7.2.1 calculates RANDOM from a counter that it adds to one time for each line, plus its own horizontal position. Its horizontal position is 1 or 2 cycles different from the hardware cycle. Thus some RANDOM values are different from the HRM values (POK-13). The core sequence is correct (section 6.5).

For a compare, the harness records each RANDOM value that the atari800 CPU reads (linker option `--wrap=POKEY_GetByte`). The core CPU gets these values in the same sequence. A dummy read by a store instruction (for example STA $D200,Y) gets no value. This is a harness change only. `core/pokey.c` does not change.

**D18. Pot counter phase.** With no paddle, the core and atari800 give PADDL3 ($0273) values that are different by 1 in some frames. This is a RAM difference only. The frames are the same. The harness does not stop on a RAM difference, because the two emulators stop a frame at cycles that are different by some cycles.

**Refresh DMA start.** atari800 (`cycle_map.c`) starts the refresh cycles of a line with no playfield DMA at cycle 28. The HRM DMA charts and Altirra 4.40 (`antic.cpp`) start them at cycle 25. The core uses 25. A test with 28 in the core did not remove a frame difference, thus this is not a cause of the results below.

**ANT-29 and ANT-33 (D7).** atari800 does not model the opcode fetch before the end of the WSYNC wait (ANT-29) or the NMI that waits on WSYNC (ANT-33). Galaxian shows the effect of ANT-33:

- In frame 21, line 130, a display list interrupt comes during STA WSYNC at $B284.
- The core starts the handler ($E891) at cycle 112, as HRM 4.9 gives. atari800 starts it at cycle 106.
- With 6 more cycles, atari800 writes HPOSM3 ($B296) before the mode 2 line DMA. One star moves by one line.
- From frame 22, the two CPUs run different instructions.

**TC-03 results.** `tools/v01_gate.py`, 18000 frames, the recordings of `tests/recordings/`, seed 0:

| Cartridge | Frames that are different | First frame | Causes (refer to the list below) |
|---|---|---|---|
| Asteroids | 11375 | 34 | A for 47 frames up to frame 546. B at frame 546, then the two programs are different. |
| Galaxian | 17856 | 21 | ANT-33 (D7) at frame 21, then the two programs are different. |
| Gridrunner | 74 | 932 | A for all 74 frames. |
| Ant-Eater | 556 | 167 | C at frame 167. B at frame 168, then the two programs are different. |
| Defender | 345 | 159 | A for all 345 frames. Also D at frame 401 (no frame difference). |

The tool for this analysis is a copy of `sp_oracle` with logs of the core DMA reads, the CPU writes and the instruction traces (diagnostic tool, not in the repository).

**A. Playfield data that the CPU changes during the line (atari800 approximation).**

atari800 reads the playfield data of a line one time. It reads it at the end of the line, or at the first GTIA register write in the line. It also does each instruction as one step at its first cycle. The core reads each byte at its DMA cycle (HRM 4.14 DMA charts, ANT-06 refresh).

Thus the result is different when the CPU writes a screen byte after its DMA cycle. The write must be in an instruction that starts in the same line.

Example: Defender frame 159, line 195. The core reads $3B9F ($44) at cycle 50, and the CPU writes $00 to $3B9F at cycle 113. atari800 shows $00. For all the frames of this type, the core result agrees with the HRM.

**B. Taken branch delay (atari800 approximation).**

HRM 3.4 "Taken branch delay" (CPU-11): a taken branch with no page cross polls for an interrupt only before its second cycle. atari800 delays the interrupt after each such branch. It also does this when the NMI started before that poll.

Example: Asteroids frame 546, line 248. BCS at $B862 starts at cycle 8, and the VBI NMI starts at cycle 8. The core starts the NMI sequence at cycle 11, after the branch (ANT-22). atari800 first does LDA $50 at $B868.

The VBI handler changes $50, so the two programs go on different paths. Ant-Eater frame 168 has the same condition (BNE at $A5BE and a DLI).

**C. GRACTL with no player/missile DMA (core defect).**

HRM 6.5 "Player/missile graphics DMA": if GRACTL enables the player and missile data but DMACTL disables the DMA, GTIA loads data from the bus. It can read the display list instruction as missile data, and it loads players from the bus at cycles 3 to 7. The core does not do this. Its player and missile data stay unchanged.

Ant-Eater frame 167 sets GRACTL $03 with DMACTL $22 for one frame. atari800 shows the missiles, and the core does not.

**D. Poll point of PHA and PHP (core defect).**

`core/cpu_ops.h` polls for an interrupt after cycle 1 of PHA and PHP. The rule (CPU-07, CPU-14) is after the second-to-last cycle, which is cycle 2. Thus an interrupt that starts on cycle 2 of PHA or PHP starts one instruction late. TC-02 cannot find this defect, because its tests have no interrupts.

Example: Defender frame 401, line 248. PHA is at cycles 7 to 9, and the VBI NMI starts at cycle 8. The core starts the NMI after the next instruction. A test build with the poll after cycle 2 removed this CPU difference. The frame results of the 5 cartridges did not change.

**Corrections of C and D (2026-12-06).**

- C: `core/antic.c` gives GTIA the bus data at the P/M DMA cycles when the DMA is off (`phantom_player`, HRM 6.5). `tests/test_gtia.c` test_phantom_pm does a check of the two cases and of GRACTL off. 9 deliberate defects each gave a failure.
- D: PHA and PHP poll after cycle 2. `tests/test_cpu_core.c` test_poll_points does a check of the poll point of each opcode. With the code before the correction, it gives a failure for PHA and PHP only.

Gate run after the corrections (18000 frames):

| Cartridge | Frames that are different | First frame | Causes |
|---|---|---|---|
| Asteroids | 11375 | 34 | A, then B at frame 546. |
| Galaxian | 17856 | 21 | ANT-33 (D7). |
| Gridrunner | 74 | 932 | A. |
| Ant-Eater | 555 | 597 | B at frame 168, then the two programs are different. Frame 167 agrees at this time. |
| Defender | 345 | 159 | A. The CPU difference of frame 401 does not occur at this time. |

Thus TC-03 is unsatisfactory against atari800. All the differences that are left come from A, B and ANT-33 (D7), where the core agrees with the HRM. An Altirra run must make sure of them (SUCCESS_CRITERIA oracle disagreement policy). This is an owner action.

**TC-01 result.** Two `sp_run` runs of each cartridge give the same frame, RAM and audio hashes (Linux, 18000 frames).

**TC-10 result.** `sp_run`, preset `gcc-release`, 18000 frames: 12.1 to 15.2 times the NTSC speed, median 13.6. A second run after the corrections gave 15.1 to 17.1, median 16.1. The two runs used the same computer. Thus the measurement changes by approximately 20% between runs.

The target is 20. A profile (gprof) gave GTIA `do_clock` 41% of the time and the POKEY cycle step 31%.

**TC-10 after the speed changes (2026-12-06).** The changes do not change the model. They only remove work that has no effect on the output:

- GTIA: a table of the objects for each horizontal position, and a mask of the objects with a shift register that is not empty. A color clock does only these objects.
- GTIA: a cache of the priority result for each player and playfield input value. After a change to a color register or to PRIOR, GTIA calculates the cache entries again.
- GTIA: a short path for a color clock with no object, mode 0 and no hires code.
- POKEY: a full step only on a cycle with an event (a timer clock, a timer borrow or reload, STIMER, a scan, a counter mode change, an audio level change). A borrow of a 1.79 MHz timer and a fast pot scan also cause a full step.
- POKEY: between two events, the polynomial counters and the 1.79 MHz counters catch up when a step, a read or a write needs them. The counters make 3 to 12 bits in one operation.

Results:

- The frame, RAM and audio hashes of the 5 cartridges (18000 frames) are the same as before the changes.
- A scratch comparison gave the same results for `gtia.c` and `pokey.c` before and after the changes. Each got the same random register writes and reads, and each deliberate defect in the new code changed the result.
- Gate run: 21.4 to 27.8 times the NTSC speed, median 27.0.

A different process used the CPU during these runs. A second gate run on the computer with no other load gave 23.8 to 29.4, median 28.0. A run that alternated the two binaries on the computer with no other load gave 15.2 to 17.0 before the changes and 24.9 to 29.4 after the changes (best of 3 runs, 6000 frames).

---

## 7. Items deferred until after v0.1

v0.1 is the 800 with 48K, NTSC and standard 8K and 16K cartridges. These items are not necessary for v0.1:

- Abnormal playfield DMA (DMA clock and shift clock faults, safe DMACTL and HSCROL write cycles, overlapped fetches). HRM 4.12.
- The hires vertical border fault and the GTIA horizontal sync movement. HRM 6.2 "Opening the vertical border" to "Safe timing for re-enabling playfield DMA".
- PAL timing (312 lines, VCOUNT to $9B, PAL clocks). HRM 3.3, 4.2, 4.10.
- Mixed PAL and NTSC chip sets. HRM 4.2 "Mixed PAL/NTSC systems".
- 65C02 and 65C816 behavior with RDY on write cycles. HRM 4.9.
- The XL and XE Reset line and the RNMI status bit on XL and XE. HRM 2.4, 4.8.
- POKEY two-tone mode and its resync timing. HRM 5.6 "Two-tone mode".
- Serial port shift timing, asynchronous receive and force break. HRM 5.6.
- POKEY DAC non-linearity and mixer saturation. HRM 5.3 "Volume control".
- High-pass filter delay of about 1.5 cycles. HRM 5.3 "High-pass filter".
- Paddle scan timing. HRM 5.9.
- Keyboard codes with debounce off. HRM 5.8 "Key codes".
- P/M DMA mismatch between GRACTL and DMACTL (players load from bus values). HRM 6.5 "Player/missile graphics DMA".
- GTIA mode change artifacts, other than the delay of GTI-04. HRM 6.10 "GTIA mode changes".
- Unstable undocumented opcodes ($8B, $93 and others). HRM 3.5 (ARCHITECTURE section 19, question 4).
- SECAM FGTIA trigger sampling. HRM 6.11.
