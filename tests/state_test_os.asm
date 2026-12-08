; state_test_os.asm - a synthetic OS ROM ($D800-$FFFF) for tests/test_state.c.
; Not Atari code. It keeps each chip busy, so that a snapshot at any cycle
; holds a lot of state: a display list with a DLI on 20 mode lines, a VBI,
; WSYNC, players and missiles, two POKEY audio channels, a POKEY timer IRQ
; and RANDOM.
;
; Assemble with the pinned MADS (third_party/manifest.toml, mads):
;   mads tests/state_test_os.asm -o:state_test_os.bin
; tests/test_state.c holds the bytes from $E000 and the three vectors.

        opt h-
        org $E000

reset   sei
        cld
        ldx #$FF
        txs
        ldx #0
copy    lda dltab,x
        sta $3000,x
        inx
        cpx #dlend-dltab
        bne copy
        ldx #0
fill    txa
        sta $3100,x
        sta $3200,x
        sta $3300,x
        sta $3400,x
        inx
        bne fill
        lda #<$3000
        sta $D402           ; DLISTL
        lda #>$3000
        sta $D403           ; DLISTH
        lda #$20
        sta $D407           ; PMBASE $2000
        lda #$3E
        sta $D400           ; DMACTL: playfield, missiles, players, 1 line, DL
        lda #$03
        sta $D01D           ; GRACTL: players and missiles
        lda #$80
        sta $D000           ; HPOSP0
        lda #$60
        sta $D004           ; HPOSM0
        lda #$0F
        sta $D012           ; COLPM0
        lda #$00
        sta $D20F           ; SKCTL: initialization mode
        lda #$03
        sta $D20F           ; SKCTL: normal
        lda #$40
        sta $D200           ; AUDF1
        lda #$A8
        sta $D201           ; AUDC1: pure tone, volume 8
        lda #$90
        sta $D202           ; AUDF2
        lda #$C6
        sta $D203           ; AUDC2
        lda #$00
        sta $D208           ; AUDCTL
        lda #$01
        sta $D20E           ; IRQEN: timer 1
        sta $D209           ; STIMER
        lda #$C0
        sta $D40E           ; NMIEN: DLI and VBI
        cli
main    inc $80
        lda $80
        sta $D01A           ; COLBK
        lda $D20A           ; RANDOM
        sta $81
        ldx $80
        sta $2400,x         ; player 0 graphics
        jmp main

nmi     bit $D40F           ; NMIST: bit 7 is DLI
        sta $D40F           ; NMIRES
        bpl vbi
        pha
        inc $82
        lda $82
        sta $D40A           ; WSYNC
        sta $D018           ; COLPF2
        pla
        rti
vbi     pha
        inc $83
        lda $83
        sta $D000           ; HPOSP0
        and #$0F
        ora #$A0
        sta $D201           ; AUDC1
        pla
        rti

irq     pha
        lda #$00
        sta $D20E           ; IRQEN 0: clear the timer 1 interrupt
        lda #$01
        sta $D20E           ; IRQEN: timer 1
        inc $84
        pla
        rti

dltab   dta $70,$70,$70
        dta $4D,a($3100)
        :20 dta $8D
        :20 dta $0D
        dta $41,a($3000)
dlend

        org $FFFA
        dta a(nmi),a(reset),a(irq)
