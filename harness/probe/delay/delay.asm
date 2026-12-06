; delay.asm - GTIA write-delay probe for the v0.1 entry gate E1 (SallyPort harness only).
; Original test code. Assemble with MADS:  mads -d:TEST=n -d:SHIFT=s -d:NOPS=k -o:out.xex delay.asm
;   TEST 1: COLBK write (reference).        TEST 2: PRIOR = $40 write (GTIA mode 9).
;   TEST 3: PRIOR = $10 write (fifth player).  TEST 4: PRIOR = $80.  TEST 5: PRIOR = $C0.
;   TEST 6: PRIOR $01 -> $04 write (playfield over missiles), screen data $55 (PF0).
;   SHIFT 1 moves the first write one cycle later.
; Each scan line (mode E, zero data): STA WSYNC, a fixed delay, write value A to the register, restore it later.

NMIEN   = $D40E
IRQEN   = $D20E
DMACTL  = $D400
DLISTL  = $D402
DLISTH  = $D403
WSYNC   = $D40A
HPOSM0  = $D004
SIZEM   = $D00C
GRAFM   = $D011
COLPM0  = $D012
COLPF3  = $D019
COLBK   = $D01A
PRIOR   = $D01B
GRACTL  = $D01D

        org $2000
start   sei
        lda #0
        sta NMIEN
        sta IRQEN
        sta DMACTL
        sta GRACTL
        sta PRIOR
; fill the screen memory $4000-$4FFF: data 0 = background (TEST 6: $55 = PF0)
        tax
    .if TEST = 6
        lda #$55
    .endif
clr     :16 sta $4000+#*$100,x
        inx
        bne clr
        lda #$94
        sta $D016               ; COLPF0
        lda #<dl
        sta DLISTL
        lda #>dl
        sta DLISTH
; missiles: quad width, four side by side from $68 to $87, color $46; PF3 color $C8
        lda #$FF
        sta SIZEM
        lda #$46
        sta COLPM0
        sta COLPM0+1
        sta COLPM0+2
        sta COLPM0+3
        lda #$C8
        sta COLPF3
        lda #$68
        sta HPOSM0
        lda #$70
        sta HPOSM0+1
        lda #$78
        sta HPOSM0+2
        lda #$80
        sta HPOSM0+3
    .if TEST = 3 || TEST = 6
        lda #$FF
    .else
        lda #$00
    .endif
        sta GRAFM
    .if TEST = 1
        lda #$00
        sta COLBK
        ldx #$0E
        ldy #$00
    .else
        lda #$0E
        sta COLBK
        ldy #$00
      .if TEST = 2
        ldx #$40
      .elseif TEST = 3
        ldx #$10
      .elseif TEST = 6
        ldx #$04
        ldy #$01
        sty PRIOR
      .elseif TEST = 4
        ldx #$80
      .else
        ldx #$C0
      .endif
    .endif
        lda #$22
        sta DMACTL

loop    sta WSYNC
    .if SHIFT = 1
        bit $00
        :NOPS-1 nop
    .else
        :NOPS nop
    .endif
    .if TEST = 1
        stx COLBK
    .else
        stx PRIOR
    .endif
        :6 nop
    .if TEST = 1
        sty COLBK
    .else
        sty PRIOR
    .endif
        jmp loop

; display list: 24 blank lines, then 192 mode E lines of zero data
; (atari800 draws a mid-line change only on a playfield line)
        .align $100
dl      .byte $70, $70, $70
        .byte $4E, $00, $40
        :191 .byte $0E
        .byte $41, <dl, >dl

        run start
