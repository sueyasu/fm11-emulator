* FM-11 ROM9 machine-language monitor (6809 / 6309).
* SPDX-License-Identifier: MIT
linebuf equ $1400
target  equ $1440
databyte equ $1442
page    equ $1443
cellindex   equ $1445
mode    equ $1446
pending equ $1447
rownum  equ $1448
editstream equ $1449
cache   equ $1500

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
        cmpx #$1400
        lblo load_loop
        jmp monitor
        fill $ff,$0600-*

monitor
        lda #$80
        sta >$fd02             * route keyboard to the main CPU
        ldd #$2000
        std page
        clr cellindex
        clr mode
        lda #$0c
        lbsr putc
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

* Screen layout: 16 rows, 16 bytes; row 2..17, hex column 6,
* ASCII column 55. Page and cellindex survive exiting the editor.
dump
        lbsr skip_spaces
        tsta
        lbeq screen
        lbsr hex16
        lbcs error
        pshs d
        lbsr skip_spaces
        tsta
        puls d
        lbne error
        std page
        clr cellindex
        clr mode
screen
        lda #$ff
        sta pending
        lbsr draw_page
screen_wait
        lbsr cursor_pos
        lbsr rawkey
        tsta
        lbne screen_special
        tfr b,a
        cmpa #$1b
        lbeq screen_exit
        cmpa #9
        lbeq screen_tab
        tst mode
        lbne ascii_input
        lbsr nibble
        lbcs screen_wait
        ldb pending
        cmpb #$ff
        lbne second_digit
        lsla
        lsla
        lsla
        lsla
        sta pending
        lbsr hex_position
        lda pending
        lsra
        lsra
        lsra
        lsra
        lbsr print_nibble
        lbra screen_wait
second_digit
        ora pending
        lbra screen_write
ascii_input
        cmpa #$20
        lblo screen_wait
        cmpa #$7e
        lbhi screen_wait
screen_write
        pshs a
        lbsr cell_address
        puls a
        sta ,x
        lda ,x                 * read back (ROM/write protection)
        ldx #cache
        ldb cellindex
        abx
        sta ,x
        lda #$ff
        sta pending
        lbsr draw_cell
        lbra screen_right
screen_special
        cmpa #1
        lbne screen_wait
        cmpb #$15
        lbeq screen_home
        cmpb #$16
        lbeq screen_up
        cmpb #$17
        lbeq screen_down
        cmpb #$18
        lbeq screen_left
        cmpb #$19
        lbeq screen_right
        cmpb #$36
        lbeq screen_pgup
        cmpb #$37
        lbeq screen_pgdn
        lbra screen_wait
screen_home
        lbsr cancel_digit
        clr cellindex
        lbra screen_wait
screen_up
        lda #$f0
        lbra move_back
screen_left
        lda #$ff
move_back
        pshs a
        lbsr cancel_digit
        puls a
        adda cellindex
        sta cellindex
        lbcc page_back
        lbra screen_wait
screen_down
        lda #16
        lbra move_forward
screen_right
        lda #1
move_forward
        pshs a
        lbsr cancel_digit
        puls a
        adda cellindex
        sta cellindex
        lbcs page_forward
        lbra screen_wait
screen_pgup
        lbsr cancel_digit
page_back
        dec page
        lbra screen
screen_pgdn
        lbsr cancel_digit
page_forward
        inc page
        lbra screen
screen_tab
        lbsr cancel_digit
        lda mode
        eora #1
        sta mode
        lbsr draw_mode
        lbra screen_wait
screen_exit
        lbsr cancel_digit
        lda #$0c
        lbsr putc
        lbra prompt

* pending = FF for no first digit, otherwise high nibble shifted left.
* Restore the displayed byte from cache on cancellation.
cancel_digit
        lda pending
        cmpa #$ff
        lbeq cancel_done
        lda #$ff
        sta pending
        lbsr draw_cell
cancel_done
        rts
cell_address
        ldx page
        ldb cellindex
        abx
        rts
* A=row, B=column, zero based. Native absolute cursor control.
position
        pshs a
        lda #$12
        lbsr putc
        tfr b,a
        lbsr putc
        puls a
        lbra putc
* A=row, B=within-row byte cellindex
cell_coordinates
        lda cellindex
        tfr a,b
        anda #$f0
        lsra
        lsra
        lsra
        lsra
        adda #2
        andb #15
        rts
hex_coordinates
        lbsr cell_coordinates
        pshs b
        lslb
        addb ,s+
        addb #6
        rts
hex_position
        lbsr hex_coordinates
        lbra position
ascii_coordinates
        lbsr cell_coordinates
        addb #55
        rts
ascii_position
        lbsr ascii_coordinates
        lbra position
cursor_pos
        tst mode
        lbne ascii_position
        lbsr cell_coordinates
        pshs b
        lslb
        addb ,s+
        addb #6
        pshs a
        lda pending
        cmpa #$ff
        beq cursor_first
        incb
cursor_first
        puls a
        lbra position
* Redraw both representations in one native counted output (03h).
* Keeping the cursor arguments and characters in the same request
* avoids exposing an incomplete edit to the display CPU.
draw_cell
        lda #$12
        sta editstream
        sta editstream+5
        lbsr hex_coordinates
        stb editstream+1
        sta editstream+2
        lbsr ascii_coordinates
        stb editstream+6
        sta editstream+7
        ldx #cache
        ldb cellindex
        abx
        lda ,x
        lsra
        lsra
        lsra
        lsra
        lbsr hex_digit
        sta editstream+3
        lda ,x
        anda #15
        lbsr hex_digit
        sta editstream+4
        lda ,x
        lbsr ascii_char
        sta editstream+8
        lbra put_editstream
ascii_char
        cmpa #$20
        blo ascii_dot
        cmpa #$7e
        bls ascii_char_done
ascii_dot
        lda #'.
ascii_char_done
        rts
print_ascii
        lbsr ascii_char
        lbra putc

* Native command 03h: count at +3, data at +4. No continuation.
put_editstream
        pshs a,b,x,y
edit_ready
        lda >$fd05
        bita #$80
        bne edit_ready
        lda #$80
        sta >$fd05
edit_halt
        lda >$fd05
        bita #$80
        beq edit_halt
        clr >$fc80
        clr >$fc81
        lda #3
        sta >$fc82
        lda #9
        sta >$fc83
        ldx #editstream
        ldy #$fc84
        ldb #9
edit_out_loop
        lda ,x+
        sta ,y+
        decb
        bne edit_out_loop
        clr >$fd05
edit_out_done
        lda >$fd05
        bita #$80
        bne edit_out_done
        puls a,b,x,y,pc

draw_page
        lda #$0c
        lbsr putc
        clra
        clrb
        lbsr position
        ldx #screen_title
        lbsr puts
        ldx page
        ldy #cache
        clr rownum
draw_row
        lda rownum
        adda #2
        clrb
        lbsr position
        tfr x,d
        lbsr print_word
        lda #':
        lbsr putc
        lda #$20
        lbsr putc
        ldu #16
draw_hex
        lda ,x+
        sta ,y+
        lbsr print_byte
        lda #$20
        lbsr putc
        leau -1,u
        cmpu #0
        bne draw_hex
        lda #'|
        lbsr putc
        leay -16,y
        ldu #16
draw_ascii
        lda ,y+
        lbsr print_ascii
        leau -1,u
        cmpu #0
        bne draw_ascii
        lda #'|
        lbsr putc
        inc rownum
        lda rownum
        cmpa #16
        lbne draw_row
        lda #20
        clrb
        lbsr position
        ldx #screen_keys
        lbsr puts
        lda #21
        clrb
        lbsr position
        ldx #screen_keys2
        lbsr puts
draw_mode
        lda #19
        clrb
        lbsr position
        ldx #mode_hex
        tst mode
        beq mode_print
        ldx #mode_ascii
mode_print
        lbra puts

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
        lbsr rawkey
        tsta
        bne getc
        tfr b,a
        rts
rawkey
        lda >$fd03
        bita #$40
        beq rawkey
        lda >$fd00
        ldb >$fd01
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
        lbsr hex_digit
        lbra putc
hex_digit
        adda #'0
        cmpa #'9
        bls digit_done
        adda #7
digit_done
        rts

banner
        fcc "FM-11 Machine Monitor (6809/6309)"
        fcb 13,10,0
prompt_text
        fcc "> "
        fcb 0
help_text
        fcc "D [addr]     Screen dump/edit"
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
screen_title
        fcc "MEMORY DUMP / EDIT"
        fcb 0
screen_keys
        fcc "Arrows: Move  PgUp/PgDn: Page  Home: First byte"
        fcb 0
screen_keys2
        fcc "Tab: HEX/ASCII  Esc: Exit"
        fcb 0
mode_hex
        fcc "Mode: HEX (2 digits) "
        fcb 0
mode_ascii
        fcc "Mode: ASCII          "
        fcb 0
        fill $ff,$1400-*
        end
