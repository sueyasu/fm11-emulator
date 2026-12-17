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
tape_addr equ $1460
tape_len equ $1462
tape_end equ $1464
tape_left equ $1466
tape_dest equ $1468
relocate equ $146a
tape_sum equ $146b
chunk equ $146c
rxdata equ $146d
rxcount equ $146e
label_present equ $146f
label_name equ $1470
skip_record equ $1478
tape_version equ $1479
found_name equ $147a    * 8 received bytes, distinct from search label
found_pending equ $1482  * checksum-verified name not yet reported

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
        clr found_pending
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
        cmpa #'L
        lbeq load_command
        cmpa #'S
        lbeq save_command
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

* MON-3: private monitor tape format, using native FM-family FSK.
* Commands LOAD [addr], SAVE start end (inclusive), hex operands.
save_command
        lda ,x+
        anda #$df
        cmpa #'A
        lbne error
        lda ,x+
        anda #$df
        cmpa #'V
        lbne error
        lda ,x+
        anda #$df
        cmpa #'E
        lbne error
        lda ,x
        cmpa #$20
        lbne error
        lbsr hex16
        lbcs error
        std tape_addr
        lda ,x
        cmpa #$20
        lbne error
        lbsr hex16
        lbcs error
        subd tape_addr
        lbcs error
        addd #1
        lbeq error
        std tape_len
        lbsr parse_label
        lbcs error
        lbsr tape_range
        lbcs error
        ldx #tape_saving_text
        lbsr puts
        lbsr tape_start
        ldu #512
save_leader
        lda #1
        lbsr tx_bit
        leau -1,u
        cmpu #0
        bne save_leader
        ldx #tape_magic
        ldb #3
save_magic
        lda ,x+
        lbsr tx_byte
        decb
        bne save_magic
        lda #'3
        tst label_present
        beq save_version
        inca
save_version
        lbsr tx_byte
        clr tape_sum
        ldx #tape_addr
        ldb #4
save_header
        lda ,x+
        lbsr tx_checked
        decb
        bne save_header
        tst label_present
        beq save_checksum
        ldx #label_name
        ldb #8
save_name
        lda ,x+
        lbsr tx_checked
        decb
        bne save_name
save_checksum
        lda tape_sum
        lbsr tx_byte
        ldd tape_len
        std tape_left
        ldx tape_addr
save_block
        lbsr tape_abort
        lbcs tape_error
        lbsr tape_chunk
        ldu #32
save_gap
        lda #1
        lbsr tx_bit
        leau -1,u
        cmpu #0
        bne save_gap
        clr tape_sum
        ldb chunk
save_data
        lda ,x+
        lbsr tx_checked
        decb
        bne save_data
        lda tape_sum
        lbsr tx_byte
        lbsr tape_advance
        lbne save_block
        ldu #16
save_trailer
        lda #1
        lbsr tx_bit
        leau -1,u
        cmpu #0
        bne save_trailer
        lbra tape_ok

load_command
        lda ,x+
        anda #$df
        cmpa #'O
        lbne error
        lda ,x+
        anda #$df
        cmpa #'A
        lbne error
        lda ,x+
        anda #$df
        cmpa #'D
        lbne error
        clr relocate
        lda ,x
        beq load_label
        cmpa #$20
        lbne error
        lbsr skip_spaces
        tsta
        beq load_label
        cmpa #'@
        beq load_label
        lbsr hex16
        lbcs error
        std tape_dest
        inc relocate
load_label
        lbsr parse_label
        lbcs error
load_start
        ldx #tape_loading_text
        lbsr puts
        lbsr tape_start
load_next
        clr skip_record
        lbsr rx_sync
        lbcs tape_error
        ldx #tape_magic
        ldb #3
load_magic
        lbsr rx_byte
        lbcs tape_error
        cmpa ,x+
        lbne tape_error
        decb
        bne load_magic
        lbsr rx_byte
        lbcs tape_error
        cmpa #'3
        beq load_version
        cmpa #'4
        lbne tape_error
load_version
        sta tape_version
        clr tape_sum
        ldx #tape_addr
        ldb #4
load_header
        lbsr rx_checked
        lbcs tape_error
        sta ,x+
        decb
        bne load_header
        lda tape_version
        cmpa #'4
        beq load_name_start
        lda label_present
        sta skip_record
        bra load_checksum
load_name_start
        ldx #label_name
        ldb #8
load_name
        lbsr rx_checked
        lbcs tape_error
        sta found_name-label_name,x
        tst label_present
        beq load_name_advance
        cmpa ,x
        beq load_name_advance
        inc skip_record
load_name_advance
        leax 1,x
        decb
        bne load_name
load_checksum
        lbsr rx_byte
        lbcs tape_error
        cmpa tape_sum
        lbne tape_error
        lda tape_version
        cmpa #'4
        bne load_validate
        inc found_pending
load_validate
        ldd tape_len
        lbeq tape_error
        tst skip_record
        bne load_valid
        tst relocate
        beq load_range
        ldd tape_dest
        std tape_addr
load_range
        lbsr tape_range
        lbcs tape_error
* Do not let a tape overwrite the running monitor or its stack.
        ldd tape_addr
        cmpd #$15ff
        bhi load_stack
        ldd tape_end
        cmpd #$0400
        lbhs tape_error
load_stack
        ldd tape_addr
        cmpd #$3eff
        bhi load_valid
        ldd tape_end
        cmpd #$3e00
        lbhs tape_error
load_valid
        ldd tape_len
        std tape_left
load_block
        lbsr tape_abort
        lbcs tape_error
        lbsr tape_chunk
        lbsr rx_sync
        lbcs tape_error
        clr tape_sum
        ldx #cache
        ldb chunk
load_data
        lbsr rx_checked
        lbcs tape_error
        sta ,x+
        decb
        bne load_data
        lbsr rx_byte
        lbcs tape_error
        cmpa tape_sum
        lbne tape_error
* Only commit this block after its checksum is verified.
        tst skip_record
        bne load_advance
        ldx #cache
        ldy tape_addr
        ldb chunk
load_copy
        lda ,x+
        sta ,y
        cmpa ,y+
        lbne tape_error
        decb
        bne load_copy
        sty tape_addr
load_advance
        lbsr tape_advance
        lbne load_block
        tst skip_record
        lbeq tape_ok
* The record is fully consumed. Report during the trailer/next
* long leader without interrupting tape motion.
        lbsr report_label
        lbra load_next

* Report a verified name at most once, including on a later data error.
* For a matched record or error, the caller has already stopped the motor.
report_label
        tst found_pending
        beq report_return
        clr found_pending
        ldx #tape_found_text
        lbsr puts
        ldx #found_name
        ldb #8
report_char
        lda ,x+
        cmpa #$20
        beq report_done
        blo report_invalid
        cmpa #$7e
        bls report_print
report_invalid
        lda #'?
report_print
        lbsr putc
        decb
        bne report_char
report_done
        lbsr newline
report_return
        rts

* Optional @NAME, 1..8 characters, case insensitive. X points into
* the command line, no label is represented by label_present=0.
parse_label
        clr label_present
        ldy #label_name
        ldb #8
        lda #$20
label_pad
        sta ,y+
        decb
        bne label_pad
        lbsr skip_spaces
        tsta
        beq label_ok
        cmpa #'@
        bne label_bad
        leax 1,x
        ldy #label_name
        ldb #8
label_char
        lda ,x+
        tsta
        beq label_end
        cmpa #$20
        beq label_end
        cmpa #'a
        blo label_upper
        cmpa #'z
        bhi label_upper
        anda #$df
label_upper
        cmpa #'_
        beq label_store
        cmpa #'-
        beq label_store
        cmpa #'0
        blo label_bad
        cmpa #'9
        bls label_store
        cmpa #'A
        blo label_bad
        cmpa #'Z
        bhi label_bad
label_store
        tstb
        beq label_bad
        sta ,y+
        decb
        inc label_present
        bra label_char
label_end
        tst label_present
        beq label_bad
        leax -1,x
        lbsr skip_spaces
        tsta
        bne label_bad
label_ok
        andcc #$fe
        rts
label_bad
        orcc #1
        rts

tape_range
        ldd tape_len
        beq tape_bad_range
        subd #1
        addd tape_addr
        bcs tape_bad_range
        cmpd #$fc00
        bhs tape_bad_range
        std tape_end
        andcc #$fe
        rts
tape_bad_range
        orcc #1
        rts
tape_chunk
        ldd tape_left
        cmpd #128
        bls chunk_store
        ldb #128
chunk_store
        stb chunk
        rts
tape_advance
        ldd tape_left
        subb chunk
        sbca #0
        std tape_left
        rts
tape_start
* CR2 selects timer 3 at FD38; internal 1.94 MHz, no IRQ.
        clr >$fd39
        lda #2
        sta >$fd38
        sta >$fd00
        rts
tape_stop
        clr >$fd00
        rts
tape_ok
        lbsr tape_stop
        lbsr report_label
        ldx #tape_ok_text
        lbsr puts
        ldd tape_end
        subd tape_len
        addd #1
        lbsr print_word
        lda #'-
        lbsr putc
        ldd tape_end
        lbsr print_word
        lbsr newline
        lbra prompt
tape_error
        lbsr tape_stop
        lbsr report_label
        ldx #tape_error_text
        lbsr puts
        lbra prompt
tape_abort
        lda >$fd03
        bita #$40
        beq tape_continue
        lda >$fd00
        ldb >$fd01
        tsta
        bne tape_continue
        cmpb #$1b
        bne tape_continue
        orcc #1
        rts
tape_continue
        andcc #$fe
        rts

* One bit = one cycle, short 424 ticks for 0, long 848 for 1.
* Low half then high half. Preserve registers for block loop.
tx_bit
        pshs d
        tsta
        bne tx_long
        ldd #424
        bra tx_period
tx_long
        ldd #848
tx_period
        pshs d
        lda #2
        sta >$fd00
        ldd ,s
        std >$fd3e
tx_wait_low
        lda >$fd39
        bita #4
        beq tx_wait_low
        lda #3
        sta >$fd00
        ldd ,s++
        std >$fd3e
tx_wait_high
        lda >$fd39
        bita #4
        beq tx_wait_high
        puls d,pc
tx_byte
        pshs d,u
        tfr a,b
        clra
        lbsr tx_bit
        ldu #8
tx_data_bit
        tfr b,a
        anda #1
        lbsr tx_bit
        lsrb
        leau -1,u
        cmpu #0
        bne tx_data_bit
        lda #1
        lbsr tx_bit
        lbsr tx_bit
        puls d,u,pc
tx_checked
        pshs a
        adda tape_sum
        sta tape_sum
        puls a
        lbra tx_byte

* RX reads complete falling-edge-to-falling-edge periods. All waits
* are bounded by timer 3 expiration; byte starts are bounded as well.
rx_sync
* Tolerate up to about two seconds of leading silence, but never
* wait forever on absent media. Once synchronized, individual
* bit edge waits remain short and bounded.
        pshs u
        ldu #256
rx_sync_try
        lbsr rx_arm
        lbsr rx_high
        bcs rx_sync_retry
        lbsr rx_low
        bcc rx_sync_ok
rx_sync_retry
        lbsr tape_abort
        bcs rx_sync_fail
        leau -1,u
        cmpu #0
        bne rx_sync_try
rx_sync_fail
        orcc #1
        puls u,pc
rx_sync_ok
        andcc #$fe
        puls u,pc
rx_arm
        ldd #$4000
        std >$fd3e
        rts
rx_high
        lda >$fd39
        bita #4
        bne rx_bad
        lda >$fd02
        bpl rx_high
        andcc #$fe
        rts
rx_low
        lda >$fd39
        bita #4
        bne rx_bad
        lda >$fd02
        bmi rx_low
        andcc #$fe
        rts
rx_bit
        lbsr rx_arm
        lbsr rx_high
        bcs rx_bad
        lbsr rx_low
        bcs rx_bad
        ldd >$fd3e
        cmpd #$3ef0
        bhi rx_bad
        cmpd #$3600
        blo rx_bad
        cmpd #$3b08
        bhi rx_zero
        lda #1
        andcc #$fe
        rts
rx_zero
        clra
        rts
rx_bad
        orcc #1
        rts
rx_byte
        pshs b,u
        ldu #1024
rx_start_bit
        lbsr rx_bit
        bcs rx_byte_bad
        tsta
        beq rx_data_start
        leau -1,u
        cmpu #0
        bne rx_start_bit
        bra rx_byte_bad
rx_data_start
        clr rxdata
        lda #8
        sta rxcount
rx_data_bit
        lbsr rx_bit
        bcs rx_byte_bad
        lsra
        ror rxdata
        dec rxcount
        bne rx_data_bit
        lbsr rx_bit
        bcs rx_byte_bad
        tsta
        beq rx_byte_bad
        lbsr rx_bit
        bcs rx_byte_bad
        tsta
        beq rx_byte_bad
        lda rxdata
        andcc #$fe
        puls b,u,pc
rx_byte_bad
        orcc #1
        puls b,u,pc
rx_checked
        lbsr rx_byte
        bcs rx_checked_done
        pshs a
        adda tape_sum
        sta tape_sum
        puls a
        andcc #$fe
rx_checked_done
        rts

tape_magic
        fcb 1,$3c,'M
tape_saving_text
        fcc "CMT SAVE..."
        fcb 13,10,0
tape_loading_text
        fcc "CMT LOAD..."
        fcb 13,10,0
tape_found_text
        fcc "Found "
        fcb 0
tape_ok_text
        fcc "CMT OK "
        fcb 0
tape_error_text
        fcc "CMT ERROR"
        fcb 13,10,0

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
        fcc "LOAD [addr] [@name] CMT load"
        fcb 13,10
        fcc "SAVE a b [@name] CMT save"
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
