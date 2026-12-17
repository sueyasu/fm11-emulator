* SPDX-License-Identifier: MIT
* FM-11 bubble diagnostic: 16-page IPL, 16-page continuation.
* Only the last 16 pages are written, then restored.
page    equ $1800
base    equ $1802
cmd     equ $1804
result  equ $1805
checkpg equ $1806
buffer  equ $2000
other   equ $2400

        org $0400
        orcc #$50
        lds #$3f00
        clr result
        lda >$fd23
        coma
        anda #3
        lsla
        lsla
        lsla
        lsla
        lsla
        lsla
        sta base
        clr base+1
        ldd #16
        std page
        ldx #$0800
        lbsr read
        lbcs fail
        jmp stage2

read    lda #$41
        bra transfer
write   lda #$42
transfer
        sta cmd
        ldd page
        addd base
        std >$fdd4
        ldd #16
        std >$fdd6
        clr >$fd97
        stx >$fd4c
        ldd #1024
        std >$fd4e
        lda #4
        ldb cmd
        cmpb #$42
        bne direction
        inca
direction
        sta >$fd53
        lda cmd
        sta >$fdd1
        ldy #$ffff
wait    lda >$fdd2
        bita #$80
        bne done
        leay -1,y
        bne wait
        bra ioerr
done    bita #2
        bne ioerr
        lda >$fd53
        bita #$80
        beq ioerr
        andcc #$fe
        rts
ioerr   orcc #1
        rts

puts    lda ,x+
        beq puts_done
        tfr a,b
ready   lda >$fd05
        bita #$80
        bne ready
        lda #$80
        sta >$fd05
halt    lda >$fd05
        bita #$80
        beq halt
        clr >$fc80
        clr >$fc81
        lda #$12
        sta >$fc82
        stb >$fc83
        clr >$fc84
        clr >$fd05
released
        lda >$fd05
        bita #$80
        bne released
        bra puts
puts_done
        rts
fail    ldx #failmsg
        lbsr puts
        lda #$ee
        sta result
stop    bra stop
failmsg fcc "BUBBLE TEST FAIL"
        fcb 13,10,0
        fill $ff,$0800-*

stage2  ldx #banner
        lbsr puts
        clra
        clrb
        std page
scan    ldx #buffer
        lbsr read
        lbcs fail
        ldd page
        cmpd #32
        bhs verify_pattern
        * Both boot and continuation pages must match the loaded program.
        ldy #$0400
        tst page+1
        beq loaded
        ldy #$0800
loaded  ldx #buffer
        lbsr compare
        bra next
verify_pattern
        std checkpg
        ldx #buffer
page_loop
        ldd checkpg
        cmpd ,x++
        lbne fail
        eora checkpg+1
        ldb #62
byte_loop
        cmpa ,x+
        lbne fail
        inca
        decb
        bne byte_loop
        ldd checkpg
        addd #1
        std checkpg
        cmpx #buffer+1024
        blo page_loop
next    ldd page
        addd #16
        std page
        cmpd #2048
        blo scan
        ldx #readmsg
        lbsr puts
        ldd #2032
        std page
        * buffer holds original final block. Invert, write, verify,
        * invert again, write, and verify restoration.
        lbsr invert
        lbsr writecheck
        lbsr invert
        lbsr writecheck
        ldx #passmsg
        lbsr puts
        lda #$a5
        sta result
        lbra stop
invert  ldx #buffer
invloop com ,x+
        cmpx #buffer+1024
        blo invloop
        ldx #buffer
        rts
writecheck
        ldx #buffer
        lbsr write
        lbcs fail
        ldx #other
        lbsr read
        lbcs fail
        ldx #buffer
        ldy #other
compare
        ldu #1024
compare_loop
        lda ,x+
        cmpa ,y+
        lbne fail
        leau -1,u
        cmpu #0
        bne compare_loop
        rts
banner  fcc "FM-11 BUBBLE TEST 6809"
        fcb 13,10,0
readmsg fcc "READ 2048 PAGES OK"
        fcb 13,10,0
passmsg fcc "WRITE/RESTORE OK - PASS"
        fcb 13,10,0
        fill $ff,$0c00-*
        end
