* FM-11 ROM9 machine-language monitor (6809 / 6309).
* SPDX-License-Identifier: MIT
linebuf equ $0c00
target  equ $0c40
databyte equ $0c42

        org $0400
        lbra load_rest
        fcc "ROM9"
load_rest
        orcc #$50
        lds #$3f00
        ldx #$0600
load_loop
        lda >$fd1f
        sta ,x+
        cmpx #$0c00
        lblo load_loop
        jmp monitor
        fill $ff,$0600-*

monitor
        lda #$80
        sta >$fd02             * route keyboard to the main CPU
        ldx #banner
        lbsr puts
prompt
        ldx #prompt_text
        lbsr puts
        lbsr getline
        lbcs error
        ldx #linebuf
        lbsr skip_spaces
        tsta
        lbeq prompt
        anda #$df
        leax 1,x
        cmpa #'D
        lbeq dump
        cmpa #'E
        lbeq edit
        cmpa #'G
        lbeq go
        cmpa #'H
        lbeq help
        lda -1,x
        cmpa #'?
        lbne error
help
        lbsr skip_spaces
        tsta
        lbne error
        ldx #help_text
        lbsr puts
        lbra prompt
error
        ldx #error_text
        lbsr puts
        lbra prompt

dump
        lbsr hex16
        lbcs error
        std target
        lbsr skip_spaces
        tsta
        lbne error
        ldd target
        lbsr print_word
        lda #':
        lbsr putc
        ldx target
        ldu #16
dump_loop
        lda #$20
        lbsr putc
        lda ,x+
        lbsr print_byte
        leau -1,u
        cmpu #0
        lbne dump_loop
        lbsr newline
        lbra prompt

edit
        lbsr hex16
        lbcs error
        std target
        lda ,x
        cmpa #$20              * require separate address and byte
        lbne error
        lbsr hex16
        lbcs error
        cmpd #$ff
        lbhi error
        stb databyte
        lbsr skip_spaces
        tsta
        lbne error
        ldx target
        lda databyte
        sta ,x
        lbra prompt
go
        lbsr hex16
        lbcs error
        std target
        lbsr skip_spaces
        tsta
        lbne error
        ldx target
        jmp ,x

* Read ordinary keyboard characters; ignore non-character keys.
getc
        lda >$fd03
        bita #$40
        lbeq getc
        lda >$fd00
        pshs a
        lda >$fd01
        tst ,s+
        lbne getc
        rts

* Character output via native sub-CPU mailbox; preserve registers.
putc
        pshs a,b
        tfr a,b
put_ready
        lda >$fd05
        bita #$80
        lbne put_ready
        lda #$80
        sta >$fd05
put_halt
        lda >$fd05
        bita #$80
        lbeq put_halt
        clr >$fc80
        clr >$fc81
        lda #$12
        sta >$fc82
        stb >$fc83
        clr >$fc84
        clr >$fd05
put_done
        lda >$fd05
        bita #$80
        lbne put_done
        puls a,b,pc

puts
        lda ,x+
        lbeq puts_done
        lbsr putc
        lbra puts
puts_done
        rts
newline
        lda #13
        lbsr putc
        lda #10
        lbra putc

* Bounded 63-character line. Ignore other control characters.
getline
        ldx #linebuf
line_next
        lbsr getc
        cmpa #13
        lbeq line_done
        cmpa #8
        lbeq line_back
        cmpa #$20
        lblo line_next
        cmpa #$7e
        lbhi line_next
        cmpx #linebuf+63
        lbeq line_overflow
        sta ,x+
        lbsr putc
        lbra line_next
line_back
        cmpx #linebuf
        lbeq line_next
        leax -1,x
        lda #8
        lbsr putc
        lda #$20
        lbsr putc
        lda #8
        lbsr putc
        lbra line_next
line_done
        clr ,x
        lbsr newline
        andcc #$fe
        rts
line_overflow
        lbsr getc
        cmpa #13
        lbne line_overflow
        lbsr newline
        orcc #1
        rts

skip_spaces
        lda ,x
        cmpa #$20
        lbne skip_done
        leax 1,x
        lbra skip_spaces
skip_done
        rts

* One to four hex digits; D=result, C=1 on invalid input.
hex16
        lbsr skip_spaces
        ldy #0
        clrb
hex_loop
        lda ,x
        lbsr nibble
        lbcs hex_end
        cmpb #4
        lbeq hex_bad
        leax 1,x
        pshs b
        pshs a
        tfr y,d
        lslb
        rola
        lslb
        rola
        lslb
        rola
        lslb
        rola
        orb ,s+
        tfr d,y
        puls b
        incb
        lbra hex_loop
hex_end
        tstb
        lbeq hex_bad
        lda ,x
        lbeq hex_ok
        cmpa #$20
        lbne hex_bad
hex_ok
        tfr y,d
        andcc #$fe
        rts
hex_bad
        orcc #1
        rts
nibble
        cmpa #'0
        lblo hex_bad
        cmpa #'9
        lbhi nibble_alpha
        suba #'0
        andcc #$fe
        rts
nibble_alpha
        anda #$df
        cmpa #'A
        lblo hex_bad
        cmpa #'F
        lbhi hex_bad
        suba #'A-10
        andcc #$fe
        rts

print_word
        pshs b
        lbsr print_byte
        puls a
        lbra print_byte
print_byte
        pshs a
        lsra
        lsra
        lsra
        lsra
        lbsr print_nibble
        puls a
        anda #15
print_nibble
        adda #'0
        cmpa #'9
        lbls print_digit
        adda #7
print_digit
        lbra putc

banner
        fcc "FM-11 Machine Monitor (6809/6309)"
        fcb 13,10,0
prompt_text
        fcc "> "
        fcb 0
help_text
        fcc "D addr       Dump 16 bytes"
        fcb 13,10
        fcc "E addr byte  Edit byte"
        fcb 13,10
        fcc "G addr       Go"
        fcb 13,10
        fcc "? or H       Help"
        fcb 13,10,0
error_text
        fcc "?"
        fcb 13,10,0
        fill $ff,$0c00-*
        end
