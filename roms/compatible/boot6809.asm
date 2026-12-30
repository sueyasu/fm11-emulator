* FM-11 MC6809 / HD6309 compatible reset ROM, independent MIT implementation.
* ROM $5000-$5FFF; final word is copied to reset vector $FFFE.
* Boot DIP FD23 active low: HDD (7), 2HD (6), 2D (5), bubble (4), ROM (3), drive (1:0).
* Load disk/ROM/bubble IPL to $0400; 2HD reads four variable-size sectors.
* No destructive memory test.
        org     $5000
* Stable stock-ROM entry addresses, not copies of stock ROM code.
* Floppy read/restore and bubble read/reset ABI entries are implemented.
start   lbra    reset
        lbra    reset           * $5003 restart (minimal reset)
        lbra    api_read2d      * $5006
        lbra    api_restore2d   * $5009
        lbra    api_read2hd     * $500c
        lbra    api_restore2hd  * $500f
        lbra    api_bubble_read * $5012
        lbra    api_bubble_reset * $5015
        lbra    api_unsupported * $5018
        lbra    api_unsupported * $501b
        lbra    api_unsupported * $501e
        lbra    api_unsupported * $5021
        lbra    api_unsupported * $5024
        lbra    api_unsupported * $5027
        lbra    api_unsupported * $502a
        lbra    api_unsupported * $502d
reset   orcc    #$50
        lds     #$3F00
        clra
        tfr     a,dp
        clr     >$FD93
        clr     >$FFEA
        clr     >$FDA0
        lbsr    init_display
        bcs     display_done
* Match stock 6809 boot ROM display control.
        lda     #$F3
        sta     >$FDA0
        leay    msg_banner,pcr
        lbsr    boot_message
display_done
        lda     >$FD23
        bita    #$80
        bne     no_hdd
        leay    msg_hdd,pcr
        lbsr    boot_attempt
        pshs    a
        lbsr    boot_hdd
        puls    a
        lbcc    enter_hdd
        lbsr    boot_failed
no_hdd  bita    #$40
        bne     no_2hd
        leay    msg_2hd,pcr
        lbsr    boot_attempt
        pshs    a
        lbsr    boot_2hd
        puls    a
        lbcc    enter_2hd
        lbsr    boot_failed
no_2hd  bita    #$20
        bne     try_bubble
        leay    msg_2d,pcr
        lbsr    boot_attempt
        lbsr    boot_2d
        lbcc    enter_2d
        lbsr    boot_failed
try_bubble
        lda     >$FD23
        bita    #$10
        bne     try_rom
        leay    msg_bubble,pcr
        lbsr    boot_attempt
        lbsr    boot_bubble
        lbcc    enter_bubble
        lbsr    boot_failed
try_rom
        lda     >$FD23          * 2D boot can clobber A
        bita    #8
        bne     no_media
        leay    msg_rom,pcr
        lbsr    boot_message
        lbsr    boot_rom
        bcc     enter_rom
        lbsr    boot_failed
no_media
        leay    msg_no_media,pcr
        lbsr    boot_message
* No enabled boot device could be read. Match the 8088 CLI/HLT
* failure path: mask IRQ/FIRQ and wait for reset, not a busy loop.
        lbsr    boot_timer_restore
stop    cwai    #$FF
        bra     stop
enter_rom
        lda     #8              * stock ROM IPL medium, no drive number
        sta     >$FFEA
        bra     enter_loaded
enter_hdd
        lda     #$80
        bra     enter_ipl
enter_2hd
        lda     #$40
        bra     enter_ipl
enter_bubble
        lda     #$10
        bra     enter_ipl
enter_2d
        lda     #$20
enter_ipl
        pshs    a
        lda     >$FD23
        coma
        anda    #3
        ora     ,s+
        sta     >$FFEA
enter_loaded
        leay    msg_ok,pcr
        lbsr    boot_message
* The stock ROM clears the subsystem's three 16-byte asynchronous
* result blocks before entering the IPL. CP/M's NMI handler copies
* FC83..FCB2 and ORs FC83/FC93/FCA3 as status bytes. Leaving the last
* CHARACTER OUT argument (0Bh) there causes a false subsystem error.
* FC80 bit 7 acknowledges the old result. Do not issue a new command.
        lbsr    handoff_display
        lbsr    boot_timer_restore
        jmp     $0400

handoff_display
        lbsr    boot_timer_start
handoff_ready
        lda     >$FD05
        bita    #$80
        beq     handoff_halt
        lda     >$FD39
        bita    #4
        beq     handoff_ready
        rts
handoff_halt
        lda     #$80
        sta     >$FD05
        lbsr    boot_timer_start
handoff_wait
        lda     >$FD05
        bita    #$80
        bne     handoff_clear
        lda     >$FD39
        bita    #4
        beq     handoff_wait
        clr     >$FD05
        rts
handoff_clear
        lda     #$80
        sta     >$FC80
        clr     >$FC81
        clr     >$FC82
        ldx     #$FC83
        ldd     #0
handoff_zero
        std     ,x++
        cmpx    #$FCB3
        blo     handoff_zero
        clr     >$FD05
        rts

* Native CHARACTER OUT: default attribute, clear and home.
init_display
        ldb     #$1B
        bsr     display_char
        bcs     display_return
        ldb     #$47
        bsr     display_char
        bcs     display_return
        ldb     #7
        bsr     display_char
        bcs     display_return
        ldb     #$16
        bsr     display_char
        bcs     display_return
        ldb     #$0B
        bsr     display_char
display_return
        rts
display_char
        lbsr    boot_timer_start
disp_ready
        lda     >$FD05
        bita    #$80
        beq     disp_halt
        lda     >$FD39
        bita    #4
        beq     disp_ready
        bra     disp_fail
disp_halt
        lda     #$80
        sta     >$FD05
        lbsr    boot_timer_start
disp_wait_halt
        lda     >$FD05
        bita    #$80
        bne     disp_install
        lda     >$FD39
        bita    #4
        beq     disp_wait_halt
        clr     >$FD05
        bra     disp_fail
disp_install
        clr     >$FC80
        clr     >$FC81
        lda     #$12
        sta     >$FC82
        stb     >$FC83
        clr     >$FC84
        clr     >$FD05
        lbsr    boot_timer_start
disp_complete
        lda     >$FD05
        bita    #$80
        beq     disp_ok
        lda     >$FD39
        bita    #4
        beq     disp_complete
disp_fail
        orcc    #1
        rts
disp_ok andcc   #$FE
        rts

* PTM timer 3, external 19.2 kHz clock, single shot, IRQ disabled.
* 9600 ticks = approximately 500 ms at any emulated CPU multiplier.
* Re-arm for each mailbox phase. A status read does not clear T3.
boot_timer_start
        pshs    d
        ldd     #9599
        bra     boot_timer_arm
* Disk/bubble deadline: five 3-second T3 intervals (15s total).
* Covers cold motor start, full-stroke positioning and ID search even
* at 0.1x FDD speed. Boot display setup has already configured T3.
* After IPL handoff T3 is in its default continuous external-clock
* mode. The public boot services borrow T3's latch only; never write
* CR1/CR2/CR3, since the other timers may already be configured.
* U counts PTM expiries, not CPU instructions.
boot_fdc_timer_start
        ldu     #5
boot_fdc_timer_arm
        pshs    d
        ldd     #57599
        bra     timer3_load
boot_timer_arm
        pshs    a
        lda     #1
        sta     >$FD39          * select CR1
        clr     >$FD38          * release master reset
        clr     >$FD39          * CR2 bit 0 selects CR3 at FD38
        lda     #$20            * single shot, external clock, no IRQ
        sta     >$FD38
        puls    a
timer3_load
        pshs    cc
        orcc    #$50            * shared MSB latch: no interrupted write
        std     >$FD3E          * reload T3
        lda     >$FD39          * acknowledge stale timeout
        lda     >$FD3E          * status then counter MSB clears flag
        puls    cc
        puls    d,pc

* Return the borrowed T3 latch to the IPL handoff value. Explicitly
* acknowledge T3's pending timeout without resetting the whole PTM.
api_timer_release
        pshs    d
        ldd     #$FFFF
        bra     timer3_load

* Carry set only after the final interval. Poll successful FDC status
* first, so a completion at the deadline wins over a timeout.
boot_fdc_timer_poll
        lda     >$FD39
        bita    #4
        beq     boot_fdc_pending
        leau    -1,u
        cmpu    #0
        beq     boot_fdc_timeout
        bsr     boot_fdc_timer_arm
boot_fdc_pending
        andcc   #$FE
        rts
boot_fdc_timeout
        orcc    #1
        rts

* The 6809 boot ROM starts with an unconfigured PTM. Restore that
* quiescent state before disk IPL entry or architectural failure wait.
boot_timer_restore
        pshs    cc,a
        lda     #1
        sta     >$FD39
        sta     >$FD38          * CR1 master reset
        clr     >$FD39          * select CR3 while reset held
        clr     >$FD38
        lda     #$ff
        sta     >$FD3E
        sta     >$FD3F          * restore T3 power-on latch
        lda     #1
        sta     >$FD39          * select CR1
        lda     #$80
        sta     >$FD38          * release reset, enable O1
        clr     >$FD3A
        lda     #9
        sta     >$FD3B          * 960 Hz default beep (Fujitsu OS-9)
        clr     >$FD39
        puls    cc,a,pc

* Boot-only console output. Preserve caller registers and carry.
* The stack grows below $3F00; no IPL workspace is modified.
boot_message
        pshs    cc,a,b,x,y
msg_next
        ldb     ,y+
        beq     msg_end
        lbsr    display_char
        bcc     msg_next
msg_end
        puls    cc,a,b,x,y,pc
boot_attempt
        pshs    cc,a,b,x,y
        lbsr    boot_message
        ldb     >$FD23
        comb
        andb    #3
        addb    #'0
        lbsr    display_char
        bcs     attempt_end
        leay    msg_dots,pcr
        lbsr    boot_message
attempt_end
        puls    cc,a,b,x,y,pc
boot_failed
        pshs    y
        leay    msg_failed,pcr
        lbsr    boot_message
        puls    y,pc
msg_banner
        fcc     "FM-11 Compatible IPL"
        fcb     13,10,13,10,0
msg_hdd
        fcc     "Booting from HDD"
        fcb     0
msg_2hd
        fcc     "Booting from 2HD FDD"
        fcb     0
msg_2d
        fcc     "Booting from 2D FDD"
        fcb     0
msg_bubble
        fcc     "Booting from bubble memory"
        fcb     0
msg_rom
        fcc     "Booting from ROM... "
        fcb     0
msg_dots
        fcc     "... "
        fcb     0
msg_failed
        fcc     "Failed"
        fcb     13,10,0
msg_ok
        fcc     "OK"
        fcb     13,10,0
msg_no_media
        fcb     13,10
        fcc     "No bootable media."
        fcb     13,10,0

* ROM9: the card streams bytes through FD1F, starting at offset zero.
* Transfer exactly one 512-byte IPL; leave the counter at the next byte.
boot_rom
        lda     #1
        sta     >$FD1F
        ldx     #$0400
rom_read
        lda     >$FD1F
        sta     ,x+
        cmpx    #$0600
        bne     rom_read
        ldd     >$0403
        cmpd    #$524F          * RO
        bne     rom_bad
        ldd     >$0405
        cmpd    #$4D39          * M9
        bne     rom_bad
        andcc   #$FE
        rts
rom_bad orcc    #1
        rts

* Type I RESTORE; Y=FDC command/status address.
restore
        lda     #$0B
        sta     ,y
        lbsr    boot_fdc_timer_start
restore_wait
        lda     ,y
* The ROM card replaces the mini-FDC; its unused status port reads FF.
* Treat an undriven/all-ones status as absent rather than BUSY forever.
        cmpa    #$FF
        beq     restore_fail
        bita    #1
        beq     restore_done
        lbsr    boot_fdc_timer_poll
        bcc     restore_wait
        lda     #$D0
        sta     ,y
        bra     restore_fail
restore_done
        bita    #$90
        bne     restore_fail
        andcc   #$FE
        rts
restore_fail
        orcc    #1
        rts

boot_2d
        lda     >$FD23
        coma
        anda    #3
        ora     #$80
        sta     >$FD1D
        clr     >$FD1C
        ldy     #$FD18
        lbsr    restore
        lbcs    restore_fail
        clr     >$FD94
        ldx     #$0400
        lda     #1
        sta     >$FD1A
read_2d
        clr     >$FD50
        stx     >$FD40
        ldd     #256
        std     >$FD42
        lda     #4
        sta     >$FD50
        lda     #$80
        sta     ,y
        lbsr    boot_fdc_timer_start
wait_2d
        lda     >$FD50
        bita    #$40
        bne     fail_2d
        bita    #$80
        bne     done_2d
        lda     ,y
        bita    #$9C
        bne     fail_2d
        lbsr    boot_fdc_timer_poll
        bcc     wait_2d
        bra     fail_2d
done_2d
* DMA TC precedes FDC command completion in rotational timing mode.
finish_2d
        lda     ,y
        bita    #$9C
        bne     fail_2d
        bita    #1
        beq     complete_2d
        lbsr    boot_fdc_timer_poll
        bcc     finish_2d
        bra     fail_2d
complete_2d
        clr     >$FD50
        leax    256,x
        cmpx    #$0600
        beq     ok_2d
        inc     >$FD1A
        bra     read_2d
ok_2d
        lbsr    floppy_dma_handoff
        andcc   #$FE
        rts
fail_2d
        clr     >$FD50
        lda     #$D0
        sta     ,y
        orcc    #1
        rts

boot_2hd
        lda     >$FD23
        coma
        anda    #3
        tfr     a,b
        lda     #1
hd_presence_mask
        tstb
        beq     hd_presence_test
        lsla
        decb
        bra     hd_presence_mask
hd_presence_test
        bita    >$FD36
        lbeq    restore_fail
        lda     >$FD23
        coma
        anda    #3
        sta     >$FD35
        clr     >$FD34
        ldy     #$FD30
        lbsr    restore
        lbcs    restore_fail
        clr     >$FD95
        ldx     #$0400
        lda     #1
        sta     >$FD32
read_2hd
        clr     >$FD51
        stx     >$FD44
        ldd     #1024          * maximum transfer; FDC ends at sector boundary
        std     >$FD46
        lda     #4
        sta     >$FD51
        lda     #$80
        sta     ,y
        lbsr    boot_fdc_timer_start
wait_2hd
* A short sector leaves the 6844 B/R flag set, not an error.
        lda     ,y
        bita    #1
        beq     complete_2hd
        lbsr    boot_fdc_timer_poll
        bcc     wait_2hd
        bra     fail_2hd
complete_2hd
        bita    #$9C
        bne     retry_2hd
        clr     >$FD51
        ldd     #1024
        subd    >$FD46         * advance by actual bytes, not a fixed size
        beq     fail_2hd
        leax    d,x
        lda     >$FD32
        cmpa    #4
        beq     ok_2hd
        inc     >$FD32
        bra     read_2hd
retry_2hd
* A missing ID or CRC error may be the wrong recording density. Retry
* that sector in MFM once; keep MFM for subsequent reads. Do not extend
* the hardware timeout or retry a not-ready/lost-data failure.
        bita    #$84
        bne     fail_2hd
        bita    #$18
        beq     fail_2hd
        lda     >$FD34
        bita    #$40
        bne     fail_2hd
        ora     #$40
        sta     >$FD34
        bra     read_2hd
ok_2hd
        lbsr    floppy_dma_handoff
        andcc   #$FE
        rts
fail_2hd
        clr     >$FD51
        lda     #$D0
        sta     ,y
        orcc    #1
        rts

* MDC binary LBA, HD6844 channel 2.
boot_hdd
* Select the controller from the high bit of the DIP unit.
        lda     >$FD23
        coma
        anda    #3
        lsra
        ora     #$20
        sta     >$FDC2
        lda     #$11
        sta     >$FDC0
        lda     >$FD23
        coma
        anda    #1
        ora     #$70
        sta     >$FDC1
        clr     >$FDC1
        lbsr    hdd_result
        bcs     hdd_fail
        clr     >$FD96
        ldx     #$0400
hdd_next
        clr     >$FD52
        stx     >$FD48
        ldd     #256
        std     >$FD4A
        lda     #4
        sta     >$FD52
        lda     #$22
        sta     >$FDC0
        lda     >$FD23
        coma
        anda    #1
        sta     >$FDC1
        clr     >$FDC1
        clr     >$FDC1
        clr     >$FDC1
        clr     >$FDC1
        tfr     x,d
        suba    #4
        sta     >$FDC1
        lda     #1
        sta     >$FDC1
        clr     >$FDC1
        lbsr    hdd_result
        bcs     hdd_fail
        lda     >$FD52
        anda    #$C0
        cmpa    #$80
        bne     hdd_fail
        clr     >$FD52
        leax    256,x
        cmpx    #$0600
        bne     hdd_next
        andcc   #$FE
        rts
hdd_fail
        clr     >$FD52
        orcc    #1
        rts
hdd_result
* Boot owns T3. Use the same 15-second deadline as floppy I/O.
* Do not arm the timer if the controller has already completed.
        lda     >$FDC0
        bita    #$40
        bne     hdd_ready
        lbsr    boot_fdc_timer_start
hdd_wait
        lda     >$FDC0
        bita    #$40
        bne     hdd_wait_done
        lbsr    boot_fdc_timer_poll
        bcc     hdd_wait
        lbsr    api_timer_release
        orcc    #1
        rts
hdd_wait_done
        lbsr    api_timer_release
hdd_ready
        lda     >$FDC1
        pshs    a
        ldb     #9
hdd_drain
        lda     >$FDC1
        decb
        bne     hdd_drain
        puls    a
        bita    #$80
        bne     hdd_fail
        andcc   #$FE
        rts


* Legacy floppy read/restore services. X points to stock parameter block:
* +2 word DMA address, +4 cylinder, +5 sector ID, +6 side,
* +7 drive, +8 physical DMA bank, +9 standard FD density (0=FM, nonzero=MFM).
* Read returns U=actual byte count, A=0/C=0 success, A=10/C=1 error.
* Preserve B/X/Y/DP and caller interrupt masks. Restore preserves U.
* All accesses are explicit extended or indexed: caller DP is arbitrary.
api_read2d
        pshs    b,x,y,dp
        pshs    cc
        orcc    #$50
        ldy     #$FD18
        lbsr    api_select
        lbra    api_read
api_read2hd
        pshs    b,x,y,dp
        pshs    cc
        orcc    #$50
        ldy     #$FD30
        lbsr    api_select
* api_select has selected the side in FM mode. Honor the caller's
* density for the standard FD read service; the mini FD is fixed MFM.
        tst     9,x
        beq     api_read
        lda     4,y
        ora     #$40
        sta     4,y
api_read
        lda     4,x
        cmpa    1,y
        beq     api_positioned
        sta     3,y
        lda     #$1A
        sta     ,y
        lbsr    api_type1_wait
        lbcs    api_read_fail
api_positioned
        lda     5,x
        sta     2,y
* Both floppy DMA channels have the same setup contract regardless
* of which controller is selected. Only the selected FDC requests data.
        ldd     2,x
        std     >$FD40
        std     >$FD44
        ldd     #1024
        std     >$FD42
        std     >$FD46
        lda     8,x
        sta     >$FD94
        sta     >$FD95
        lbsr    floppy_dma_enable
api_issue
        lda     #$80
        sta     ,y
        lbsr    boot_fdc_timer_start
api_read_wait
        lda     ,y
        bita    #$9C
        lbne    api_read_fail
        bita    #1
        beq     api_read_count
        lbsr    boot_fdc_timer_poll
        bcc     api_read_wait
        lbra    api_read_fail
api_read_count
        lbsr    api_timer_release
        cmpy    #$FD30
        beq     api_count_hd
        ldd     #1024
        subd    >$FD42
        tst     >$FD1F
        bra     api_count_done
api_count_hd
        ldd     #1024
        subd    >$FD46
        tst     >$FD37
api_count_done
        cmpd    #0
        beq     api_read_fail
        tfr     d,u
        lbsr    floppy_dma_zero_counts
        puls    cc
        clra
        puls    b,x,y,dp,pc
api_read_fail
        lbsr    api_timer_release
        lda     #$D0
        sta     ,y
        cmpy    #$FD30
        beq     api_abort_hd
        clr     >$FD50
        bra     api_abort_done
api_abort_hd
        clr     >$FD51
api_abort_done
        ldu     #0
        puls    cc
        lda     #$0A
        orcc    #1
        puls    b,x,y,dp,pc
api_restore2d
        pshs    b,x,y,u,dp
        pshs    cc
        orcc    #$50
        ldy     #$FD18
        bra     api_restore
api_restore2hd
        pshs    b,x,y,u,dp
        pshs    cc
        orcc    #$50
        ldy     #$FD30
api_restore
        lbsr    api_select
        lda     #$0B
        sta     ,y
        lbsr    api_type1_wait
        bcs     api_restore_fail
        puls    cc
        clra
        puls    b,x,y,u,dp,pc
api_restore_fail
        puls    cc
        lda     #$0A
        orcc    #1
        puls    b,x,y,u,dp,pc
api_select
        lda     7,x
        anda    #3
        cmpy    #$FD30
        beq     api_select_drive
        ora     #$80
api_select_drive
        sta     5,y
        lda     6,x
        anda    #1
        sta     4,y
        rts
api_type1_wait
        lbsr    boot_fdc_timer_start
        lbsr    restore_wait    * same status/timeout/abort as boot RESTORE
        pshs    cc
        lbsr    api_timer_release
        puls    cc,pc
* Leave DMA enabled at floppy boot handoff as well as after a
* successful ROM read. Zero counts prevent an unsolicited RAM transfer.
* Keep error exits and HDD handoff independent of this contract.
floppy_dma_handoff
        bsr     floppy_dma_zero_counts
floppy_dma_enable
        clr     >$FD57
        lda     #4
        sta     >$FD50
        sta     >$FD51
        lda     #3
        sta     >$FD54
        clr     >$FD55
        lda     #8
        sta     >$FD56
        rts
floppy_dma_zero_counts
        ldd     #0
        std     >$FD42
        std     >$FD46
        rts

* Bubble read ABI: X -> parameter block; +2 RAM address, +4 page,
* +6 page count, +8 DMA bank. 64 bytes/page on HD6844 channel 3.
boot_bubble
        leas    -9,s
        tfr     s,x
        ldd     #$0400
        std     2,x
        lda     >$FD23
        coma
        anda    #3
        lsla
        lsla
        lsla
        lsla
        lsla
        lsla
        sta     4,x
        clr     5,x
        ldd     #16
        std     6,x
        clr     8,x
        lbsr    api_bubble_read
        leas    9,s
        rts

api_bubble_reset
        pshs    a
        lda     #$0F
        sta     >$FDD1
        puls    a
        andcc   #$FE
        rts

api_bubble_read
        pshs    b,x,y,u,cc
        orcc    #$50
        lda     >$FDD2
        bita    #1
        bne     bubble_error
        ldd     6,x
        beq     bubble_error
        cmpd    #1024
        bhs     bubble_error
        std     >$FDD6
        ldd     4,x
        std     >$FDD4
        lda     8,x
        sta     >$FD97
        ldd     2,x
        std     >$FD4C
        ldd     6,x
        ldy     #6
bubble_count
        lslb
        rola
        leay    -1,y
        bne     bubble_count
        std     >$FD4E
        lda     #4
        sta     >$FD53
        lda     #8
        sta     >$FD54
        clr     >$FD55
        sta     >$FD56
        lda     #$41
        sta     >$FDD1
* Public ROM disk services reserve T3 when waiting. No CR writes;
* the immediate-completion path does not touch the caller's timer.
        lda     >$FDD2
        bita    #$80
        bne     bubble_done
        lbsr    boot_fdc_timer_start
bubble_wait
        lda     >$FDD2
        bita    #$80
        bne     bubble_wait_done
        lbsr    boot_fdc_timer_poll
        bcc     bubble_wait
        lbsr    api_timer_release
        clr     >$FD53          * stop DMA before resetting the controller
        lda     #$0F
        sta     >$FDD1
        bra     bubble_error
bubble_wait_done
        lbsr    api_timer_release
        bra     bubble_done
bubble_error
        lda     #$0A
        puls    cc,b,x,y,u
        orcc    #1
        rts
bubble_done
        bita    #2
        bne     bubble_error
        lda     >$FD53
        clra
        puls    cc,b,x,y,u
        andcc   #$FE
        rts

api_unsupported
        lda     #$0A
        orcc    #1
        rts

        fill    $FF,$5FFE-*
        fdb     start
        end     start
