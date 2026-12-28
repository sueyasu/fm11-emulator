* Independent minimal FM-11 Display Sub System firmware.
* Public mailbox ABI only; private state is deliberately different.
        org     $b000
ctl     equ     $afe0
firqreg equ     $afe4
keyreg  equ     $afec
crtc    equ     $afee
mail    equ     $9f80
col     equ     $9c00
row     equ     $9c01
attr    equ     $9c02
state   equ     $9c03
start   equ     $9c04
cursor  equ     $9c06
tmpx    equ     $9c08
head    equ     $9c09
tail    equ     $9c0a
shadow  equ     $9c0b
fifo    equ     $9e00
* Foreground-only overlays: PAINT, block/editor, SYMBOL.
* A non-64h request abandons block continuation before reusing slots.
* Composite GET uses ANK/font temporaries during a live block transfer.
* Reserve the five shared SYMBOL fields above the block range.
* Font and common graphics temporaries may be nested; keep separate.
fore_scratch equ $9c62
gpattern equ    $9000      * rotating line mask, zero bits transparent
gstyled equ     $9002      * 15h shape 3/4
fastleft equ    $9003
fastright equ   $9005
fasttop equ     $9007
fastbottom equ  $9009
fastwidth equ   $900b      * byte count in span
fastlm equ      $900c
fastrm equ      $900d
fastmask equ    $900e
fastctl equ     $900f
fastop equ      $9010
fastrow equ     $9011
fastaddr equ    $9013
fastn equ       $9015
fastplanes equ  $9016
fastplane equ   $9017
fastsel equ     $9018
lineaddr equ    $9ccc
linebits equ    $9cce
linepending equ $9ccf
linebit equ     $9cd1
linecount equ   $9cd2
line_cache_valid equ $9cd4 * generated draw kernel is initialized
line_cache_mask equ $9cd5  * active planes (page independent)
line_cache_color equ $9cd6
line_cache_mode equ $9cd7
blk_tailn equ fore_scratch+$2c       * number of valid bits in last row byte
blk_resn equ fore_scratch+$2d        * reservoir bit count (0..15)
blk_unitn equ fore_scratch+$2e       * current row unit width
blk_predn equ fore_scratch+$2f       * selected-color predicate count
lineydelta equ  $9cd8
gline2 equ      $9cda      * 36h inclusive connected radial line
paintrowkey equ fore_scratch+$1e
paintrowbase equ fore_scratch+$20
paintpredend equ fore_scratch+$22
paintpred equ   fore_scratch+$24      * up to eight triples, 24 bytes
painttilebase equ fore_scratch+$3c
painttileend equ fore_scratch+$3e
painttilemask equ fore_scratch+$40
painttileold equ fore_scratch+$41
symfast equ     fore_scratch+$2b
symshift equ    fore_scratch+$2c
symtail equ     fore_scratch+$2d
symaddr equ     fore_scratch+$2e
symrows equ     fore_scratch+$30
symrun equ      fore_scratch+$32
symlimit equ    fore_scratch+$34
symfastend equ  fore_scratch+$36
page_starts equ $9cdb      * four 16-bit graphics origins, reset to zero
timer_state equ $9ce3      * 17-byte stock 3Dh/3Eh state layout
timer_lock equ $9cf4       * FF during foreground snapshot/update
timer_pending equ $9cf5    * deferred NMI ticks
timer_events equ $9cf6     * pending event bits 10h/20h/40h
clock_flags equ $9cf7      * bit0 enabled, bit1 redraw pending
clock_attr equ $9cf8
clock_col equ $9cf9
clock_row equ $9cfa
pf_left equ $9cfb          * remaining expanded PF characters
pf_ptr equ $9cfc           * next expanded character
* Persistent PF and console state in real private RAM.
pf_table equ $9d00         * ten 16-byte slots, length/IRQ + 15 chars
pf_irq_fifo equ $9da0      * 32 pending raw PF codes (31 usable)
pf_irq_head equ $9dc0
pf_irq_tail equ $9dc1
ct_first equ $9dc2        * rectangle left, top
ct_last equ $9dc4         * rectangle right, bottom
ct_pos equ $9dc6          * current column, row
ct_pair equ $9dc8         * nonzero: attribute/character pair
ct_attr equ $9dc9
ct_half equ $9dca         * next byte is character in pair mode
end_mode equ $9dcb
end_cmd equ $9dcc
end_pending equ $9dcd     * command, result; zero command = empty
region_top equ $9dd0
region_end equ $9dd1      * exclusive bottom, excludes reserved row
region_res equ $9dd2      * raw PF display setting (nonzero reserves last row)
region_lo equ $9dd3       * selected erase interval
region_hi equ $9dd4
region_rbytes equ $9dd5   * graphics bytes per text row
kanji_jis equ $9dd7       * original JIS for current draw
ct_jis equ $9dd9          * pending JIS for block records
ct_kattr equ $9ddb        * saved first-half attribute
copy_delta equ $9ddc     * signed column,row displacement
copy_step equ $9dde      * cells traversed by current operation
copy_meta equ $9ddf      * source pending flag
copy_saved equ $9de0     * saved source text word
kbd_init_ticks equ $9de2   * startup timeout, 50 Hz NMI countdown
sjaux equ $9de3           * 37h auxiliary flags: bit6 F9 lead, bit0 raw input
sjkey_pending equ $9de4   * second byte of a converted ordinary key
sjkey_trail equ $9de5
editpf equ $9de6          * last cooked byte came from a PF definition
editlead equ $9de7        * pending PF Shift-JIS lead
editjis equ $9de8        * native JIS prefix state, 0/1/2
erase_selector equ $9de9  * last console erase region
field_remove equ $9dea   * descriptor walker operation, zero=set
editlimit equ $9deb      * maximum editable span in physical cells
readspan equ $9dec       * last completed multiline edit cell count
readorg equ $9ded        * column,row of that span
editscroll equ $9def    * bottom reached without an inline boundary
cook_sjis equ $9df0       * current cooked consumer requests wire encoding
pen_pending equ $9df1    * newest unreported light-pen event
pen_xy equ      $9df2    * column,row captured by FIRQ
private_end equ $9df4
* Compatible firmware uses the emulator's existing A000..AFDF
* backing RAM. This table is NOT physical FM-11 RAM. Keep it away
* from graphics VRAM (both pages may be displayed), external fonts,
* PF/scratch state and AFE0..AFFF hardware registers.
kcodes equ $a100          * 1000 three-byte records, A100..ACB7
kcodes_end equ $acb8

kcount  equ     $9c0e
kcode   equ     $9c10
kpos    equ     $9c12
kaddr   equ     $9c14
kleft   equ     $9c16
kright  equ     $9c17
krow    equ     $9c18
kcol    equ     $9c19
sjmode  equ     $9c1a       * FFh enables Shift-JIS interpretation
sjlead  equ     $9c1b       * pending lead byte, zero when idle
maprow  equ     $9c1c       * physical metadata row at logical row zero
oldcur  equ     $9c1d       * last programmed text VRAM address
curshape equ    $9c1f       * pending ESC . start raster/mode
tabmode equ     $9c20       * custom horizontal tab mode
tabmap equ     $9c21       * 80 columns, MSB first
curend  equ     $9c2b       * saved CRTC R11
conflags equ    $9c2c       * stock console flags (16-bit)
strmore equ     $9c2e       * command 03h awaits a 64h continuation
reqflags equ    $9c2f       * mailbox +1 flags before acknowledgement
eventbusy equ   $9c30       * outstanding SUB EVENT awaiting FD04 ACK
kdrawmode equ   $9c31       * $80: direct JIS command, 0: stream glyph
keyalloc equ    $9c32       * stock 2Eh allocation byte
editlen equ     $9c33
editpos equ     $9c34
editorg equ     $9c35       * column,row of editable field
editold equ     $9c37
editstatus equ  $9c38       * last interactive input termination
activegfx equ   $9c39       * 21h page bits 3..4, plane mask 0..2
displaygfx equ  $9c3a       * 22h page bits and 400-line flag
erasemask equ   $9c3b       * last 25h mask
ncols   equ     $9c3c
nrows   equ     $9c3d
lastcol equ     $9c3e
lastrow equ     $9c3f
rowbytes equ    $9c40
gx      equ     $9c42
gy      equ     $9c44
gxend   equ     $9c46
gyend   equ     $9c48
gdx     equ     $9c4a
gdy     equ     $9c4c
gsx     equ     $9c4e
gsy     equ     $9c50
gerr    equ     $9c52
ge2     equ     $9c54
gcolor  equ     $9c56
gmode   equ     $9c57
gmask   equ     $9c58
gplane  equ     $9c59
gselect equ     $9c5a
gn      equ     $9c5b
gkind   equ     $9c5c
gfirstx equ     $9c5d
gfirsty equ     $9c5f
gskip   equ     $9c61       * skip shared vertex on subsequent segments
paintmask equ   $9c62
* 9063..9064 formerly held the PAINT seed-stack pointer.
paintleft equ   $9c65
paintright equ  $9c67
painty  equ     $9c69
paintscan equ   $9c6b
paintrun equ    $9c6d
paintside equ   $9c6e
paintheight equ $9c6f
painttile_len equ $9c71    * zero for solid, 1..36 for tile
paintcache equ  $9c72       * aligned x,y key
paintcachey equ $9c74
paintbits equ   $9c76       * boundary bitmap for eight pixels
paintp0 equ     $9c77
paintp1 equ     $9c78
paintp2 equ     $9c79
paintmatch equ  $9c7a
paintindex equ  $9c7b
painttile_ptr equ $9c7c
paintwrite equ  $9c7e     * solid write control / tile edge mask
painttile_changed equ $9c7f
blk_kind equ    $9ca4       * 1 GET, 2 PUT, 0 idle
blk_mask equ    fore_scratch+$00
blk_plane equ   fore_scratch+$01
blk_select equ  fore_scratch+$02
blk_width equ   fore_scratch+$03
blk_cols equ    fore_scratch+$04
blk_height equ  fore_scratch+$05
blk_rows equ    fore_scratch+$07
blk_base equ    fore_scratch+$09
blk_row equ     fore_scratch+$0b
blk_addr equ    fore_scratch+$0d
blk_ptr equ     fore_scratch+$0f
blk_count equ   fore_scratch+$11
blk_mode equ    fore_scratch+$12
blk_data equ    fore_scratch+$13
blk_shift equ   fore_scratch+$14
blk_tail equ    fore_scratch+$15
blk_valid equ   fore_scratch+$16
blk_bits equ    fore_scratch+$17
blk_temp equ    fore_scratch+$18
blk_old equ     fore_scratch+$19
blk_part equ    fore_scratch+$1a
blk_keep equ    fore_scratch+$1b
blk_format equ  fore_scratch+$1c       * 0 planar, 1 color-selection bitmap
blk_colors equ  fore_scratch+$1d       * GET color-set bitmap / PUT color
blk_op equ      fore_scratch+$1e       * original mask PUT operation
blk_source equ  fore_scratch+$1f
blk_p0 equ      fore_scratch+$20
blk_p1 equ      fore_scratch+$21
blk_p2 equ      fore_scratch+$22
blk_match equ   fore_scratch+$23
blk_result equ  fore_scratch+$24
blk_index equ   fore_scratch+$25
blk_resword equ fore_scratch+$26     * independent two-byte stream reservoir
blk_rowbyte equ fore_scratch+$28
blk_rown equ    fore_scratch+$29
blk_wire equ    fore_scratch+$2a
blk_wiren equ   fore_scratch+$2b
symptr equ      fore_scratch+$00
symcount equ    fore_scratch+$02
symx equ        fore_scratch+$03
symy equ        fore_scratch+$05
symrow equ      fore_scratch+$37
symglyph equ    fore_scratch+$39
symbitn equ     fore_scratch+$0b
symtype equ     fore_scratch+$0c
symwidth equ    fore_scratch+$0d
symheight equ   fore_scratch+$0e
symfont equ     fore_scratch+$3b
symstep equ     fore_scratch+$3d
symflags equ    fore_scratch+$3e
symsx equ       fore_scratch+$13
symsy equ       fore_scratch+$14
symdx equ       fore_scratch+$15
symdy equ       fore_scratch+$17
symrx equ       fore_scratch+$19
symry equ       fore_scratch+$1b
sympx equ       fore_scratch+$1d
sympy equ       fore_scratch+$1f
symrepX equ     fore_scratch+$21
symrepY equ     fore_scratch+$22
symrowidx equ   fore_scratch+$23
symadvx equ     fore_scratch+$25
symadvy equ     fore_scratch+$27
symrowbyte equ  fore_scratch+$29
symdouble equ   fore_scratch+$2a
extflag equ     $9ca5
extptr equ      $9ca6
extsave equ     $9ca8       * AFE1,AFE3,AFE8,AFE9
extbuf equ      $9cac       * 32 bytes, ends at 98cb
* Private RAM layout. All limits are exclusive.
* Guest-uploaded sub-CPU programs own 90C0..9BFF (console, kanji
* and text-transfer routines plus their work areas; see
* docs/display-rom-optimization-plan.json).  Persistent firmware
* state, interrupt state and the stack must never be allocated
* there.  Transient foreground workspace is dynamically placed in
* the stock allocator range starting at 92C3, like the stock ROM:
* it is only touched while a graphics/editor command runs, never
* by console or key processing.
* 9000..9018 fast-rectangle state
* 9020..9047 executable drawing workspace (37 bytes + 3-byte pad)
* 92C3..95E2 dynamic foreground workspace (800 bytes, transient)
* 9C00..9CFF direct page: console/graphics state and overlays;
*             9CCC..9CFE line/page/timer state, 9CFF free
* 9D00..9DF3 persistent PF / console state (244 bytes)
* 9E00..9E7F raw key FIFO (128 bytes)
* 9E80..9E8F S-stack guard, 9E90..9F5F descending S stack
* 9F60..9F7F reserved trampoline interval; 9F80..9FFF mailbox
guest_lo_start equ $90c0
guest_hi_end equ $9c00
draw_ram equ    $9020
draw_ram_end equ draw_ram+40
* Three 12-byte plane fragments plus RTS; three-byte alignment pad.
draw_code_end equ draw_ram+37
* Mutually exclusive foreground users. Dispatch abandons pending
* block state on a non-64h command. Neither interrupt handler
* accesses these buffers; blocking editor only services events.
* PAINT calls fast_rectangle, not styled_horizontal or block GET.
work_area equ   $92c3   * dynamic transient pool (stock allocator base)
work_end equ    work_area+800
editbuf equ     work_area   * 80 bytes, single-row editor
editbuf_end equ editbuf+128
sjedit_reply equ work_area+160   * disjoint from 80 two-byte glyph records
span_masks equ  work_area   * 80 bytes, styled horizontal line
span_masks_end equ span_masks+80
blk_pred equ    work_area   * up to 8 triples, MASK GET/CONTINUE
blk_pred_end equ blk_pred+24
blk_get_eof equ blk_pred_end
blk_text equ blk_get_eof+1    * 23h selected text colors
change_table_buf equ work_area  * 8-byte color lookup
copy_row_buf equ work_area      * at most 80 bytes per graphics row
paintwork equ  work_area       * nine 80-byte bitmaps + three-byte headers
paintstride equ 83
paintlevels equ 9              * 512 logical scanlines, of which <=400 valid
paintbitmap_end equ paintwork+paintstride*paintlevels
painttilecache equ paintbitmap_end * four 6-byte entries: Y+1, left, right
paintlimit equ  painttilecache+24
        ifne    paintbitmap_end-paintwork-747
        error   "PAINT interface bitmap layout"
        endc
        ifgt    paintlimit-work_end
        error   "PAINT working data exceeds shared workspace"
        endc
stack_guard equ $9e80
stack_bottom equ $9e90
stack_top equ   $9f60
stack_guard_word equ $a55a
* The largest overlay is PAINT (66 bytes).  Keep the discriminator
* outside it, even when an unrelated command is dispatched.
        ifne    painttileold+1-fore_scratch-66
        error   "PAINT overlay size"
        endc
        ifgt    blk_predn+1-blk_kind
        error   "Block overlay exceeds foreground scratch"
        endc
        ifgt    blk_predn+1-symrow
        error   "Composite GET must not alias its ANK font fields"
        endc
        ifgt    symflags+1-blk_kind
        error   "Composite font fields exceed foreground scratch"
        endc
        ifgt    symfastend+1-blk_kind
        error   "SYMBOL overlay exceeds foreground scratch"
        endc
        ifne    blk_kind-fore_scratch-66
        error   "Continuation discriminator must not alias scratch"
        endc
        ifgt    extbuf+32-$9ccc
        error   "Font scratch overlaps free DP"
        endc
        ifgt    draw_code_end-draw_ram_end
        error   "Generated kernel exceeds allocation"
        endc
* No persistent allocation may enter the guest interval
* 90C0..9BFF.  Only the transient foreground pool may overlap it,
* and only while a graphics/editor command runs.
        ifgt    draw_ram_end-guest_lo_start
        error   "Drawing kernel overlaps guest program area"
        endc
        ifgt    pf_ptr+2-$9d00
        error   "Direct-page state exceeds DP page"
        endc
        ifgt    fastsel+1-$9019
        error   "Fast-rectangle state exceeds its allocation"
        endc
        ifgt    fifo+128-stack_guard
        error   "Raw FIFO overlaps stack guard"
        endc
        iflt    pf_table-guest_hi_end
        error   "Persistent state overlaps guest state area"
        endc
        ifgt    private_end-fifo
        error   "Persistent state overlaps raw FIFO"
        endc
        ifgt    work_end-guest_hi_end
        error   "Transient pool exceeds guest interval"
        endc
        setdp   $9c

reset
        orcc    #$50
        lds     #stack_top
        ifdef   NATIVE6309
        ldmd    #$01       * native mode, short FIRQ frame
        endc
        lda     #$9c
        tfr     a,dp
* Clear only firmware-owned RAM; the guest interval stays
* untouched even at reset, so ownership does not depend on
* boot order.  The transient pool needs no clearing.
        ldx     #$9000
        ldd     #0
reset_ram
        std     ,x++
        cmpx    #guest_lo_start
        blo     reset_ram
        ldx     #guest_hi_end
reset_ram2
        std     ,x++
        cmpx    #mail
        blo     reset_ram2
* Persistent PF/console variables are included in reset_ram.
* Sentinel for regression/debugger inspection, not a runtime stack trap.
        ldx     #stack_guard
        ldd     #stack_guard_word
reset_guard
        std     ,x++
        cmpx    #stack_bottom
        blo     reset_guard
        ldd     #0
        ldx     #kcodes
reset_kcodes
        std     ,x++
        cmpx    #kcodes_end
        blo     reset_kcodes
        std     mail
        clr     mail+2
        lda     #7
        sta     attr
        sta     activegfx
        sta     $afe1
        lda     #$47
        sta     $afe2
        clr     $afe3
        clr     $afe8
        clr     $afe9
        clr     $afea
        clr     $afeb
        lda     #$47
        sta     displaygfx
        lda     #$47
        sta     $afe6
        lda     #$02
        sta     shadow
        sta     ctl
* Clear all three graphics planes with one write per address.
        ldx     #0
        ldd     #0
reset_gfx
        std     ,x++
        std     ,x++
        std     ,x++
        std     ,x++
        cmpx    #$8000
        blo     reset_gfx
        lda     #3
        sta     conflags+1    * cursor visible, control interpretation enabled
        ldd     #$400f
        sta     curshape
        stb     curend
        ldx     #crtc_init
        clra
reset_crtc
        sta     crtc
        ldb     ,x+
        stb     crtc+1
        inca
        cmpa    #16
        blo     reset_crtc
        lda     #80
        ldb     #25
        lbsr    geometry_store
        lbsr    clear_all
        ldd     #$ffff
        std     oldcur
        lbsr    update_cursor
* Stock keyboard recognition: AFEC/AFED must return $0050.
* Keep FIRQ masked while waiting, so the ordinary key FIFO cannot see
* the recognition response. The first NMI may occur AFTER drawing init
* at high emulation speeds. Count 100 actual NMI ticks, not CPU loops.
        lda     #100
        sta     kbd_init_ticks
* Clear prior recognition error records (shared RAM survives reset).
        ldx     #mail+3
reset_key_clear
        lda     ,x
        anda    #$bf
        sta     ,x
        clr     $0d,x
        leax    $10,x
        cmpx    #mail+$23
        bls     reset_key_clear
reset_key_wait
        lda     firqreg
        bita    #1
        beq     reset_key_timeout
        ldd     keyreg
        cmpd    #$0050
        beq     reset_ready
* Stock $0051..$0053 report keyboard self-test failures 1..3.
        cmpd    #$0051
        blo     reset_key_other
        cmpd    #$0053
        bhi     reset_key_other
        subb    #$50
        bra     reset_key_error
reset_key_other
* Preserve other early make events; ignore release events as in FIRQ.
        bita    #2
        bne     reset_key_timeout
        lbsr    queue_key
reset_key_timeout
        tst     kbd_init_ticks
        bne     reset_key_wait
        ldb     #$ff
reset_key_error
* Match stock CA3D: three shared status records, bit 6 and error byte.
* Missing keyboard does not prevent READY or further console commands.
        ldx     #mail+3
reset_key_report
        lda     ,x
        ora     #$40
        sta     ,x
        stb     $0d,x
        leax    $10,x
        cmpx    #mail+$23
        bls     reset_key_report
reset_ready
        clr     kbd_init_ticks
        andcc   #$af
ready
* AFE0 READY is a wait boundary. HALT or an interrupt resumes at
* wait_cmd. Ordinary idle uses AFE0, not a firmware-specific idle hint.
        lda     shadow
        ora     #1
        sta     shadow
        sta     ctl
wait_cmd
        lda     mail+2
        bne     dispatch_cmd
* AFE0 read is the last operation before waiting, not the first.
* Keep checking asynchronous work while an event is outstanding:
* FD04 ACK is not a sub-CPU interrupt.
        lbsr    service_key_event
        lda     mail+2
        bne     dispatch_cmd
        tst     eventbusy
        bne     ack_wait
        tst     end_pending
        bne     ack_wait
        lda     ctl
        bita    #1
        bne     wait_cmd
* HALT may have interrupted the idle scan after the mailbox check
* but before the AFE0 read. On release, a new request can already
* be present while FD05 is BUSY. Dispatch it before publishing
* READY; otherwise the main CPU may overwrite an unprocessed command.
        lda     mail+2
        bne     dispatch_cmd
        bra     ready
ack_wait
idle_wait
* Legacy host idle hint is needed only while polling for FD04 ACK.
        bra     wait_cmd
dispatch_cmd
        ldb     shadow
        andb    #$fe
        stb     shadow
        stb     ctl
        clr     mail
        ldb     mail+1
        stb     reqflags
        clr     mail+1
* Any non-continuation request abandons a pending block transfer.
        cmpa    #$64
        beq     dispatch_continue
* Keep the original command across valid 64h continuations.
        sta     end_cmd
        clr     blk_kind
        clr     strmore
dispatch_continue
* Most commands occupy 01h..40h. Keep the two high-numbered commands
* outside the dense table and reject anything else before indexing.
        cmpa    #$64
        lbeq    cmd_string_continue
        cmpa    #$7f
        lbeq    cmd_call_machine
        cmpa    #$01
        blo     dispatch_invalid
        cmpa    #$40
        bhi     dispatch_invalid
* A=(command-1)*2 is at most 126, within signed A,X indexing.
* Reserve a target word under the saved D/X so PULS transfers control
* with the original command, request flags and X intact. Interrupt
* frames may use the stack normally; no shared dispatch scratch needed.
        leas    -2,s
        pshs    d,x
        deca
        lsla
        ldx     #dispatch_table
        ldx     a,x
        stx     4,s
        clra                    * Z=1, N=V=C=0, as a matching CMPA
        puls    d,x,pc
dispatch_invalid
        lda     #$46
        sta     mail
        lbra    done
dispatch_table
        fdb     cmd_console_init * 01
        fdb     cmd_erase_console * 02
        fdb     cmd_string * 03
        fdb     cmd_line_input * 04
        fdb     cmd_read_line * 05
        fdb     cmd_text_get * 06
        fdb     cmd_text_put * 07
        fdb     cmd_text_get * 08
        fdb     cmd_text_put * 09
        fdb     cmd_console_params * 0a
        fdb     cmd_tabs * 0b
        fdb     cmd_conflags * 0c
        fdb     cmd_erase2 * 0d
        fdb     cmd_flag_clear * 0e
        fdb     cmd_flag_set * 0f
        fdb     cmd_copy_console * 10
        fdb     cmd_end_mode * 11
        fdb     cmd_out * 12
        fdb     cmd_lightpen * 13
        fdb     dispatch_invalid * 14
        fdb     cmd_linegfx * 15
        fdb     cmd_connectgfx * 16
        fdb     cmd_pointgfx * 17
        fdb     cmd_paintgfx * 18
        fdb     cmd_ank_symbol * 19
        fdb     cmd_change_color * 1a
        fdb     cmd_mask_get * 1b
        fdb     cmd_mask_put * 1c
        fdb     cmd_block_get * 1d
        fdb     cmd_block_put * 1e
        fdb     cmd_graphics_cursor * 1f
        fdb     cmd_character_line * 20
        fdb     cmd_activegfx * 21
        fdb     cmd_displaygfx * 22
        fdb     cmd_composite_get * 23
        fdb     cmd_graphics_status * 24
        fdb     cmd_erasegfx * 25
        fdb     cmd_gfx_origin * 26
        fdb     cmd_kanji_symbol * 27
        fdb     cmd_read_font * 28
        fdb     cmd_cooked * 29
        fdb     cmd_pf_define * 2a
        fdb     cmd_pf_read * 2b
        fdb     cmd_pf_irq * 2c
        fdb     cmd_key * 2d
        fdb     cmd_keyalloc * 2e
        fdb     dispatch_invalid * 2f
        fdb     dispatch_invalid * 30
        fdb     dispatch_invalid * 31
        fdb     dispatch_invalid * 32
        fdb     cmd_copy_graphics * 33
        fdb     cmd_kanji * 34
        fdb     cmd_define_font * 35
        fdb     cmd_line2gfx * 36
        fdb     cmd_sjis * 37
        fdb     dispatch_invalid * 38
        fdb     dispatch_invalid * 39
        fdb     dispatch_invalid * 3a
        fdb     dispatch_invalid * 3b
        fdb     dispatch_invalid * 3c
        fdb     cmd_timer_set * 3d
        fdb     cmd_timer_read * 3e
        fdb     cmd_test * 3f
        fdb     cmd_clock * 40
dispatch_table_end
        ifne    dispatch_table_end-dispatch_table-128
        error   "Command dispatch table must contain 64 words"
        endc
* Timer request: fixed layout, not a packed list of selected
* fields. +3 mask, +4 control, +5..+20 four groups of four bytes.
* Lock against the NMI (I/F masks alone cannot exclude NMI).
* Deferred ticks are applied on the next unlocked NMI.
cmd_timer_set
        pshs    cc
        orcc    #$50
        com     timer_lock
        ldx     #mail+4
        ldy     #timer_state
        lda     mail+3
        bita    #1
        beq     timer_set_groups
        ldb     ,x
        stb     ,y
timer_set_groups
        leax    1,x
        leay    1,y
        lsra
        anda    #$0f
        ora     #$10
timer_set_next
        lsra
        bcc     timer_set_skip
        ldb     ,x
        stb     ,y
        ldb     1,x
        stb     1,y
        ldb     2,x
        stb     2,y
        ldb     3,x
        stb     3,y
timer_set_skip
        leax    4,x
        leay    4,y
        cmpa    #1
        bne     timer_set_next
        clr     timer_lock
        puls    cc
        lbra    done
* E4D4: copy the entire state to +4, leaving +3 untouched.
cmd_timer_read
        com     timer_lock
        ldx     #timer_state
        ldy     #mail+4
        ldb     #17
timer_read_next
        lda     ,x+
        sta     ,y+
        decb
        bne     timer_read_next
        clr     timer_lock
        lbra    done

* Stock D032..D056: +3 enable (nonzero), +4 attr & 3F,
* +5 column, +6 row; out of range coordinates become zero.
* Enabling sets flag 1, not 3; first draw at next seconds carry.
cmd_clock
        com     timer_lock
        lda     mail+3
        bne     clock_enable
        clr     clock_flags
        bra     clock_command_done
clock_enable
        lda     #1
        sta     clock_flags
        lda     mail+4
        anda    #$3f
        sta     clock_attr
        ldd     mail+5
        cmpa    ncols
        blo     clock_col_ok
        clra
clock_col_ok
        sta     clock_col
        cmpb    #25
        blo     clock_row_ok
        clrb
clock_row_ok
        stb     clock_row
clock_command_done
        clr     timer_lock
        lbra    done

* Called from NMI, including while 04h/29h waits for input.
* Use the stock text-ring layout and retain bit 7
* of each attribute. No console cursor/parser/attribute changes.
service_clock
        com     timer_lock
        lda     clock_flags
        anda    #$fd
        sta     clock_flags
        lda     clock_row
        ldb     ncols
        mul
        addb    clock_col
        adca    #0
        lslb
        rola
        addd    start
        anda    #$0f
        ora     #$80
        tfr     d,x
        lda     timer_state+1
        bsr     clock_digits
        lda     #$3a
        bsr     clock_cell
        lda     timer_state+2
        bsr     clock_digits
        lda     #$3a
        bsr     clock_cell
        lda     timer_state+3
        bsr     clock_digits
        clr     timer_lock
        rts
clock_digits
        ldb     #$30
clock_div10
        cmpa    #10
        blo     clock_digits_write
        suba    #10
        incb
        bra     clock_div10
clock_digits_write
        pshs    a
        tfr     b,a
        bsr     clock_cell
        puls    a
        ora     #$30
clock_cell
        ldb     1,x
        bitb    #$40
        beq     clock_cell_normal
        tst     ,x
        bne     clock_cell_normal
        leax    2,x
        bra     clock_cell_wrap
clock_cell_normal
        ldb     clock_attr
        tst     1,x
        bpl     clock_cell_store
        orb     #$80
clock_cell_store
        std     ,x++
clock_cell_wrap
        cmpx    #$9000
        blo     clock_cell_done
        ldx     #$8000
clock_cell_done
        rts

* Stock CA65: CALL MACHINE executes inline sub-CPU instructions
* starting at mailbox +3. Guest routine must return via RTS and
* preserve firmware state needed after return (including DP).
cmd_call_machine
        jsr     mail+3
        lbra    done

* Stock FF5C..FF9A: TEST interprets a stream beginning at +11.
* 90 ends, 91 copies source/destination/count (BE words),
* 92 jumps to a new stream address, 93 calls a machine routine.
* The signed BMI after SUBA #90 is reproduced verbatim.
cmd_test
        ldx     #mail+11
test_next
        lda     ,x+
        suba    #$90
        bmi     test_done
        beq     test_done
        deca
        beq     test_copy
        deca
        beq     test_jump
        deca
        beq     test_call
        lda     #$46
        sta     mail
test_done
        lbra    done
test_jump
        ldx     ,x
        bra     test_next
test_call
        ldu     ,x++
        pshs    x
        jsr     ,u
        puls    x
        bra     test_next
test_copy
        ldy     ,x++
        ldu     ,x++
        ldd     ,x++
        beq     test_next
        pshs    x
        tfr     d,x
test_copy_loop
        lda     ,y+
        sta     ,u+
        leax    -1,x
        bne     test_copy_loop
        puls    x
        bra     test_next

* Stock 0Ch sets the two console flag bytes; 0Eh/0Fh clear/set
* a bit numbered from the low byte (0..15). Low bit 0 enables cursor.
* High bit 3 controls AFE0 bit 4. Other flag effects are applied
* by the stream parser, keyboard and scrolling routines.
cmd_conflags
        ldd     mail+3
        std     conflags
        bra     flags_apply
cmd_flag_clear
        bsr    flag_mask
        bcs     flags_bad
        coma
        comb
        anda    conflags
        andb    conflags+1
        std     conflags
        bra     flags_apply
cmd_flag_set
        bsr     flag_mask
        bcs     flags_bad
        ora     conflags
        orb     conflags+1
        std     conflags
flags_apply
        lda     conflags
        bita    #8
        bne     flags_pen_enabled
        clr     pen_pending
flags_pen_enabled
        lbsr    apply_cursor_shape
        lda     shadow
        anda    #$ef
        ldb     conflags
        bitb    #8
        beq     flags_shadow
        ora     #$10
flags_shadow
        sta     shadow
        sta     ctl
        lbra    done
flags_bad
        lda     #$46
        sta     mail
        lbra    done
flag_mask
        lda     mail+3
        cmpa    #16
        bhs     flag_bad_index
        tfr     a,b
        ldx     #flag_masks
        lslb
        ldd     b,x
        andcc   #$fe
        rts
flag_bad_index
        orcc    #1
        rts
flag_masks
        fdb     $0001,$0002,$0004,$0008,$0010,$0020,$0040,$0080
        fdb     $0100,$0200,$0400,$0800,$1000,$2000,$4000,$8000
cmd_out
        lda     mail+3
        lbsr    output
        lbsr    update_cursor
        lbra    done
* Stock 03h counted character stream. Mailbox +1 bit 7 announces
* another block (64h); +3 is count and +4..+7Fh are payload.
* The CP/M-80 BIOS sends 124-byte blocks, then 64h for the remainder.
* Preserve parser state across blocks, including incomplete ESC sequences.
* 64h CONTINUE is accepted only in an outstanding transfer.
* Stock CAECh..CAFFh rejects other commands during a continuation;
* compatible supported transfers use the saved block/stream state.
cmd_string_continue
        lda     blk_kind
        cmpa    #1
        lbeq    block_get_chunk
        cmpa    #2
        lbeq    block_put_continue
        cmpa    #3
        lbeq    text_get_chunk
        cmpa    #4
        lbeq    text_put_continue
        cmpa    #5
        lbeq    sj_read_chunk
        tst     strmore
        lbne    cmd_string
* An orphan continuation is a new failed request, not a
* completion of the previous command.
        lda     #$64
        sta     end_cmd
        lbra    cooked_denied
* 06/08 GET character block, 07/09 PUT character block.
* DE D4..DF1C: two inclusive (column,row) pairs; normalize endpoints.
* This subset accepts in-screen coordinates only. ANK pair wire
* format is attribute then character. Managed JIS records use two
* attribute/code pairs, even in 40-column mode.
text_block_setup
        lda     end_cmd
        cmpa    #8
        blo     text_block_plain
        lda     #1
        bra     text_block_kind
text_block_plain
        clra
text_block_kind
        sta     ct_pair
        clr     ct_half
        ldd     mail+3
        cmpa    ncols
        bhs     text_block_bad
        cmpb    nrows
        bhs     text_block_bad
        std     ct_first
        ldd     mail+5
        cmpa    ncols
        bhs     text_block_bad
        cmpb    nrows
        bhs     text_block_bad
        std     ct_last
        cmpa    ct_first
        bhs     text_block_x
        ldb     ct_first
        sta     ct_first
        stb     ct_last
text_block_x
        lda     ct_last+1
        cmpa    ct_first+1
        bhs     text_block_y
        ldb     ct_first+1
        sta     ct_first+1
        stb     ct_last+1
text_block_y
        ldd     ct_first
        std     ct_pos
        rts
text_block_bad
        leas    2,s
        lbra    block_bad
* Resolve ring position without changing console cursor.
text_block_address
        lda     ct_pos+1
        ldb     ncols
        mul
        addb    ct_pos
        adca    #0
        lslb
        rola
        addd    start
        anda    #$0f
        ora     #$80
        tfr     d,x
        rts
text_block_advance
        lda     ct_pos
        cmpa    ct_last
        bhs     text_block_row
        inc     ct_pos
        rts
text_block_row
        lda     ct_first
        sta     ct_pos
        lda     ct_pos+1
        cmpa    ct_last+1
        bhs     text_block_end
        inc     ct_pos+1
        rts
text_block_end
        clr     blk_kind
        rts
cmd_text_get
        lbsr    text_block_setup
        lda     #3
        sta     blk_kind
text_get_chunk
        ldy     #mail+4
        clr     mail+3
text_get_loop
        tst     ct_pair
        beq     text_get_ank
        lda     ct_half
        cmpa    #2
        bhs    text_get_jis_tail
        tst     ct_half
        bne     text_get_ank
        ldd     ct_pos
        sta     kcol
        stb     krow
        lbsr    kanji_cell
        anda    #3
        cmpa    #1
        bne     text_get_ank
        lda     ncols
        cmpa    #40
        beq     text_get_jis_read
        lda     ct_pos
        cmpa    ct_last
        bhs     text_get_ank
text_get_jis_read
        lbsr    kanji_code_read
        std     ct_jis
        lda     ct_kattr
        ora     #$40
        ldb     #2
        stb     ct_half
        bra    text_get_store
text_get_ank
        lbsr    text_block_address
        tst     ct_pair
        beq     text_get_char
        tst     ct_half
        bne     text_get_char
        lda     1,x
        bita    #$40
        beq     text_get_ank_attr
* A clipped managed glyph cannot be serialized as a full record.
* Export a blank with its stored color rather than a private marker.
        ldd     ct_pos
        sta     kcol
        stb     krow
        lbsr    kanji_cell
        anda    #3
        beq     text_get_plain_attr
        cmpa    #2
        bne     text_get_clipped
        dec     kcol
text_get_clipped
        lbsr    kanji_code_read
        lda     ct_kattr
        bra     text_get_ank_attr
text_get_plain_attr
        lda     1,x
        anda    #$bf
text_get_ank_attr
        inc     ct_half
        bra     text_get_store
text_get_jis_tail
        cmpa    #2
        bne     text_get_jis_attr2
        lda     ct_jis
        inc     ct_half
        bra     text_get_store
text_get_jis_attr2
        cmpa    #3
        bne     text_get_jis_low
        lda     ct_kattr
        inc     ct_half
        bra     text_get_store
text_get_jis_low
        lda     ncols
        cmpa    #40
        beq     text_get_jis_finish
        lbsr    text_block_advance
text_get_jis_finish
        lda     ct_jis+1
        bra     text_get_advance
text_get_char
        lda     ,x
        bne     text_get_nonblank
        lda     #$20
text_get_nonblank
text_get_advance
        clr     ct_half
        pshs    a
        lbsr    text_block_advance
        puls    a
text_get_store
        sta     ,y+
        inc     mail+3
        tst     blk_kind
        lbeq    done
        lda     mail+3
        cmpa    #124
        lblo     text_get_loop
        lbra    text_more
cmd_text_put
        lbsr    text_block_setup
        lda     #4
        sta     blk_kind
        lda     mail+7
        anda    #$3f
        sta     ct_attr
        lda     mail+8
        cmpa    #119
        lbhi    block_bad
        ldy     #mail+9
        bra     text_put_begin
text_put_continue
        lda     mail+3
        cmpa    #124
        lbhi    block_bad
        ldy     #mail+4
text_put_begin
        sta     blk_count
text_put_loop
        tst     blk_count
        lbeq     text_put_end
        tst     blk_kind
        lbeq    block_bad
        lda     ,y+
        tst     ct_pair
        lbeq     text_put_char
        ldb     ct_half
        cmpb    #2
        bhs     text_put_jis_tail
        tstb
        lbne     text_put_char
        bita    #$40
        beq     text_put_ank_attr
        ldb     ncols
        cmpb    #40
        beq     text_put_jis_header
        ldb     ct_pos
        cmpb    ct_last
        lbhs    block_bad
text_put_jis_header
        anda    #$3f
        sta     ct_kattr
        lda     #2
        sta     ct_half
        lbra    text_put_next
text_put_ank_attr
        sta     ct_attr
        inc     ct_half
        lbra     text_put_next
text_put_jis_tail
        cmpb    #2
        bne     text_put_jis_attr2
        sta     ct_jis
        inc     ct_half
        lbra    text_put_next
text_put_jis_attr2
        cmpb    #3
        bne     text_put_jis_low
        inc     ct_half
        bra    text_put_next
text_put_jis_low
        sta     ct_jis+1
        pshs    y
        ldd     col
        pshs    d
        lda     attr
        pshs    a
        ldd     ct_pos
        std     col
        lda     ct_kattr
        sta     attr
        ldd     ct_jis
        std     kanji_jis
        lbsr    font_select_jis
        bcs     text_put_jis_bad
        clr     kdrawmode
        lbsr    draw_kanji
        puls    a
        sta     attr
        puls    d
        std     col
        puls    y
        lda     ncols
        cmpa    #40
        beq     text_put_jis_finish
        lbsr    text_block_advance
text_put_jis_finish
        clr     ct_half
        lbsr    text_block_advance
        bra    text_put_next
text_put_jis_bad
        puls    a
        sta     attr
        puls    d
        std     col
        puls    y
        lbra    block_bad
text_put_char
        pshs    a,y
* Retire console-owned Kanji before replacing the cell.
        ldd     ct_pos
        sta     kcol
        stb     krow
        ldd     kcount
        beq     text_put_clean
        ldd     col
        pshs    d
        ldd     ct_pos
        std     col
        lbsr    erase_at_cursor
        puls    d
        std     col
text_put_clean
        lbsr    text_block_address
        puls    a,y
        ldb     ct_attr
        std     ,x
        clr     ct_half
        lbsr    text_block_advance
text_put_next
        dec     blk_count
        lbra     text_put_loop
text_put_end
        tst     blk_kind
        lbeq    done
        lda     reqflags
        bita    #$80
        lbeq    block_bad
text_more
        lda     #$80
        sta     mail+1
        lbra    done

* D026 stores the command-end mode byte. Nonzero requests event
* 01h, with original command and result in FD21/22.
cmd_end_mode
        lda     mail+3
        sta     end_mode
        lbra    done

* 13h: return FF on contact, coordinates in +4/+5. A released
* pen leaves the old coordinate bytes untouched.
cmd_lightpen
        pshs    cc
        orcc    #$40
        clr     mail+3
        lda     $afe6
        bita    #1
        beq     pen_query_done
        com     mail+3
        bsr     pen_coordinates
        std     mail+4
pen_query_done
        puls    cc
        lbra    done

* Convert the latched CRTC MA and separate odd-cell bit to a
* screen-relative character index. Read the programmed origin
* rather than the foreground's (possibly not yet applied) start.
* AFEE index readback is supported by the emulated CRTC: restore
* it even when FIRQ interrupted an indexed foreground write.
* D returns column,row; X is scratch. No foreground RAM scratch.
pen_coordinates
        lda     crtc
        pshs    a
        lda     #12
        bsr     pen_read_pair
        lslb
        rola
        pshs    d
        lda     #16
        bsr     pen_read_pair
        lslb
        rola
        pshs    d
        lda     $afe6
        bita    #2
        beq     pen_even
        inc     1,s
pen_even
        puls    d
        subd    ,s++
        anda    #7
        pshs    d
        lda     #1
        sta     crtc
        ldb     crtc+1
        lslb
        clra
        pshs    d
        ldd     2,s
        ldx     #0
        tst     1,s
        beq     pen_div_done
pen_div
        cmpd    ,s
        blo     pen_div_done
        subd    ,s
        leax    1,x
        bra     pen_div
pen_div_done
        stb     2,s
        lda     4,s
        sta     crtc
        tfr     x,d
        lda     2,s
        leas    5,s
        rts

pen_read_pair
        sta     crtc
        ldb     crtc+1
        inca
        sta     crtc
        lda     crtc+1
        exg     a,b
        rts

cmd_string
        lda     reqflags
        anda    #$80
        sta     strmore
        ldb     mail+3
        beq     string_done
        cmpb    #124
        bls     string_count_ok
        ldb     #124
string_count_ok
        ldx     #mail+4
string_loop
        lda     ,x+
        pshs    b,x
        lbsr    output
        puls    b,x
        decb
        bne     string_loop
string_done
        lbsr    update_cursor
        lda     strmore
        sta     mail+1
        lbra    done
* 0Ah stock DE58: query console parameters. F-BASIC LOCATE at D621
* calls E80C, which requests 0Ah and reads the returned column,row;
* D69D skips emitting 12h if the returned position equals the target.
* Do not modify the cursor, parser state or the reserved byte at +6.
cmd_console_params
        ldd     col
        std     mail+3
        lda     attr
        sta     mail+5
        ldd     ncols
        std     mail+7
        lda     region_top
        ldb     region_end
        subb    region_top
        std     mail+9
        lda     region_res
        sta     mail+11
        ldd     conflags
        std     mail+12
        lbra    done
* Stock 0Bh copies exactly ten bytes to its horizontal tab bitmap.
* Flag 2 enables the bitmap; ESC 1/3 sets/clears that same flag.
cmd_tabs
        ldx     #mail+3
        ldu     #tabmap
        ldb     #10
tabs_copy
        lda     ,x+
        sta     ,u+
        decb
        bne     tabs_copy
        lbra    done
* 29h normal character input: ordinary character in high byte,
* low byte 1 if available; 8000h if no key. 2Dh returns raw flags/code.
* Support the ordinary-character polling and wait modes used by CP/M.
* 04h interactive line input, ANK subset. Stock D753 outputs initial
* counted stream before saving cursor; DC00/DC17 return termination,
* count and screen data. F-BASIC copies +4 bytes from +5 onward.
* Keep an editable byte buffer; no code in RAM. Maximum one reply.
cmd_line_input
        lda     reqflags
        bita    #$80
        lbne    cooked_denied   * multi-block prompt not supported yet
        lda     mail+3
        cmpa    #124
        lbhi    cooked_denied
        tfr     a,b
        ldx     #mail+4
edit_prompt
        tstb
        beq     edit_begin
        lda     ,x+
        pshs    b,x
        lbsr    output
        puls    b,x
        decb
        bra     edit_prompt
edit_begin
        tst     keyalloc
        lbne    cooked_denied
        lda     conflags
        bita    #$10
        lbne    cooked_denied
        ldd     col
        std     editorg
        clr     editlen
        clr     editpos
        lbsr    update_cursor
* Shared ANK/Shift-JIS single-row editor. Store glyph records:
* 00xx=ANK, otherwise JIS. Indices count glyphs; cursor counts cells.
* Raw keyboard ANK is literal; PF definitions are encoded byte streams.
sjedit_begin
        clr     readspan
* Scan a bounded physical span, stopping at inline markers, the
* console bottom, or the no-wrap margin. Reserve a cursor cell.
        clr     editlimit
        clr     editscroll
sjedit_limit_scan
        inc     col
        lda     col
        cmpa    ncols
        blo     sjedit_limit_cell
        lda     conflags
        bita    #$20
        bne     sjedit_limit_done
        lda     row
        inca
        cmpa    region_top
        beq    sjedit_limit_done
        cmpa    region_end
        beq     sjedit_limit_bottom
        bhi     sjedit_limit_done
        cmpa    nrows
        bhs     sjedit_limit_done
        sta     row
        clr     col
sjedit_limit_cell
        inc     editlimit
        lda     editlimit
        cmpa    #79
        bhs     sjedit_limit_done
        lbsr    cell_address
        lda     1,x
        anda    #$c0
        cmpa    #$80
        bne     sjedit_limit_scan
        bra     sjedit_limit_done
sjedit_limit_bottom
* Permit a scroll only if the entire edited span can remain visible.
        lda     editorg+1
        cmpa    region_top
        bls     sjedit_limit_done
        inc     editscroll
sjedit_limit_done
        ldd     editorg
        std     col
        clr     editold
        clr     editlead
        clr     editjis
sjedit_wait
        lbsr    service_blocked_events
        lbsr    cooked_dequeue
        tsta
        bne     sjedit_wait
        tst     editjis
        bne    sjedit_jis_arg
        tst     editlead
        beq     sjedit_key
        lda     editlead
        clr     editlead
        tst     editpf
        beq     sjedit_key
        cmpb    #$40
        blo     sjedit_key
        cmpb    #$fc
        bhi     sjedit_key
        cmpb    #$7f
        beq     sjedit_key
        lbsr    sj_decode_pair
        bcs     sjedit_validate
        tfr     a,b
        clra
        bra    sjedit_store
sjedit_jis_arg
        lda     editjis
        cmpa    #1
        bne     sjedit_jis_low
        stb     editlead
        inc     editjis
        bra    sjedit_wait
sjedit_jis_low
        clr     editjis
        lda     editlead
        clr     editlead
        bra    sjedit_validate
sjedit_key
        cmpb    #1
        bne     sjedit_control
        tst     sjmode
        beq     sjedit_control
        inc     editjis
        bra    sjedit_wait
sjedit_control
        cmpb    #$0d
        lbeq    sjedit_finish
        cmpb    #3
        lbeq    sjedit_break
        cmpb    #8
        lbeq    sjedit_bs
        cmpb    #$7f
        lbeq    sjedit_bs
        cmpb    #$1d
        lbeq    sjedit_left
        cmpb    #$1c
        lbeq    sjedit_right
        cmpb    #$20
        lblo    sjedit_wait
        tst     sjmode
        bpl     sjedit_ank
        tst     editpf
        beq     sjedit_ank
        tfr     b,a
        lbsr    sj_is_lead
        bcc     sjedit_ank
        sta     editlead
        lbra    sjedit_wait
sjedit_ank
        clra
        bra     sjedit_store
sjedit_validate
        pshs    d
        lbsr    ext_offset
        puls    d
        bcc     sjedit_store
        pshs    d
        lbsr    jis_selector
        puls    d
        lbcs    sjedit_wait
sjedit_store
* Tentatively replace/append a glyph, then measure the resulting
* layout including a spare cell before a wide glyph at a margin.
        pshs    d
        bsr    sjedit_pointer
        ldd     ,x
        pshs    d,x
        ldd     4,s
        std     ,x
        lda     editlen
        pshs    a
        cmpa    editpos
        bne     sjedit_measure
        inc     editlen
sjedit_measure
        ldb     editlen
        lbsr    sjedit_layout
        cmpa    editlimit
        bls     sjedit_accept
        cmpa    #79
        bhi     sjedit_reject
        tst     editscroll
        beq     sjedit_reject
        lda     editorg+1
        cmpa    region_top
        bls     sjedit_reject
* Scroll before redrawing, so no drawing operation itself scrolls.
        lda     region_end
        deca
        sta     row
        clr     col
        lbsr    scroll
        dec     editorg+1
        lda     editlimit
        adda    ncols
        cmpa    #79
        bls     sjedit_scroll_limit
        lda     #79
sjedit_scroll_limit
        sta     editlimit
sjedit_accept
        leas    7,s
        inc     editpos
        bra    sjedit_redraw
sjedit_reject
        puls    a
        sta     editlen
        puls    d,x
        std     ,x
        leas    2,s
        lbra    sjedit_cursor
sjedit_left
        tst     editpos
        lbeq    sjedit_wait
        dec     editpos
        lbra    sjedit_cursor
sjedit_right
        lda     editpos
        cmpa    editlen
        lbhs    sjedit_wait
        inc     editpos
        lbra    sjedit_cursor
sjedit_pointer
        ldx     #editbuf
        ldb     editpos
        lslb
        clra
        leax    d,x
        rts
sjedit_bs
        tst     editpos
        lbeq    sjedit_wait
        dec     editpos
        dec     editlen
        bsr     sjedit_pointer
        ldb     editlen
        subb    editpos
        beq     sjedit_redraw
        clra
        tfr     d,y
sjedit_shift
        ldd     2,x
        std     ,x++
        leay    -1,y
        bne     sjedit_shift
sjedit_redraw
* Clear only the previous editable span, retaining prompt and other rows.
        ldd     editorg
        std     col
        ldb     editold
        beq     sjedit_draw_begin
sjedit_clear
        pshs    b
        lbsr    erase_at_cursor
        lbsr    cell_address
        clra
        ldb     attr
        std     ,x
        lbsr    sjedit_next_cell
        puls    b
        decb
        bne     sjedit_clear
sjedit_draw_begin
        ldd     editorg
        std     col
        ldx     #editbuf
        ldb     editlen
sjedit_draw_loop
        tstb
        beq     sjedit_draw_done
        pshs    b
        ldd     ,x++
        pshs    x
        tsta
        bne     sjedit_draw_jis
        tfr     b,a
        lbsr    printable
        bra     sjedit_draw_next
sjedit_draw_jis
        std     kcode
        lda     ncols
        cmpa    #40
        beq     sjedit_draw_wide
        lda     col
        cmpa    lastcol
        bne     sjedit_draw_wide
        lda     #$20
        lbsr    printable
sjedit_draw_wide
        lbsr    sj_valid
sjedit_draw_next
        puls    x
        puls    b
        decb
        bra     sjedit_draw_loop
sjedit_draw_done
        ldb     editlen
        bsr     sjedit_layout
        sta     editold
sjedit_cursor
        ldb     editpos
        bsr     sjedit_layout
        lbsr    update_cursor
        lbra    sjedit_wait
* B glyphs -> A physical span, col/row cursor. No drawing or scrolling.
sjedit_layout
        pshs    b
        ldd     editorg
        std     col
        ldx     #editbuf
        clr     ,-s
sjedit_layout_loop
        tst     1,s
        beq     sjedit_layout_done
        tst     ,x
        beq     sjedit_layout_one
        lda     ncols
        cmpa    #40
        beq     sjedit_layout_one
        lda     col
        cmpa    lastcol
        bne     sjedit_layout_wide
        bsr     sjedit_next_cell
        inc     ,s
sjedit_layout_wide
        bsr     sjedit_next_cell
        inc     ,s
sjedit_layout_one
        bsr     sjedit_next_cell
        inc     ,s
        leax    2,x
        dec     1,s
        bra     sjedit_layout_loop
sjedit_layout_done
        puls    a
        leas    1,s
        rts
sjedit_next_cell
        inc     col
        lda     col
        cmpa    ncols
        blo     sjedit_next_done
        clr     col
        inc     row
sjedit_next_done
        rts
sjedit_break
        lda     #1
        bra     sjedit_reply_build
sjedit_finish
        clra
sjedit_reply_build
        sta     editstatus
        ldu     #sjedit_reply
        lda     #$12
        sta     ,u+
        lda     editorg+1
        sta     ,u+
        lda     editorg
        sta     ,u+
        ldx     #editbuf
        ldb     editlen
sjedit_encode_loop
        tstb
        beq     sjedit_encode_done
        pshs    b
        ldd     ,x++
        tsta
        beq     sjedit_encode_ank
        tst     sjmode
        bmi     sjedit_encode_jis
        pshs    d
        lda     #1
        sta     ,u+
        puls    d
        bra     sjedit_encode_pair
sjedit_encode_jis
        lbsr    sj_encode_jis
        bra     sjedit_encode_pair
sjedit_encode_ank
        tfr     b,a
        tst     sjmode
        bpl     sjedit_encode_single
        ldb     #$f9
        lbsr    sj_encode_ank
        bcs     sjedit_encode_pair
sjedit_encode_single
        sta     ,u+
        bra     sjedit_encode_next
sjedit_encode_pair
        std     ,u++
sjedit_encode_next
        puls    b
        decb
        bra     sjedit_encode_loop
sjedit_encode_done
        tfr     u,d
        subd    #sjedit_reply
        stb     blk_count
        ldd     #sjedit_reply
        std     blk_ptr
        lda     #5
        sta     blk_kind
        ldb     editlen
        lbsr    sjedit_layout
        ldb     row
        cmpb    editorg+1
        beq     sjedit_end_line
        sta     readspan
        ldd     editorg
        std     readorg
sjedit_end_line
        clr     col
        lbsr    linefeed
        lbsr    update_cursor
        lbra    sj_read_chunk

* 05h: read the field containing the cursor on its physical row.
* Scan left to the nearest ordinary field marker, then read to the
* next marker or row end. All modes share the same reply encoder.
cmd_read_line
        lda     editstatus
        sta     mail+3
        ldd     col
        pshs    d
        clr     editlimit
        tst     readspan
        beq     sj_read_find_start
* Compute cursor distance from saved physical origin, unsigned.
        lda     row
        suba    readorg+1
        blo     sj_read_find_start
        ldb     ncols
        mul
        addb    col
        adca    #0
        subb    readorg
        sbca    #0
        tsta
        bne     sj_read_find_start
        cmpb    readspan
        bhs     sj_read_find_start
        lda     readspan
        sta     editlimit
        ldd     readorg
        std     col
        bra     sj_read_start
sj_read_find_start
        tst     col
        beq     sj_read_start
        lbsr    cell_address
        lda     1,x
        anda    #$c0
        cmpa    #$80
        beq     sj_read_start
        dec     col
        bra     sj_read_find_start
sj_read_start
        ldu     #editbuf
        lda     #$12
        sta     ,u+
        lda     row
        sta     ,u+
        lda     col
        sta     ,u+
        tfr     u,y
        bra     sj_read_cell
read_line_empty
        clr     mail+4
        lbra    done
sj_read_field_next
        lbsr    cell_address
        lda     1,x
        anda    #$c0
        cmpa    #$80
        beq    sj_read_finish
sj_read_cell
        ldd     col
        sta     kcol
        stb     krow
        tst     sjmode
        bne     sj_read_managed
        lbsr    cell_address
        bra     sj_read_ank
sj_read_managed
        lbsr    kanji_cell
        anda    #3
        cmpa    #2
        beq     sj_read_next
        cmpa    #1
        bne     sj_read_ank
        lbsr    kanji_code_read
        tst     sjmode
        bmi     sj_read_jis_sjis
        pshs    d
        lda     #1
        sta     ,u+
        puls    d
        bra     sj_read_jis_store
sj_read_jis_sjis
        lbsr    sj_encode_jis
sj_read_jis_store
        std     ,u++
        tfr     u,y
        bra     sj_read_next
sj_read_ank
        lda     ,x
        bne     sj_read_nonzero
        lda     #$20
sj_read_nonzero
        cmpa    #$20
        beq     sj_read_space
        tst     sjmode
        bpl     sj_read_single
        ldb     #$f9
        lbsr    sj_encode_ank
        bcc     sj_read_single
        std     ,u++
        bra     sj_read_mark
sj_read_single
        sta     ,u+
sj_read_mark
        tfr     u,y
        bra     sj_read_next
sj_read_space
        sta     ,u+
sj_read_next
        tst     editlimit
        beq     sj_read_row_next
        dec     editlimit
        beq     sj_read_finish
        lbsr    sjedit_next_cell
        bra    sj_read_field_next
sj_read_row_next
        inc     col
        lda     col
        cmpa    ncols
        blo    sj_read_field_next
sj_read_finish
        puls    d
        std     col
        tfr     y,d
        subd    #editbuf
        cmpb    #3
        lbeq    read_line_empty
        stb     blk_count
        ldd     #editbuf
        std     blk_ptr
        lda     #5
        sta     blk_kind
sj_read_chunk
        lda     editstatus
        sta     mail+3
        ldx     blk_ptr
        ldu     #mail+5
        ldb     blk_count
        cmpb    #123
        bls     sj_chunk_size
        ldb     #123
sj_chunk_size
        stb     mail+4
sj_chunk_copy
        lda     ,x+
        sta     ,u+
        dec     blk_count
        decb
        bne     sj_chunk_copy
        stx     blk_ptr
        tst     blk_count
        beq     sj_chunk_done
        lda     #$80
        sta     mail+1
        lbra    done
sj_chunk_done
        clr     blk_kind
        lbra    done

* E421/E46B: PF number 1..10, length 0..15, fixed slot.
* Preserve the interrupt bit when replacing a definition.
pf_slot
        decb
        cmpb    #9
        bhi     pf_slot_bad
        lda     #16
        mul
        ldx     #pf_table
        leax    d,x
        andcc   #$fe
        rts
pf_slot_bad
        orcc    #1
        rts
cmd_pf_define
        ldb     mail+3
        bsr     pf_slot
        lbcs    cooked_denied
        lda     mail+4
        cmpa    #15
        lbhi    cooked_denied
        pshs    cc
        orcc    #$40
        ldb     ,x
        andb    #$80
        pshs    b
        ora     ,s+
        sta     ,x+
        ldy     #mail+5
        ldb     #15
        lda     mail+4
pf_define_loop
        tsta
        beq     pf_define_zero
        pshs    a
        lda     ,y+
        sta     ,x+
        puls    a
        deca
        bra     pf_define_next
pf_define_zero
        clr     ,x+
pf_define_next
        decb
        bne     pf_define_loop
* X is the end of the modified slot. Only cancel an expansion
* whose remaining bytes point into this slot.
        leax    -16,x
        pshs    x
        ldd     pf_ptr
        subd    ,s++
        cmpd    #16
        bhs     pf_define_done
        clr     pf_left
pf_define_done
        puls    cc
        lbsr    pf_display
        lbra    done
cmd_pf_read
        ldb     mail+3
        bsr     pf_slot
        lbcs    cooked_denied
* Stock E47E overwrites +3 with length, then returns the fixed
* slot's data including zero padding.
        lda     ,x+
        anda    #$7f
        sta     mail+3
        ldy     #mail+4
        ldb     #15
pf_read_loop
        lda     ,x+
        sta     ,y+
        decb
        bne     pf_read_loop
        lbra    done
cmd_pf_irq
        pshs    cc
        orcc    #$40
        ldd     mail+3
        ldx     #pf_table
        ldy     #10
pf_irq_loop
        lsra
        rorb
        bcc     pf_irq_clear
        pshs    a
        lda     ,x
        ora     #$80
        bra     pf_irq_store
pf_irq_clear
        pshs    a
        lda     ,x
        anda    #$7f
pf_irq_store
        sta     ,x
        puls    a
        leax    16,x
        leay    -1,y
        bne     pf_irq_loop
* Changing IRQ attributes must not discard an expanded PF suffix.
        puls    cc
        lbsr    pf_display
        lbra    done

* Consume one expanded character, or one ordinary FIFO entry.
* Raw 2Dh continues to use dequeue_key without translating PF.
cooked_dequeue
        clra
        bra     cooked_dequeue_mode
cooked_dequeue_wire
        lda     #1
cooked_dequeue_mode
        sta     cook_sjis
        clr     editpf
        tst     cook_sjis
        beq     cooked_dequeue_pf
        tst     sjkey_pending
        beq     cooked_dequeue_pf
        clr     sjkey_pending
        ldb     sjkey_trail
        clra
        rts
cooked_dequeue_pf
        tst     pf_left
        bne     pf_expand_next
cooked_dequeue_raw
        lbsr    dequeue_key
        cmpa    #$80
        beq     cooked_dequeue_done
        tsta
        beq     cooked_dequeue_ordinary
        cmpa    #1
        bne     cooked_dequeue_raw
        bitb    #$10
        bne     cooked_dequeue_special
        andb    #$0f
        cmpb    #1
        blo     cooked_dequeue_raw
        cmpb    #10
        bhi     cooked_dequeue_raw
        lbsr    pf_slot
        lda     ,x+
        bita    #$80
        bne     cooked_dequeue_raw
        anda    #$7f
        beq     cooked_dequeue_raw
        sta     pf_left
        stx     pf_ptr
        bra     pf_expand_next
cooked_dequeue_ordinary
        tst     cook_sjis
        beq     cooked_dequeue_single
        tfr     b,a
        lbsr    sj_key_encode
        bcc     cooked_dequeue_key_first
        stb     sjkey_trail
        inc     sjkey_pending
cooked_dequeue_key_first
        tfr     a,b
cooked_dequeue_single
        clra
        rts
cooked_dequeue_special
        bsr     cooked_special
        bcs     cooked_dequeue_raw
        rts
pf_expand_next
        inc     editpf
        ldx     pf_ptr
        ldb     ,x+
        stx     pf_ptr
        dec     pf_left
        clra
cooked_dequeue_done
        rts

* Stock E310..E323: index = (raw >> 5)*10 + (raw & 0F).
* Only the documented 10..19,30..39,50..59 groups are valid.
* CE0D/CE15 select C880/C89E according to console flag 8.
* Return raw-style D=00xx (carry clear), or carry set for invalid.
* Preserve U: cooked status uses it as the character count.
cooked_special
        cmpb    #$59
        bhi     cooked_special_bad
        tfr     b,a
        anda    #$0f
        cmpa    #9
        bhi     cooked_special_bad
        pshs    a
        lsrb
        lsrb
        lsrb
        lsrb
        lsrb
        lda     #10
        mul
        addb    ,s+
        ldx     #special_native
        lda     conflags
        bita    #1
        beq     cooked_special_get
        ldx     #special_alternate
cooked_special_get
        ldb     b,x
        clra
        andcc   #$fe
        rts
cooked_special_bad
        orcc    #1
        rts
special_native
        fcb     $12,$0c,$05,$11,$7f,$0b,$1e,$1f,$1d,$1c
        fcb     $12,$15,$05,$11,$7f,$01,$19,$1a,$02,$06
        fcb     $12,$16,$05,$11,$7f,$0b,$1e,$1f,$1d,$1c
special_alternate
        fcb     $12,$1a,$18,$11,$7f,$1e,$0b,$0a,$08,$0c
        fcb     $12,$15,$18,$11,$7f,$1e,$0b,$0a,$08,$0c
        fcb     $12,$16,$18,$11,$7f,$1e,$0b,$0a,$08,$0c

cmd_cooked
* Stock E228 calls E239 before examining any mode bits.
        tst     keyalloc
        lbne    cooked_denied
        lda     conflags
        bita    #$10
        lbne    cooked_denied
        lda     mail+3
        bita    #$04
        bne    cooked_status
        pshs    a
        bita    #$02
        beq     cooked_poll
        orcc    #$40
        lda     tail
        sta     head
        clr     pf_left
        clr     sjkey_pending
        andcc   #$bf
cooked_poll
        lbsr    service_blocked_events
        lbsr    cooked_dequeue_wire
        cmpa    #$80
        bne     cooked_ready
        lda     ,s
        bita    #1
        bne     cooked_poll
        ldd     #$8000
        bra     cooked_store
cooked_ready
* cooked_dequeue returns ordinary/translated/expanded characters as 00xx.
        tsta
        bne     cooked_poll
        tfr     b,a
        ldb     #1
cooked_store
        leas    1,s
        std     mail+3
        lbra    done
* Stock E228: bit 2 selects status/peek; bit 0 selects count.
* Bit 1 is ignored in this mode (not a request to flush).
* Count/peek ordinary and translated special keys, plus PF expansions.
cooked_status
        pshs    a
        orcc    #$40
        lda     head
        ldb     tail
        pshs    b
        clra
        ldb     pf_left
        tfr     d,u
        tst     sjkey_pending
        beq     cooked_status_pf
        leau    1,u
        lda     1,s
        bita    #1
        bne     cooked_status_pf
        lda     sjkey_trail
        ldb     #1
        lbra    cooked_status_store
cooked_status_pf
        tst     pf_left
        beq     cooked_status_start
        lda     1,s
        bita    #1
        bne     cooked_status_start
        ldx     pf_ptr
        lda     ,x
        ldb     #1
        lbra     cooked_status_store
cooked_status_start
        lda     head
cooked_status_loop
        cmpa    ,s
        beq     cooked_status_end
        pshs    a
        ldx     #fifo
        lsla
        leax    a,x
        ldd     ,x
        tsta
        beq     cooked_status_ordinary
        cmpa    #1
        bne     cooked_status_next
        bitb    #$10
        bne     cooked_status_special
        andb    #$0f
        cmpb    #1
        blo     cooked_status_next
        cmpb    #10
        bhi     cooked_status_next
        lbsr    pf_slot
        lda     ,x+
        bita    #$80
        bne     cooked_status_next
        tsta
        beq     cooked_status_next
        ldb     2,s
        bitb    #1
        beq     cooked_status_pf_peek
        leau    a,u
        bra     cooked_status_next
cooked_status_pf_peek
        ldb     ,x
        bra     cooked_status_char
cooked_status_special
        lbsr    cooked_special
        bcs     cooked_status_next
        bra     cooked_status_char
cooked_status_ordinary
        tfr     b,a
        lbsr    sj_key_encode
        bcc     cooked_status_first
        lda     2,s
        bita    #1
        bne     cooked_status_double
* Recompute the first byte without modifying the queue or pending state.
        ldd     ,x
        tfr     b,a
        lbsr    sj_key_encode
        bra     cooked_status_first
cooked_status_double
        leau    1,u
        bra     cooked_status_count
cooked_status_first
        tfr     a,b
cooked_status_char
        lda     2,s
        bita    #1
        bne     cooked_status_count
        tfr     b,a
        ldb     #1
        leas    1,s
        bra     cooked_status_store
cooked_status_count
        leau    1,u
cooked_status_next
        puls    a
        inca
        anda    #$3f
        bra     cooked_status_loop
cooked_status_end
        lda     1,s
        bita    #1
        beq     cooked_status_empty
        tfr     u,d
        bra     cooked_status_store
cooked_status_empty
        ldd     #$8000
cooked_status_store
        leas    2,s
        andcc   #$bf
        std     mail+3
        bra    done
cooked_denied
* Stock CB20 returns 46h without writing the argument/result bytes.
        lda     #$46
        sta     mail
        bra    done
cmd_keyalloc
        lda     mail+3
        sta     keyalloc
        bra    done
cmd_key
        bsr     dequeue_key
        std     mail+3
        bra     done
dequeue_key
        orcc    #$40
        lda     head
        cmpa    tail
        beq     no_key
        ldx     #fifo
        lsla
        leax    a,x
        ldd     ,x
        pshs    d
        inc     head
        lda     head
        anda    #$3f
        sta     head
        puls    d
        bra     key_done
no_key
        ldd     #$8000
key_done
        andcc   #$bf
        rts
done
        tst     end_mode
        beq     done_ready
* Like stock CA88, queue a completion before READY. If the preceding
* completion is still pending, service ACKs rather than overwrite it.
done_end_wait
        tst     end_pending
        beq     done_end_queue
        lbsr    service_key_event
        bra     done_end_wait
done_end_queue
        lda     end_cmd
        ldb     mail
        tst     mail+1
        bpl     done_end_store
        ldd     #$6400
done_end_store
        std     end_pending
done_ready
        clr     mail+2
        lbra     ready

* Parser state 0 normal, 1 ESC, 2 attribute, 3 X, 4 Y.
* States 5 and 6 consume the two ESC . cursor shape arguments.
* State 7 consumes the native 11h attribute argument.
* States 8/9 consume ESC = row+20h,column+20h.
output
        ldb     state
        lbeq    stream_byte
        clr     state
        cmpb    #1
        lbeq    escape
        cmpb    #2
        beq    set_attr
        cmpb    #3
        beq    set_x
        cmpb    #5
        lbeq    shape_first
        cmpb    #6
        lbeq    shape_last
        cmpb    #7
        beq    native_attr
        cmpb    #8
        beq     esc_position_row
        cmpb    #9
        beq     esc_position_col
        cmpb    #10
        lbeq    repeat_count
        cmpb    #11
        lbeq    repeat_byte
        cmpb    #12
        lbeq    jis_prefix_high
        cmpb    #13
        lbeq    jis_prefix_low
        cmpa    nrows
        bhs     output_ret
        ldb     tmpx
        cmpb    ncols
        bhs     output_ret
        sta     row
        stb     col
        rts
esc_position_row
        suba    #$20
        sta     tmpx
        lda     #9
        sta     state
        rts
esc_position_col
        suba    #$20
        cmpa    ncols
        bhs     output_ret
        ldb     tmpx
        cmpb    nrows
        bhs     output_ret
        sta     col
        stb     row
        rts
set_x
        sta     tmpx
        lda     #4
        sta     state
        rts
set_attr
        anda    #$3f
        sta     attr
output_ret
        rts
* Stock D2C6: 11h calls E7FF just like ESC G, then marks the
* current text cell's attribute bit 7 (stock field boundary).
native_attr
        bsr     set_attr
        lbsr    cell_address
        lda     1,x
        bita    #$40
        bne     output_ret
        ora     #$80
        sta     1,x
        rts
native_attr_begin
* The alternate stock control table maps 11h to a no-op.
        lda     conflags
        bita    #1
        bne     output_ret
        lda     #7
        sta     state
        rts
escape
        cmpa    #'G
        bne     esc_t
        lda     #2
        sta     state
        rts
esc_t
        cmpa    #'=
        bne     esc_other
        lda     #8
        sta     state
        rts
esc_other
        cmpa    #$2e
        beq     shape_begin
        cmpa    #'1
        lbeq    tab_set
        cmpa    #'2
        lbeq    tab_clear
        cmpa    #'3
        lbeq    tab_default
        cmpa    #'T
        lbeq    erase_line
        cmpa    #'Y
        lbeq    erase_end
        cmpa    #'*
        lbeq    clear_all
        rts
shape_begin
        lda     #5
        sta     state
        rts
shape_first
        anda    #$7f
        sta     curshape
        lda     #6
        sta     state
        rts
shape_last
        anda    #$1f
        sta     curend
* Stock CD3E: keep requested R10/R11 separately from effective
* hardware values. Hiding a cursor forces R10=20h, not merely
* setting bit 5 of the requested blinking mode.
apply_cursor_shape
        ldb     curshape
        lda     conflags+1
        bita    #1
        bne     cursor_shape_visible
        ldb     #$20
cursor_shape_visible
        lda     #10
        std     crtc
        lda     #11
        ldb     curend
        std     crtc
        rts
* Only normal stream bytes are candidates for Shift-JIS.
* Native ESC and position argument states take precedence.
stream_byte
        tst     sjmode
        lbpl    normal
        ldb     sjlead
        bne     sj_trail
sj_new
        bsr     sj_is_lead
        lbcc    normal
sj_save
        sta     sjlead
        rts
sj_trail
        clr     sjlead
* Keep the established recovery for malformed trails/control bytes.
        cmpa    #$40
        blo     sj_new
        cmpa    #$fc
        bhi     sj_new
        cmpa    #$7f
        beq     sj_new
        exg     a,b
        bsr     sj_decode_pair
        lbcs    sj_draw
* An explicit converted glyph is not a CP/M direct-draw placeholder,
* even if its ANK code is 87h. Bypass parser and placeholder handling.
        pshs    a
        ldd     kcount
        lbeq    print_clean
        lbra    print_erase

* Stock EBD7: 80..9F and E0..FC start a two-byte record.
* Return carry set for a lead; leave the input byte unchanged.
sj_is_lead
        cmpa    #$80
        blo     sj_not_lead
        cmpa    #$a0
        blo     sj_lead
        cmpa    #$e0
        blo     sj_not_lead
        cmpa    #$fd
        blo     sj_lead
sj_not_lead
        andcc   #$fe
        rts
sj_lead
        orcc    #1
        rts

* Convert a Shift-JIS pair by classifying the lead and trail separately.
* A=lead, B=trail. C=0: ANK in A; C=1: JIS in D.
* F9C0..F9DF encode ANK 80..9F, F9E0..F9FC encode ANK E0..FC.
sj_decode_pair
        cmpa    #$f9
        bne     sj_to_jis
        cmpb    #$c0
        blo     sj_to_jis
        cmpb    #$fd
        bhs     sj_to_jis
        bitb    #$20
        bne     sj_special_ank
        andb    #$bf
sj_special_ank
        tfr     b,a
        andcc   #$fe
        rts
sj_to_jis
        cmpa    #$80
        beq     sj_blank_pair
        cmpa    #$f0
        bhs     sj_blank_pair
* Normalize the upper lead range into the consecutive lower range,
* then convert the zero-based lead index to the first JIS row.
        cmpa    #$e0
        blo     sj_normalized_lead
        suba    #$40
sj_normalized_lead
        suba    #$81
        lsla
        adda    #$21
* The high trail range is the second row; subtract its extra offset.
* In the first row, omit the unused 7F trail. Both share the 1F bias.
        cmpb    #$9f
        blo     sj_first_row
        inca
        subb    #$5f
        bra     sj_trail_bias
sj_first_row
        cmpb    #$7f
        blo     sj_trail_bias
        decb
sj_trail_bias
        subb    #$1f
* FM-11 external glyph alias: JIS 2242..227F -> 7542..757F.
        cmpa    #$22
        bne     sj_jis_result
        cmpb    #$42
        blo     sj_jis_result
        cmpb    #$80
        bhs     sj_jis_result
        lda     #$75
        bra     sj_jis_result
sj_blank_pair
        ldd     #$2121
sj_jis_result
        orcc    #1
        rts

* JIS to Shift-JIS. Valid JIS in D, pair in D.
* Preserve the FM-11 full-width space and external glyph alias.
sj_encode_jis
        cmpd    #$2121
        bne     sj_encode_alias
        ldd     #$2020
        rts
sj_encode_alias
        cmpa    #$75
        bne     sj_encode_row
        cmpb    #$42
        blo     sj_encode_row
        cmpb    #$80
        bhs     sj_encode_row
        lda     #$22
sj_encode_row
* Pair adjacent JIS rows into a lead index. Calculate the entire
* trail offset for each row parity, then omit the 7F trail value.
        lsra
        bcs     sj_encode_first
        deca
        addb    #$7d
        bra     sj_encode_gap
sj_encode_first
        addb    #$1f
sj_encode_gap
        cmpb    #$7f
        blo     sj_encode_lead
        incb
sj_encode_lead
* Normalize the upper lead index by the gap between the ranges,
* then apply the shared lead bias.
        cmpa    #$2f
        blo     sj_encode_bias
        adda    #$40
sj_encode_bias
        adda    #$71
        rts
* EBBD..EBD6: A=ANK, B=selected escape lead (81 or F9).
* Return carry clear for a single byte, set for a pair in D.
sj_encode_ank
        pshs    b
        lbsr    sj_is_lead
        puls    b
        bcc     sj_encode_ank_done
        cmpa    #$a0
        bhs     sj_encode_ank_pair
        ora     #$40
sj_encode_ank_pair
        exg     a,b
        orcc    #1
sj_encode_ank_done
        rts

* E2E5..E2F9: convert ordinary keyboard bytes only in Shift-JIS
* mode with auxiliary bit0 clear. Preserve PF and raw-key protocols.
* A=input; carry clear single A, carry set pair D. No state changes.
sj_key_encode
        tst     sjmode
        bpl     sj_key_single
        ldb     sjaux
        bitb    #1
        bne     sj_key_single
        bitb    #$40
        beq     sj_key_81
        ldb     #$f9
        bra     sj_encode_ank
sj_key_81
        ldb     #$81
        bra    sj_encode_ank
sj_key_single
        andcc   #$fe
        rts

sj_draw
        std     kcode
* Validate before wrapping, then select the source after any scroll.
        pshs    d
        lbsr    ext_offset
        puls    d
        bcc     sj_valid
        lbsr    jis_selector
        lbcs    output_ret
sj_valid
* In 40-column mode one cell is already 16 pixels wide.
        lda     ncols
        cmpa    #40
        beq     sj_fits
        lda     col
        cmpa    lastcol
        blo     sj_fits
        clr     col
        lbsr    linefeed
sj_fits
        ldd     kcode
        std     kanji_jis
        lbsr    font_select_jis
        lbcs    output_ret
        clr     kdrawmode
        lbsr    draw_kanji
        lda     col
        inca
        ldb     ncols
        cmpb    #40
        beq     sj_check_advance
        inca
sj_check_advance
        cmpa    ncols
        blo     sj_advance
        clr     col
        lbra    linefeed
sj_advance
        sta     col
        rts

normal
* D1D4..D1E8: DEL is ignored; flag 1 enables control dispatch.
        cmpa    #$7f
        lbeq    output_ret
        cmpa    #$20
        lbhs    printable
        ldb     conflags+1
        bitb    #2
        lbeq    printable
        ldb     conflags
        bitb    #1
        beq     normal_native
        cmpa    #$0b
        lbeq    up
        cmpa    #$0c
        beq     alternate_next
        cmpa    #$1a
        lbeq    clear_all
        cmpa    #$1e
        lbeq    home
        cmpa    #$12
        lbeq    output_ret
        cmpa    #$13
        lbeq    output_ret
        cmpa    #$1c
        lbeq    output_ret
        cmpa    #$1d
        lbeq    output_ret
        cmpa    #$1f
        lbeq    output_ret
        bra     normal_native
alternate_next
        inc     col
        lda     col
        cmpa    ncols
        lblo    output_ret
        clr     col
        lbra    down
normal_native
        cmpa    #$01
        lbeq    jis_prefix
        cmpa    #$08
        lbeq    native_bs
        cmpa    #$09
        lbeq     tab
        cmpa    #$0a
        lbeq    native_lf
        cmpa    #$0b
        lbeq     home
        cmpa    #$0c
        lbeq    clear_all
        cmpa    #$0d
        lbeq    native_cr
        cmpa    #$11
        lbeq     native_attr_begin
        cmpa    #$12
        lbeq    position
        cmpa    #$13
        beq    repeat_begin
        cmpa    #$15
        lbeq    erasegfx_fill
        cmpa    #$16
        lbeq    native_clear_gfx
        cmpa    #$1b
        lbeq     begin_esc
        cmpa    #$1c
        lbeq     right
        cmpa    #$1d
        lbeq     left
        cmpa    #$1e
        lbeq     up
        cmpa    #$1f
        lbeq     down
        rts
printable
        pshs    a
        ldd     kcount
        beq     print_clean
* Japanese CP/M-86 writes command 34h, then two transparent
* ANK cells to advance the cursor. Do not erase a directly drawn
* glyph for its normal/reverse placeholder. Stream glyphs remain
* owned by the stream console and are erased on ordinary overwrite.
        lda     row
        sta     krow
        lda     col
        sta     kcol
        lbsr    kanji_cell
        bita    #$80
        beq     print_erase
        lda     ,s
        cmpa    #$20
        beq     print_consume
        cmpa    #$87
        bne     print_erase
print_consume
        lda     1,x
        anda    #$ef
        sta     1,x
        leas    1,s
        bra     print_advance
print_erase
        lbsr    erase_at_cursor
print_clean
        lbsr    cell_address
        puls    a
        ldb     attr
        std     ,x
        bra     print_advance
print_advance
        inc     col
        lda     col
        cmpa    ncols
        lblo     output_ret
* D25E: flag 13 suppresses automatic wrap for ANK output.
        lda     conflags
        bita    #$20
        beq     print_wrap
        dec     col
        rts
print_wrap
        clr     col
        lbra    linefeed
* D302: 13h count, raw byte. Count zero does nothing.
repeat_begin
        lda     #10
        sta     state
        rts
repeat_count
        sta     tmpx
        lda     #11
        sta     state
        rts
repeat_byte
        ldb     tmpx
        beq     repeat_done
repeat_loop
        pshs    d
        bsr    printable
        puls    d
        decb
        bne     repeat_loop
repeat_done
        rts
* E725: control 01h accepts two JIS bytes in mode 1 or FF.
jis_prefix
        tst     sjmode
        lbeq    output_ret
        lda     #12
        sta     state
        rts
jis_prefix_high
        sta     tmpx
        lda     #13
        sta     state
        rts
jis_prefix_low
        tfr     a,b
        lda     tmpx
        lbra    sj_draw
native_clear_gfx
        lda     erase_selector
        lbsr    erase_text_region
        lbsr    erasegfx_fill
        lbra    pf_display
position
        lda     #3
        sta     state
        rts
begin_esc
        lda     #1
        sta     state
        rts
home
        lda     region_top
        sta     row
carriage
        clr     col
        rts
* D2B0/D2B8: flag 5 couples CR and LF.
native_cr
        clr     col
        lda     conflags+1
        bita    #$20
        lbeq    output_ret
        lbra    linefeed
native_lf
        lbsr    linefeed
        lda     conflags+1
        bita    #$20
        lbeq    output_ret
        clr     col
        rts
* D318: BS stops at a field boundary, otherwise goes to the
* previous cell. Compatible JIS ownership bits are not field markers.
native_bs
* The descriptor boundaries survive text writes and managed JIS
* ownership. Test their logical positions before consulting bit 7.
        tst     col
        bne     native_bs_marker
        lda     row
        beq     move_ret
        cmpa    region_top
        beq     move_ret
        cmpa    region_end
        beq     move_ret
        tst     region_res
        beq     native_bs_marker
        cmpa    lastrow
        beq     move_ret
native_bs_marker
        lbsr    cell_address
        lda     1,x
        anda    #$c0
        cmpa    #$80
        beq     move_ret
        dec     col
        bpl     move_ret
        lda     lastcol
        sta     col
        bra     up
left
        dec     col
        bpl     move_ret
        lda     lastcol
        sta     col
        rts
right
        inc     col
        lda     col
        cmpa    ncols
        blo     move_ret
        clr     col
        rts
up
        lda     row
        cmpa    region_top
        bls     up_wrap
        dec     row
        rts
up_wrap
        lda     region_end
        deca
        sta     row
        rts
down
        inc     row
        lda     row
        cmpa    region_end
        blo     move_ret
        lda     region_top
        sta     row
move_ret
        rts
tab_set
        lda     conflags+1
        bita    #4
        bne     tab_set_bit
        ora     #4
        sta     conflags+1
        ldx     #tabmap
        ldb     #10
tab_clear_all
        clr     ,x+
        decb
        bne     tab_clear_all
tab_set_bit
        lda     col
        bsr     tab_bit
        ora     ,x
        sta     ,x
        rts
tab_clear
        lda     col
        bsr     tab_bit
        coma
        anda    ,x
        sta     ,x
        rts
tab_default
        lda     conflags+1
        anda    #$fb
        sta     conflags+1
        rts
* A=column, returns X=bitmap byte, A=MSB-first mask.
tab_bit
        tfr     a,b
        lsrb
        lsrb
        lsrb
        ldx     #tabmap
        leax    b,x
        anda    #7
        pshs    x
        ldx     #tab_masks
        lda     a,x
        puls    x,pc
tab_masks
        fcb     $80,$40,$20,$10,$08,$04,$02,$01
* D324..D355: TAB writes spaces, stopping at the next set
* bitmap bit or at the margin; with flag 2 clear it writes one.
tab
        lda     col
        pshs    a
        lda     #$20
        lbsr    printable
        puls    a
        cmpa    col
        bhs     tab_done
        lda     conflags+1
        bita    #4
        beq     tab_done
        lda     col
        bsr     tab_bit
        bita    ,x
        beq     tab
tab_done
        rts

* CRTC addresses are TWO text cells per unit, not one.
* start is a byte offset into the 4 KiB text ring.
cell_address
        lda     row
        ldb     ncols
        mul
        lslb
        rola
        addd    start
        ifdef   NATIVE6309
        clre
        ldf     col
        addr    w,d
        addr    w,d
        else
        addb    col
        adca    #0
        addb    col
        adca    #0
        endc
        anda    #$0f
        ora     #$80
        tfr     d,x
        rts
update_cursor
        bsr    cell_address
        cmpx    oldcur
        beq     cursor_unchanged
        stx     oldcur
        tfr     x,d
        anda    #$0f
        bitb    #2
        beq     even_cursor
        pshs    d
        lda     shadow
        ora     #$20
        bra     cursor_bit
even_cursor
        pshs    d
        lda     shadow
        anda    #$df
cursor_bit
        sta     shadow
        sta     ctl
        puls    d
        lsra
        rorb
        lsra
        rorb
        pshs    b
* A is high address byte; write index then data.
        tfr     a,b
        lda     #14
        std     crtc
        puls    b
        lda     #15
        std     crtc
cursor_unchanged
        rts
update_start
        pshs    cc
        orcc    #$40
        ldd     start
        lsra
        rorb
        lsra
        rorb
        pshs    b
        tfr     a,b
        lda     #12
        std     crtc
        puls    b
        lda     #13
        std     crtc
        puls    cc,pc
linefeed
        lda     row
        cmpa    region_top
        blo     linefeed_physical
        inca
        cmpa    region_end
        beq     scroll
        blo     linefeed_store
        deca
linefeed_physical
        inca
        cmpa    nrows
        blo     linefeed_store
        clra
linefeed_store
        sta     row
        rts
scroll
        clr     readspan
        tst     region_top
        bne     scroll_region
        lda     region_end
        cmpa    nrows
        bne     scroll_region
        lbsr    console_field_clear
        lbsr    scroll_kanji
        ldd     start
        addd    rowbytes
        anda    #$0f
        std     start
        pshs    a
        lda     col
        pshs    a
        clr     col
        lbsr    erase_line
        puls    a
        sta     col
        puls    a
        lbsr    console_field_rows
        bra    update_start

* Partial-region scroll: preserve the text ring origin. Move
* rows upwards in logical order, resolving each cell with wrap.
* Managed glyphs are copied with their JIS metadata and raster
* regenerated at the destination. Outside glyphs remain intact.
scroll_region
        pshs    d,x,y,u
        lbsr    console_field_clear
        ldd     ct_pos
        pshs    d
        ldd     copy_delta
        pshs    d
        lda     ct_pair
        pshs    a
        ldd     #$00ff
        std     copy_delta
        lda     #3
        sta     ct_pair
        lda     region_top
        inca
        sta     ct_pos+1
scroll_region_row
        lda     ct_pos+1
        cmpa    region_end
        bhs     scroll_region_blank
        clr     ct_pos
scroll_region_cell
        lbsr    copy_console_one
        lda     ct_pos
        adda    copy_step
        sta     ct_pos
        cmpa    ncols
        blo     scroll_region_cell
        inc     ct_pos+1
        bra     scroll_region_row
scroll_region_blank
        lda     col
        pshs    a
        clr     col
        bsr    erase_line
        puls    a
        sta     col
        puls    a
        sta     ct_pair
        puls    d
        std     copy_delta
        puls    d
        std     ct_pos
        lbsr    console_field_rows
        puls    d,x,y,u,pc

clear_all
        clr     readspan
        lbsr    clear_kanji
        lda     region_top
        sta     row
        clr     col
        ldd     #0
        std     start
        ldx     #$8000
        ldy     #2048
        bsr    blank_cells
        lbsr    update_start
        lbra    pf_display
erase_line
        ldd     kcount
        beq     erase_line_text
        pshs    a,b
        lda     row
        sta     krow
        lda     col
        sta     kcol
        ldb     ncols
        subb    col
        clra
        lbsr    erase_range
        puls    a,b
erase_line_text
        lbsr    cell_address
        ldb     ncols
        subb    col
        clra
        tfr     d,y
        bra    blank_cells
erase_end
        ldd     kcount
        beq     erase_end_text
        lda     row
        sta     krow
        lda     col
        sta     kcol
        lda     nrows
        suba    row
        ldb     ncols
        mul
        subb    col
        sbca    #0
        lbsr    erase_range
erase_end_text
        lbsr    cell_address
        pshs    x
        lda     nrows
        suba    row
        ldb     ncols
        mul
        subb    col
        sbca    #0
        tfr     d,y
        puls    x
blank_cells
        clra
        ldb     attr
blank_loop
        std     ,x++
        cmpx    #$9000
        blo     blank_next
        ldx     #$8000
blank_next
        leay    -1,y
        bne     blank_loop
        rts


* 24h: graphics status. Stock D10B copies AFE6 verbatim into +3.
* Japanese CP/M-86 loader tests bit 5 (Kanji ROM) and bit 6
* (400-line mode) here. Do not infer these from the main FDA0 mask.
* Remaining fields describe this firmware's fixed graphics configuration:
* page 0, all three planes, 400-line mode, origin zero, full viewport.
* +6 is left untouched by the stock routine.
* 02h full console erase (stock CEEF, +3=0, +4 attribute).
* Other erase modes select regions and are not yet implemented.
* 01h geometry subset. Stock CC7E selects 40/80 columns and
* 20/25 rows from +4/+5. Preserve existing attribute and flag state.
* A=columns, B=rows. Clear old geometry before switching.
cmd_console_init
* CC7E: +8 enables the PF row, not a generic reserved row.
* +9 requests clearing. Retain existing text for same-geometry
* region changes; initialize the new cursor and field boundary.
        lda     mail+4
        cmpa    #40
        beq     console_cols_ok
        lda     #80
console_cols_ok
        ldb     mail+5
        cmpb    #20
        beq     console_rows_ok
        ldb     #25
console_rows_ok
        pshs    d
        cmpa    ncols
        bne     console_geometry_change
        cmpb    nrows
        bne     console_geometry_change
        bra     console_same_geometry
console_geometry_change
        lbsr    clear_all
        puls    d
        lbsr    geometry_store
        lbsr    clear_all
        bra     console_region_set
console_same_geometry
        leas    2,s
        bsr    console_field_clear
console_region_set
        clr     readspan
        lda     mail+8
        sta     region_res
        ldb     nrows
        tsta
        beq     console_region_limit
        decb
console_region_limit
        lda     mail+6
        pshs    b
        cmpa    ,s
        blo     console_region_top
        lda     ,s
        deca
console_region_top
        sta     region_top
        adda    mail+7
        bcs     console_region_max
        cmpa    region_top
        bls     console_region_max
        cmpa    ,s
        bls     console_region_end
console_region_max
        lda     ,s
console_region_end
        leas    1,s
        sta     region_end
        bsr    console_crtc_geometry
        lda     region_top
        sta     row
        clr     col
        tst     mail+9
        beq     console_region_cursor
        lda     mail+3
        lbsr    set_attr
* Clear again with the requested attribute; clear_all homes to region.
        lbsr    clear_all
console_region_cursor
        bsr     console_field_rows
        lbsr    pf_display
        ldd     #$ffff
        std     oldcur
        lbsr    update_cursor
        lbra    done
* CF08..CF24 walks region boundary descriptors, not each row.
* Protect the compatible JIS markers and retain the cursor.
console_field_clear
        inc     field_remove
        bra     console_field_walk
console_field_rows
        clr     field_remove
console_field_walk
        pshs    d,x
        ldd     col
        pshs    d
        clr     col
        clr     row
        bsr     console_field_mark
        lda     region_top
        sta     row
        bsr     console_field_mark
        lda     region_end
        sta     row
        bsr     console_field_mark
        lda     nrows
        tst     region_res
        beq     console_field_limit
        deca
console_field_limit
        sta     row
        bsr     console_field_mark
        lda     nrows
        sta     row
        bsr     console_field_mark
        puls    d
        std     col
        clr     field_remove
        puls    d,x,pc
console_field_mark
        lbsr    cell_address
        lda     1,x
        bita    #$40
        bne     console_field_return
        tst     field_remove
        beq     console_field_set
        anda    #$7f
        bra     console_field_store
console_field_set
        ora     #$80
console_field_store
        sta     1,x
console_field_return
        rts

* CCF3..CD38: geometry is selected by columns, rows and line mode.
* The CRTC's four horizontal and six vertical registers are independent.
console_crtc_geometry
        pshs    d,x,y
        ldx     #console_horizontal
        lda     ncols
        cmpa    #80
        beq     console_crtc_columns
        leax    8,x
console_crtc_columns
        ldy     #console_vertical
        lda     nrows
        cmpa    #20
        bne     console_crtc_lines
        leay    12,y
console_crtc_lines
        lda     displaygfx
        bita    #$40
        beq     console_crtc_write
        leax    4,x
        leay    6,y
console_crtc_write
        clra
console_crtc_h
        ldb     ,x+
        std     crtc
        inca
        cmpa    #4
        blo     console_crtc_h
console_crtc_v
        ldb     ,y+
        std     crtc
        inca
        cmpa    #10
        blo     console_crtc_v
        puls    d,x,y,pc
console_horizontal
        fcb     $3f,$28,$32,$04,$35,$28,$2c,$04
        fcb     $1f,$14,$19,$02,$1a,$14,$16,$02
console_vertical
        fcb     $1f,$06,$19,$19,0,7,$1a,$08,$19,$19,0,15
        fcb     $19,2,$14,$14,0,9,$15,0,$14,$14,0,19

* E184 PF display: ten fields, 7+1 (80 columns) or 3+1 (40).
* Raw mode copies bytes literally. SJIS mode uses the shared decoder,
* never the console control parser; a wide glyph may not cross a field.
pf_display
        tst     region_res
        lbeq    pf_display_return
        pshs    d,x,y,u
        ldd     col
        pshs    d
        lda     attr
        ldb     $afe1
        pshs    d
        lda     kdrawmode
        pshs    a
        clr     col
        lda     lastrow
        sta     row
        ldd     kcount
        beq     pf_display_address
        clr     kcol
        lda     lastrow
        sta     krow
        clra
        ldb     ncols
        lbsr    erase_range
pf_display_address
        ldu     #pf_table
        leas    -4,s       * cells left, bytes left, width, slots left
        lda     #10
        sta     3,s
        lda     #7
        ldb     ncols
        cmpb    #80
        beq     pf_display_width
        lda     #3
pf_display_width
        sta     2,s
pf_display_slot
        lda     ,u+
        ldb     #$0d
        bita    #$80
        beq     pf_display_attr
        ldb     #$0b
pf_display_attr
        stb     attr
        anda    #$7f
        sta     1,s
        lda     2,s
        sta     ,s
pf_display_cell
        tst     1,s
        beq    pf_display_blank
        dec     1,s
        lda     ,u+
        tst     sjmode
        bpl    pf_display_ank
        lbsr    sj_is_lead
        bcc    pf_display_ank
        tst     1,s
        beq    pf_display_blank
        dec     1,s
        ldb     ,u+
        cmpb    #$40
        blo    pf_display_blank
        cmpb    #$fc
        bhi    pf_display_blank
        cmpb    #$7f
        beq    pf_display_blank
        lbsr    sj_decode_pair
        bcc     pf_display_ank
* In 40-column mode a JIS glyph occupies one logical cell.
* At the last 80-column cell, blank instead of wrapping or drawing
* into the separator. Keep the PF pointer across font/raster calls.
        pshs    d
        lda     ncols
        cmpa    #40
        beq     pf_display_jis_fit
        lda     2,s
        cmpa    #2
        blo     pf_display_jis_clip
pf_display_jis_fit
        puls    d
        std     kanji_jis
        pshs    u
        lbsr    font_select_jis
        bcs     pf_display_jis_bad
        clr     kdrawmode
        lbsr    draw_kanji
        puls    u
        lda     ncols
        cmpa    #40
        beq     pf_display_advance
        inc     col
        dec     ,s
        bra     pf_display_advance
pf_display_jis_bad
        puls    u
        lda     ncols
        cmpa    #40
        beq     pf_display_blank
        clra
        bsr    pf_display_store
        inc     col
        dec     ,s
        bra     pf_display_blank
pf_display_jis_clip
        leas    2,s
pf_display_blank
        clra
pf_display_ank
        bsr     pf_display_store
pf_display_advance
        inc     col
        dec     ,s
        bne    pf_display_cell
* U cannot advance more than 14 bytes in a field (7 cells).
* Round up to the next 16-byte definition slot.  pf_table is
* not 16-byte aligned after SUBOPT-4, so round relative to it.
        tfr     u,d
        subd    #pf_table
        andb    #$f0
        addd    #pf_table+16
        tfr     d,u
        clr     attr
        clra
        bsr     pf_display_store
        inc     col
        dec     3,s
        lbne    pf_display_slot
        leas    4,s
* Preserve private JIS ownership: bit7 on a left glyph cell would
* incorrectly mark it as a right half. Only mark ordinary PF cells.
        clr     col
        lbsr    cell_address
        lda     1,x
        bita    #$40
        bne     pf_display_restore
        ora     #$80
        sta     1,x
pf_display_restore
        puls    a
        sta     kdrawmode
        puls    d
        sta     attr
        stb     $afe1
        puls    d
        std     col
        puls    d,x,y,u
pf_display_return
        rts
pf_display_store
        pshs    a
        lbsr    cell_address
        puls    a
        ldb     attr
        std     ,x
        rts

geometry_store
        sta     ncols
        stb     nrows
        stb     region_end
        clr     region_top
        clr     region_res
        deca
        decb
        sta     lastcol
        stb     lastrow
        clra
        ldb     ncols
        lslb
        std     rowbytes
        rts

* CEEF/CF81: mode 0 all, 1 console region, 2 above, 3 below.
cmd_erase_console
        lda     mail+4
        bra     erase_console_common
cmd_erase2
        lda     mail+5
erase_console_common
        pshs    a
        lda     mail+3
        cmpa    #3
        bls     erase_console_valid
        leas    1,s
        lbra    cooked_denied
erase_console_valid
        puls    a
        lbsr    set_attr
        lda     mail+3
        sta     erase_selector
        bsr    erase_text_region
        lda     end_cmd
        cmpa    #$0d
        lbne    erase_console_finish
        lda     region_hi
        cmpa    region_lo
        lbeq    erase_console_finish
        bra    erase_console_graphics
* Shared text erase; A=region selector, does not access mailbox.
erase_text_region
        clr     readspan
        clr     region_lo
        ldb     nrows
        stb     region_hi
        tsta
        beq     erase_console_all
        cmpa    #1
        bne     erase_console_outer
        ldd     region_top
        std     region_lo
        bra     erase_console_range
erase_console_outer
        cmpa    #2
        bne     erase_console_below
        lda     region_top
        sta     region_hi
        bra     erase_console_range
erase_console_below
        lda     region_end
        sta     region_lo
        bra     erase_console_range
erase_console_all
        lbsr    clear_all
        bra     erase_console_cursor
erase_console_range
        lda     region_hi
        suba    region_lo
        beq    erase_text_return
        ldb     ncols
        mul
        pshs    d
* Retire only glyphs within the selected rows, preserving ring origins.
        clr     kcol
        lda     region_lo
        sta     krow
        puls    d
        pshs    d
        lbsr    erase_range
        ldd     col
        pshs    d
        clr     col
        lda     region_lo
        sta     row
        lbsr    cell_address
        ldy     2,s
        lbsr    blank_cells
        puls    d
        std     col
        leas    2,s
        lda     erase_selector
        cmpa    #1
        bne     erase_console_cursor
        clr     col
        lda     region_top
        sta     row
erase_console_cursor
        lbsr    console_field_rows
        lbsr    update_cursor
erase_text_return
        rts
erase_console_graphics
        lda     activegfx
        anda    #7
        beq    erase_console_finish
        bsr     graphics_row_stride
        lda     region_lo
        bsr     region_graphics_offset
        tfr     d,x
        lda     region_hi
        bsr     region_graphics_offset
        pshs    x
        subd    ,s++
        tfr     d,y
        lda     mail+4
        sta     erasemask
        lbsr    kanji_plane_control
        lda     #$ff
erase2_loop
        sta     ,x+
        leay    -1,y
        bne     erase2_loop
erase_console_finish
        lbsr    pf_display
        lbra    done
* Stock E853: 8/10 rasters per text row, doubled in 400-line
* mode. Keep every console graphics operation on the same grid.
graphics_row_stride
        ldb     #8
        lda     nrows
        cmpa    #20
        bne     graphics_stride_mode
        ldb     #10
graphics_stride_mode
        lda     displaygfx
        bita    #$40
        beq     graphics_stride_mul
        lslb
graphics_stride_mul
        lda     #80
        mul
        std     region_rbytes
        rts
* A row number -> D byte offset, preserves X.
region_graphics_offset
        pshs    a
        ldd     #0
        tst     ,s
        beq     region_graphics_done
region_graphics_loop
        addd    region_rbytes
        dec     ,s
        bne     region_graphics_loop
region_graphics_done
        leas    1,s
        rts

* DFDC: source rectangle +3..6, signed delta X/Y at +7/+8,
* low two bits of +9 select character/attribute/both.
* Initial ANK implementation rejects Kanji and out-of-range
* destinations before making changes. Copy in memmove order.
cmd_copy_console
        lda     mail+9
        anda    #3
        lbeq    cooked_denied
        sta     ct_pair
        lbsr    text_block_setup
* text_block_setup derives ct_pair from command number; restore mode.
        lda     mail+9
        anda    #3
        sta     ct_pair
        ldd     mail+7
        std     copy_delta
        lda     ct_first
        adda    mail+7
        cmpa    ncols
        lbhs    cooked_denied
        lda     ct_last
        adda    mail+7
        cmpa    ncols
        lbhs    cooked_denied
        lda     ct_first+1
        adda    mail+8
        cmpa    nrows
        lbhs    cooked_denied
        lda     ct_last+1
        adda    mail+8
        cmpa    nrows
        lbhs    cooked_denied
* No-op copies must not erase their own glyphs.
        ldd     copy_delta
        lbeq    done
* Reject split glyphs before modifying the rectangle. Attribute-only
* operations on existing glyphs remain unsupported.
        ldd     kcount
        lbeq     copy_console_begin
        lda     ct_first+1
        sta     krow
copy_preflight_row
* Partial copies are safe for ANK rectangles even with JIS elsewhere.
        lda     ct_pair
        cmpa    #3
        beq     copy_preflight_edges
        lda     ct_first
        sta     kcol
copy_preflight_cell
        lbsr    kanji_cell
        anda    #3
        lbne    cooked_denied
        lda     kcol
        ldb     krow
        pshs    d
        adda    copy_delta
        addb    copy_delta+1
        sta     kcol
        stb     krow
        lbsr    kanji_cell
        anda    #3
        puls    d
        lbne    cooked_denied
        sta     kcol
        stb     krow
        cmpa    ct_last
        lbeq    copy_preflight_next
        inc     kcol
        bra     copy_preflight_cell
copy_preflight_edges
        lda     ct_first
        sta     kcol
        lbsr    kanji_cell
        anda    #3
        cmpa    #2
        lbeq    cooked_denied
        lda     ncols
        cmpa    #40
        beq    copy_preflight_next
        lda     ct_last
        sta     kcol
        lbsr    kanji_cell
        anda    #3
        cmpa    #1
        lbeq    cooked_denied
* Also protect glyphs crossing the destination rectangle boundary.
* Overlapping copies remain valid if the intersected glyph is wholly
* inside the source rectangle (it is intentionally being moved).
        lda     krow
        pshs    a
        adda    copy_delta+1
        sta     krow
        lda     ct_first
        adda    copy_delta
        sta     kcol
        lbsr    kanji_cell
        anda    #3
        cmpa    #2
        bne     copy_dest_right
        lda     kcol
        cmpa    ct_first
        bls     copy_dest_bad
        cmpa    ct_last
        bhi     copy_dest_bad
        bsr     copy_dest_source_row
        bcs     copy_dest_bad
copy_dest_right
        lda     ct_last
        adda    copy_delta
        sta     kcol
        lbsr    kanji_cell
        anda    #3
        cmpa    #1
        bne     copy_dest_done
        lda     kcol
        cmpa    ct_first
        blo     copy_dest_bad
        cmpa    ct_last
        bhs     copy_dest_bad
        bsr     copy_dest_source_row
        bcs     copy_dest_bad
copy_dest_done
        puls    a
        sta     krow
        bra     copy_preflight_next
copy_dest_bad
        leas    1,s
        lbra    cooked_denied
copy_dest_source_row
        lda     krow
        cmpa    ct_first+1
        blo     copy_dest_outside
        cmpa    ct_last+1
        bhi     copy_dest_outside
        andcc   #$fe
        rts
copy_dest_outside
        orcc    #1
        rts
copy_preflight_next
        lda     krow
        cmpa    ct_last+1
        beq     copy_console_begin
        inc     krow
        lbra    copy_preflight_row
copy_console_begin
* Choose descending columns/rows for positive displacement.
        lda     ct_first+1
        tst     copy_delta+1
        ble     copy_console_y
        lda     ct_last+1
copy_console_y
        sta     ct_pos+1
copy_console_row
        lda     ct_first
        tst     copy_delta
        ble     copy_console_x
        lda     ct_last
copy_console_x
        sta     ct_pos
copy_console_cell
        bsr    copy_console_one
copy_console_next
        lda     ct_pos
        tst     copy_delta
        ble     copy_console_forward
        cmpa    ct_first
        beq     copy_console_nextrow
        dec     ct_pos
        dec     copy_step
        bne     copy_console_next
        bra     copy_console_cell
copy_console_forward
        cmpa    ct_last
        beq     copy_console_nextrow
        inc     ct_pos
        dec     copy_step
        bne     copy_console_next
        bra     copy_console_cell

copy_console_nextrow
        lda     ct_pos+1
        tst     copy_delta+1
        ble     copy_console_down
        cmpa    ct_first+1
        lbeq    done
        dec     ct_pos+1
        bra    copy_console_row
copy_console_down
        cmpa    ct_last+1
        lbeq    done
        inc     ct_pos+1
        bra    copy_console_row

* One logical source cell (or complete glyph) to translated destination.
* A positive X traversal starts at the right half; normalize to lead.
* Source code/attribute are read before destination is erased.
copy_console_one
        lda     #1
        sta     copy_step
        ldd     kcount
        beq    copy_ank
        ldd     ct_pos
        sta     kcol
        stb     krow
        lbsr    kanji_cell
        anda    #3
        beq    copy_ank
        cmpa    #2
        bne     copy_jis_lead
        dec     kcol
copy_jis_lead
        lbsr    kanji_cell
        anda    #$80
        sta     copy_meta
        lbsr    kanji_code_read
        std     kanji_jis
        ldd     col
        pshs    d
        lda     attr
        pshs    a
        lda     kcol
        adda    copy_delta
        ldb     krow
        addb    copy_delta+1
        std     col
        lda     ct_kattr
        sta     attr
        ldd     kanji_jis
        lbsr    font_select_jis
        bcs     copy_jis_restore
        lda     copy_meta
        sta     kdrawmode
        lbsr    draw_kanji
copy_jis_restore
        puls    a
        sta     attr
        puls    d
        std     col
        lda     ncols
        cmpa    #40
        beq     copy_jis_done
        inc     copy_step
copy_jis_done
        rts
copy_ank
        lbsr    text_block_address
        ldd     ,x
        std     copy_saved
        ldd     ct_pos
        pshs    d
        adda    copy_delta
        addb    copy_delta+1
        std     ct_pos
        sta     kcol
        stb     krow
        lda     ct_pair
        bita    #1
        beq     copy_ank_dest
        lbsr    erase_one
copy_ank_dest
        lbsr    text_block_address
        ldd     copy_saved
        pshs    a
        lda     ct_pair
        bita    #2
        beq     copy_ank_char
        stb     1,x
copy_ank_char
        bita    #1
        puls    a
        beq     copy_ank_done
        sta     ,x
copy_ank_done
        puls    d
        std     ct_pos
        rts

* 21h stock D0AD: page bits 3..4 to AFE3, plane mask in bits 0..2.
* Keep the software selection independently of transient glyph writes.
* 15h line: color/mode at +3/+4, two big-endian (x,y) pairs
* at +5..+12, shape at +13. 16h: same header, count at +5
* then vertices. 17h: count at +3, records x,y,color,mode.
* Independent Bresenham implementation; shared RAM drawing kernel.
* ED91: rectangle +3..10, count +11 (<=8), old/new color
* pairs +12 onward. Identity entries for colors not listed; last
* duplicate wins. Read all selected bits before changing a pixel.
cmd_change_color
        lda     mail+11
        lbeq    done
        cmpa    #8
        lbhi    gfx_bad
        sta     blk_count
        ldx     #change_table_buf
        clra
change_identity
        sta     ,x+
        inca
        cmpa    #8
        blo     change_identity
        ldx     #mail+12
        ldy     #change_table_buf
change_table
        ldd     ,x++
        anda    #7
        andb    #7
        stb     a,y
        dec     blk_count
        bne     change_table
        ldx     #mail+3
        lbsr    gfx_read_start
        lbsr    gfx_read_end
        ldd     gx
        cmpd    gxend
        bls     change_x_ok
        ldx     gxend
        std     gxend
        stx     gx
change_x_ok
        ldd     gy
        cmpd    gyend
        bls     change_y_ok
        ldx     gyend
        std     gyend
        stx     gy
change_y_ok
        ldd     gx
        std     gfirstx
        clr     gmode
change_row
        ldd     gfirstx
        std     gx
change_pixel
        lbsr    gfx_address
        clrb
        lda     activegfx
        bita    #1
        beq     change_plane1
        lda     #$38
        sta     $afe1
        lda     ,x
        bita    gmask
        beq     change_plane1
        orb     #1
change_plane1
        lda     activegfx
        bita    #2
        beq     change_plane2
        lda     #$78
        sta     $afe1
        lda     ,x
        bita    gmask
        beq     change_plane2
        orb     #2
change_plane2
        lda     activegfx
        bita    #4
        beq     change_replace
        lda     #$b8
        sta     $afe1
        lda     ,x
        bita    gmask
        beq     change_replace
        orb     #4
change_replace
        ldx     #change_table_buf
        lda     b,x
        pshs    b
        cmpa    ,s+
        beq     change_next
        sta     gcolor
        lbsr    gfx_pixel
change_next
        ldd     gx
        cmpd    gxend
        beq     change_next_row
        addd    #1
        std     gx
        bra    change_pixel
change_next_row
        ldd     gy
        cmpd    gyend
        lbeq    done
        addd    #1
        std     gy
        bra    change_row

* E998: source page/planes +3, byte offset +4, width in bytes +6,
* height in rasters +8, destination page/planes +10, byte offset +11.
* Clip width and height to both screen edges. A single selected
* source plane can be broadcast to the requested destination planes.
cmd_copy_graphics
        ldd     mail+6
        lbeq    done
        cmpd    #80
        bls     copy_gfx_width
        ldb     #80
copy_gfx_width
        stb     blk_width
        ldd     mail+8
        lbeq    done
        std     blk_rows
        ldd     mail+4
        lbsr    copy_gfx_clip
        ldd     mail+11
        lbsr    copy_gfx_clip
        ldd     blk_rows
        subd    #1
        tfr     d,x
        ldd     #0
        cmpx    #0
        beq     copy_gfx_span
copy_gfx_span_loop
        addd    #80
        leax    -1,x
        bne     copy_gfx_span_loop
copy_gfx_span
        std     gyend
        lda     mail+3
        anda    #7
        lbeq    done
        sta     blk_mask
        clr     blk_op
        tfr     a,b
        decb
        bitb    blk_mask
        bne     copy_gfx_controls
        lda     mail+10
        anda    #7
        lbeq    done
        sta     blk_op
copy_gfx_controls
        lda     $afe1
        sta     extsave
        lda     $afe3
        sta     extsave+1
        ldd     $afe8
        std     extsave+2
        ldd     mail+4
        std     blk_base
        ldd     mail+11
        std     blk_addr
        ldd     #80
        std     gsy
        lda     mail+3
        eora    mail+10
        bita    #$18
        bne     copy_gfx_begin
        ldd     blk_addr
        cmpd    blk_base
        bls     copy_gfx_begin
        addd    gyend
        std     blk_addr
        ldd     blk_base
        addd    gyend
        std     blk_base
        ldd     #-80
        std     gsy
copy_gfx_begin
        lda     #1
        sta     blk_plane
        lda     #$38
        sta     blk_select
copy_gfx_plane
        lda     blk_mask
        bita    blk_plane
        beq     copy_gfx_next_plane
        lda     mail+3
        anda    #$18
        sta     $afe3
        lbsr    gfx_origin_index
        ldd     ,x
        std     $afe8
        lda     blk_select
        sta     $afe1
        ldx     blk_base
        ldy     #copy_row_buf
        ldb     blk_width
copy_gfx_read
        lda     ,x+
        sta     ,y+
        decb
        bne     copy_gfx_read
        lda     mail+10
        anda    #$18
        sta     $afe3
        lbsr    gfx_origin_index
        ldd     ,x
        std     $afe8
        lda     blk_op
        bne     copy_gfx_write_control
        lda     blk_plane
copy_gfx_write_control
        ora     blk_select
        sta     $afe1
        ldx     blk_addr
        ldy     #copy_row_buf
        ldb     blk_width
copy_gfx_write
        lda     ,y+
        sta     ,x+
        decb
        bne     copy_gfx_write
copy_gfx_next_plane
        lsl     blk_plane
        lda     blk_select
        adda    #$40
        sta     blk_select
        lda     blk_plane
        cmpa    #8
        blo     copy_gfx_plane
        ldd     blk_rows
        subd    #1
        std     blk_rows
        beq     copy_gfx_done
        ldd     blk_base
        addd    gsy
        std     blk_base
        ldd     blk_addr
        addd    gsy
        std     blk_addr
        lbra    copy_gfx_begin
copy_gfx_done
        lbsr    ext_unmap
        lbra    done
* D=screen-relative offset. Reduce shared width/height to fit.
copy_gfx_clip
        pshs    d
        ldx     #200
        lda     displaygfx
        bita    #$40
        beq     copy_clip_low
        ldx     #400
copy_clip_low
        puls    d
copy_clip_row
        cmpd    #80
        blo     copy_clip_column
        subd    #80
        leax    -1,x
        bne     copy_clip_row
        leas    2,s
        lbra    gfx_bad
copy_clip_column
        cmpx    blk_rows
        bhs     copy_clip_width
        stx     blk_rows
copy_clip_width
        negb
        addb    #80
        cmpb    blk_width
        bhs     copy_clip_done
        stb     blk_width
copy_clip_done
        rts


* EE1D: low bytes of coordinate words +5..12 are text cells.
* +3 attribute, +4 character, +13 low two bits shape (0 line,
* 1 outline, 2 filled rectangle); bit2 writes the attribute and
* bit3 requests removal of console-owned Kanji.
cmd_character_line
* Coordinates are words; reject nonzero high bytes rather than alias.
        lda     mail+5
        ora     mail+7
        ora     mail+9
        ora     mail+11
        lbne    cooked_denied
        lda     mail+6
        cmpa    ncols
        lbhs    cooked_denied
        sta     ct_pos
        sta     ct_first
        lda     mail+8
        cmpa    nrows
        lbhs    cooked_denied
        sta     ct_pos+1
        sta     ct_first+1
        lda     mail+10
        cmpa    ncols
        lbhs    cooked_denied
        sta     ct_last
        lda     mail+12
        cmpa    nrows
        lbhs    cooked_denied
        sta     ct_last+1
        lda     mail+13
        anda    #3
        sta     gkind
        cmpa    #2
        lbhi    cooked_denied
        tsta
        bne     char_line_box
* Bresenham in text-cell coordinates. Signed error fits 16 bits.
        ldd     #1
        std     gsx
        std     gsy
        lda     ct_last
        suba    ct_first
        bpl     char_line_dx
        nega
        ldx     #-1
        stx     gsx
char_line_dx
        tfr     a,b
        clra
        std     gdx
        lda     ct_last+1
        suba    ct_first+1
        bpl     char_line_dy
        nega
        ldx     #-1
        stx     gsy
char_line_dy
        tfr     a,b
        clra
        std     gdy
        ldd     gdx
        subd    gdy
        std     gerr
char_line_loop
        lbsr    char_line_cell
        ldd     ct_pos
        cmpd    ct_last
        lbeq    done
        ldd     gerr
        lslb
        rola
        std     ge2
        ldd     #0
        subd    gdy
        cmpd    ge2
        bgt     char_line_step_y
        ldd     gerr
        subd    gdy
        std     gerr
        lda     ct_pos
        adda    gsx+1
        sta     ct_pos
char_line_step_y
        ldd     ge2
        cmpd    gdx
        bgt     char_line_loop
        ldd     gerr
        addd    gdx
        std     gerr
        lda     ct_pos+1
        adda    gsy+1
        sta     ct_pos+1
        bra     char_line_loop
char_line_box
        lda     ct_first
        cmpa    ct_last
        bls     char_box_x
        ldb     ct_last
        stb     ct_first
        sta     ct_last
char_box_x
        lda     ct_first+1
        cmpa    ct_last+1
        bls     char_box_y
        ldb     ct_last+1
        stb     ct_first+1
        sta     ct_last+1
char_box_y
        ldd     ct_first
        std     ct_pos
char_box_loop
        lda     gkind
        cmpa    #2
        beq     char_box_draw
        lda     ct_pos
        cmpa    ct_first
        beq     char_box_draw
        cmpa    ct_last
        beq     char_box_draw
        lda     ct_pos+1
        cmpa    ct_first+1
        beq     char_box_draw
        cmpa    ct_last+1
        bne     char_box_next
char_box_draw
        bsr     char_line_cell
char_box_next
        lda     ct_pos
        cmpa    ct_last
        beq     char_box_nextrow
        inc     ct_pos
        bra     char_box_loop
char_box_nextrow
        lda     ct_pos+1
        cmpa    ct_last+1
        lbeq    done
        inc     ct_pos+1
        lda     ct_first
        sta     ct_pos
        bra     char_box_loop
char_line_cell
        ldd     ct_pos
        sta     kcol
        stb     krow
        lbsr    erase_one
char_line_store
        lbsr    text_block_address
        lda     mail+4
        sta     ,x
        lda     mail+13
        bita    #4
        beq     char_line_return
        lda     1,x
        anda    #$c0
        ldb     mail+3
        andb    #$3f
        pshs    b
        ora     ,s+
        sta     1,x
char_line_return
        rts

* B003 -> BD1F: color +3, coordinate count +4 (1..10),
* initial X/Y +5/+7. Return +3=0 and BE coordinate pairs +4.
* Arrow movement uses digit-selected step 1..10; shifted arrows
* move 20 pixels. CR accepts; Ctrl-C cancels. XOR marker removed
* before each movement or exit. Movement wraps at screen edges.
* Keep coordinates separate from
* gfx_line/pixel scratch. 200-line clipping follows active mode.
cmd_graphics_cursor
        tst     keyalloc
        lbne    cooked_denied
        lda     conflags
        bita    #$10
        lbne    cooked_denied
        lda     mail+4
        lbeq     cursor_gfx_bad
        cmpa    #10
        lbhi     cursor_gfx_bad
        sta     blk_count
        lda     mail+3
        anda    #7
        sta     ct_attr
        ldd     mail+5
        std     gfirstx
        ldd     mail+7
        std     gfirsty
        ldx     #gfirstx
        lbsr    gfx_clamp
        ldd     #1
        std     copy_delta
        ldx     #mail+4
        stx     blk_ptr
        lbsr    cursor_gfx_marker
cursor_gfx_wait
        lbsr    service_blocked_events
        lbsr    cooked_dequeue
        tsta
        bne     cursor_gfx_wait
        cmpb    #$0d
        lbeq     cursor_gfx_accept
        cmpb    #3
        lbeq     cursor_gfx_cancel
        cmpb    #'0
        blo     cursor_gfx_direction
        cmpb    #'9
        bhi     cursor_gfx_direction
        subb    #'0
        bne     cursor_gfx_step
        ldb     #10
cursor_gfx_step
        clra
        std     copy_delta
        bra     cursor_gfx_wait
cursor_gfx_direction
* Stock BE1F..BE68: shifted arrows use 0014h instead of the
* digit-selected step. Keep the selected step for the next key.
        ldx     #20
        cmpb    #$1c
        blo     cursor_gfx_delta
        ldx     copy_delta
cursor_gfx_delta
        stx     blk_addr
        cmpb    #$1c
        beq     cursor_gfx_right
        cmpb    #$1d
        beq     cursor_gfx_left
        cmpb    #$1e
        beq     cursor_gfx_up
        cmpb    #$1f
        beq     cursor_gfx_down
        cmpb    #6
        beq     cursor_gfx_right
        cmpb    #2
        beq     cursor_gfx_left
        cmpb    #$19
        beq     cursor_gfx_up
        cmpb    #$1a
        beq     cursor_gfx_down
        bra     cursor_gfx_wait
cursor_gfx_right
        bsr    cursor_gfx_marker
        ldd     gfirstx
        addd    blk_addr
        cmpd    #639
        bls     cursor_gfx_store_x
        ldd     #0
        bra     cursor_gfx_store_x
cursor_gfx_left
        bsr    cursor_gfx_marker
        ldd     gfirstx
        subd    blk_addr
        bpl     cursor_gfx_store_x
        ldd     #639
cursor_gfx_store_x
        std     gfirstx
        bra     cursor_gfx_move
cursor_gfx_up
        bsr    cursor_gfx_marker
        ldd     gfirsty
        subd    blk_addr
        bpl     cursor_gfx_store_y
        lda     displaygfx
        bita    #$40
        beq     cursor_gfx_up_low
        ldd     #399
        bra     cursor_gfx_store_y
cursor_gfx_up_low
        ldd     #199
        bra     cursor_gfx_store_y
cursor_gfx_down
        bsr    cursor_gfx_marker
        lda     displaygfx
        bita    #$40
        bne     cursor_gfx_down_high
        ldd     gfirsty
        addd    blk_addr
        cmpd    #199
        bra     cursor_gfx_down_check
cursor_gfx_down_high
        ldd     gfirsty
        addd    blk_addr
        cmpd    #399
cursor_gfx_down_check
        bls     cursor_gfx_store_y
        ldd     #0
cursor_gfx_store_y
        std     gfirsty
cursor_gfx_move
        bsr    cursor_gfx_marker
        lbra    cursor_gfx_wait
cursor_gfx_accept
        bsr    cursor_gfx_marker
        ldx     blk_ptr
        ldd     gfirstx
        std     ,x++
        ldd     gfirsty
        std     ,x++
        stx     blk_ptr
        dec     blk_count
        beq     cursor_gfx_finish
        bsr    cursor_gfx_marker
        lbra    cursor_gfx_wait
cursor_gfx_cancel
        bsr    cursor_gfx_marker
cursor_gfx_bad
        lbra    cooked_denied
cursor_gfx_finish
        clr     mail+3
        lbra    done
* Stock BE6F..BEBB draws two inclusive XOR lines via FFCA.
* The intersection is toggled twice, leaving the center unchanged.
* Pixel primitive clips negative/out-of-screen coordinates.
cursor_gfx_marker
        lda     ct_attr
        sta     gcolor
        lda     #4
        sta     gmode
        ldd     gfirsty
        std     gy
        ldd     gfirstx
        subd    #8
        std     gx
        lda     #17
        sta     gn
cursor_gfx_h
        lbsr    gfx_pixel
        ldd     gx
        addd    #1
        std     gx
        dec     gn
        bne     cursor_gfx_h
        ldd     gfirstx
        std     gx
        ldd     gfirsty
        subd    #4
        std     gy
        lda     #9
        sta     gn
cursor_gfx_v
        lbsr    gfx_pixel
        ldd     gy
        addd    #1
        std     gy
        dec     gn
        bne     cursor_gfx_v
        rts

cmd_linegfx
        clr     gline2
        bra     line_cmd_common
cmd_line2gfx
        lda     #1
        sta     gline2
line_cmd_common
        clr     gstyled
        ldd     mail+3
        cmpb    #5
        lbhs    gfx_bad
        lbsr    gfx_set_mode
        ldx     #mail+5
        lbsr    gfx_read_start
        lbsr    gfx_read_end
        lda     mail+13
        sta     gkind
        lbeq    gfx_single_line
        cmpa    #2
        bls     gfx_box_normalize
* Stock EF12: shape 3 is patterned line; >=4 selects patterned
* outline. F1ED rotates a one-hot mask from 8000h, testing +14/+15.
        ldd     mail+14
        std     gpattern
        inc     gstyled
        lda     gkind
        cmpa    #3
        lbeq    gfx_single_line
        lda     #1
        sta     gkind
gfx_box_normalize
* Normalize rectangle coordinates. Filled and outline variants
* share the pixel operation and preserve inactive planes.
        ldd     gx
        cmpd    gxend
        bls     gfx_box_y
        ldd     gxend
        ldx     gx
        std     gx
        stx     gxend
gfx_box_y
        ldd     gy
        cmpd    gyend
        bls     gfx_box_begin
        ldd     gyend
        ldx     gy
        std     gy
        stx     gyend
gfx_box_begin
        tst     gstyled
        bne     gfx_box_slow
        lbsr    gfx_fast_box
        lbra    done
gfx_box_slow
* Stock EE99..EF0E: left down, bottom right, right up, top left.
* Carry the pattern across edges; draw each corner only once.
        ldd     gx
        std     gfirstx
        ldd     gy
        std     gfirsty
gfx_box_left
        lbsr    gfx_line_pixel
        ldd     gy
        cmpd    gyend
        beq     gfx_box_bottom
        addd    #1
        std     gy
        bra     gfx_box_left
gfx_box_bottom
        ldd     gx
        cmpd    gxend
        lbeq    done
        addd    #1
        std     gx
        lbsr    gfx_line_pixel
        ldd     gx
        cmpd    gxend
        bne     gfx_box_bottom
gfx_box_right
        ldd     gy
        cmpd    gfirsty
        beq     gfx_box_top
        subd    #1
        std     gy
        lbsr    gfx_line_pixel
        bra     gfx_box_right
gfx_box_top
        ldd     gfirsty
        cmpd    gyend
        lbeq    done
        ldd     gx
        subd    #1
        cmpd    gfirstx
        lbls    done
        std     gx
        lbsr    gfx_line_pixel
        bra     gfx_box_top
gfx_single_line
        clr     gskip
        lbsr    gfx_line
        lbra    done
cmd_connectgfx
        clr     gline2
        clr     gstyled
        ldd     mail+3
        cmpb    #5
        bhs    gfx_bad
        bsr    gfx_set_mode
        lda     mail+5
        cmpa    #2
        blo    gfx_bad
        cmpa    #30
        bhi    gfx_bad
        deca
        sta     gn
        clr     gskip
        ldx     #mail+6
        bsr    gfx_read_start
gfx_connect_loop
        bsr    gfx_read_end
        pshs    x
        lbsr    gfx_line
        puls    x
        inc     gskip
        dec     gn
        bne     gfx_connect_loop
        lbra    done
cmd_pointgfx
        lda     mail+3
        cmpa    #20
        bhi     gfx_bad
        tsta
        lbeq    done
        sta     gn
        ldx     #mail+4
gfx_point_loop
        bsr     gfx_read_start
        ldd     ,x++
        cmpb    #5
        bhs     gfx_bad
        bsr     gfx_set_mode
        pshs    x
        lbsr    gfx_pixel
        puls    x
        dec     gn
        bne     gfx_point_loop
        lbra    done
gfx_bad
        lda     #$41
        sta     mail
        lbra    done
gfx_set_mode
* Stock ECF1: mode 1 selects saved erase color (DP+7C), not
* the requested color. Normalize to replace before all kernels.
        cmpb    #1
        bne     gfx_mode_color
        lda     erasemask
        clrb
gfx_mode_color
        anda    #7
        sta     gcolor
        stb     gmode
        rts
gfx_read_start
        ldd     ,x++
        std     gx
        ldd     ,x++
        std     gy
        rts
gfx_read_end
        ldd     ,x++
        std     gxend
        ldd     ,x++
        std     gyend
* Clamp endpoints to the visible rectangle for the initial subset.
        pshs    x
        ldx     #gx
        bsr     gfx_clamp
        ldx     #gxend
        bsr     gfx_clamp
        puls    x,pc
gfx_clamp
        ldd     ,x
        bpl     gfx_clamp_x_positive
        ldd     #0
        std     ,x
gfx_clamp_x_positive
        cmpd    #639
        bls     gfx_clamp_y
        ldd     #639
        std     ,x
gfx_clamp_y
        ldd     2,x
        bpl     gfx_clamp_y_positive
        ldd     #0
        std     2,x
gfx_clamp_y_positive
        lda     displaygfx
        bita    #$40
        beq     gfx_clamp_low
        ldd     #399
        bra     gfx_clamp_test
gfx_clamp_low
        ldd     #199
gfx_clamp_test
        cmpd    2,x
        bhs     gfx_clamp_done
        std     2,x
gfx_clamp_done
        rts

* Bresenham, signed 16-bit differences (max magnitude 639).
gfx_line
        tst     gstyled
        beq     gfx_line_solid
        tst     gskip
        bne     gfx_line_general
        ldd     gy
        cmpd    gyend
        lbeq    styled_horizontal
        ldd     gx
        cmpd    gxend
        lbeq    styled_vertical
        bra     gfx_line_general
gfx_line_solid
        ldd     gy
        cmpd    gyend
        lbeq    gfx_fast_horizontal
        ldd     gx
        cmpd    gxend
        lbeq    gfx_fast_vertical
gfx_line_general
        ldd     #1
        std     gsx
        ldd     #80
        std     lineydelta
        ldd     gxend
        subd    gx
        bpl     line_dx_pos
        coma
        comb
        addd    #1
        ldx     #-1
        stx     gsx
line_dx_pos
        std     gdx
        ldd     gyend
        subd    gy
        bpl     line_dy_pos
        coma
        comb
        addd    #1
        ldx     #-80
        stx     lineydelta
line_dy_pos
        std     gdy
        ldd     gdx
        subd    gdy
        std     gerr
* Terminate by major-axis count, not repeated coordinate comparisons.
        ldd     gdx
        cmpd    gdy
        bhs     line_count
        ldd     gdy
line_count
        addd    #1
        std     linecount
        lbsr    gfx_address
        stx     lineaddr
        stx     linepending
        lda     gmask
        sta     linebit
        clr     linebits
        lbsr    line_prepare_ops
        tst     gline2
        lbne    line2_init
        tst     gskip
        bne     line_advance
line_plot
        tst     gstyled
        beq     line_collect
        ldd     gpattern
        ifdef   NATIVE6309
        lsld
        else
        lslb
        rola
        endc
        bcc     line_gap
        orb     #1
        std     gpattern
        bra     line_collect
line_gap
        std     gpattern
        bra     line_advance
line_collect
* Accumulate all points belonging to a physical byte. Monotonic
* X/Y motion means no point repeats within one segment.
        lda     linebit
        ora     linebits
        sta     linebits
line_advance
        ldd     linecount
        subd    #1
        std     linecount
        beq    line_finish
* Keep exactly the original Bresenham tie rules.
        ldd     gerr
        ifdef   NATIVE6309
        lsld
        else
        lslb
        rola
        endc
        std     ge2
        ifdef   NATIVE6309
        ldd     gdy
        negd
        else
        ldd     #0
        subd    gdy
        endc
        cmpd    ge2
        bgt     line_step_y
        ldd     gerr
        subd    gdy
        std     gerr
        tst     gsx
        bmi     line_left
        lsr     linebit
        bcc     line_step_y
        lda     #$80
        sta     linebit
        ldx     lineaddr
        leax    1,x
        stx     lineaddr
        bra     line_step_y
line_left
        lsl     linebit
        bcc     line_step_y
        inc     linebit
        ldx     lineaddr
        leax    -1,x
        stx     lineaddr
line_step_y
        ldd     ge2
        cmpd    gdx
        bgt     line_check_byte
        ldd     gerr
        addd    gdx
        std     gerr
        ldd     lineaddr
        addd    lineydelta
        std     lineaddr
line_check_byte
        ldx     lineaddr
        cmpx    linepending
        lbeq     line_plot
        lbsr    line_flush
        ldx     lineaddr
        stx     linepending
        lbra    line_plot
line_finish
        lbsr    line_flush
        lbra    fast_line_return

* 36h stock EE59 sets C7, forcing EFD7 rather than F16B.
* Inclusive column/row lengths, with every intermediate Y step
* drawn before advancing X. F-BASIC CIRCLE ...,F uses radial
* segments of this kind (8C19..8C3A). Ordinary Bresenham leaves
* holes between adjacent rays; preserve the stock coverage.
line2_init
        ldd     gdx
        addd    #1
        std     gdx
        std     linecount
        ldd     gdy
        addd    #1
        std     gdy
        ldd     #0
        std     gerr
line2_column
        bsr    line2_collect
        ldd     gerr
        addd    gdy
        std     gerr
line2_y_test
        subd    gdx
        blo     line2_next_x
        std     gerr
        beq     line2_equal
        bsr    line2_step_y
        bsr    line2_collect
        ldd     gerr
        bra     line2_y_test
line2_equal
        ldd     linecount
        cmpd    #1
        beq    line_finish
        bsr    line2_step_y
line2_next_x
        ldd     linecount
        subd    #1
        std     linecount
        beq    line_finish
        tst     gsx
        bmi     line2_left
        lsr     linebit
        bcc     line2_column
        lda     #$80
        sta     linebit
        ldx     lineaddr
        leax    1,x
        stx     lineaddr
        bra     line2_column
line2_left
        lsl     linebit
        bcc     line2_column
        inc     linebit
        ldx     lineaddr
        leax    -1,x
        stx     lineaddr
        bra     line2_column
line2_step_y
        ldd     lineaddr
        addd    lineydelta
        std     lineaddr
        rts
line2_collect
        ldx     lineaddr
        cmpx    linepending
        beq     line2_same
        lbsr    line_flush
        ldx     lineaddr
        stx     linepending
line2_same
        lda     linebit
        ora     linebits
        sta     linebits
        rts

* Patterned horizontal line: normalize to ascending physical byte
* addresses, but derive phase from the ORIGINAL start/direction.
* Generate two alternating byte masks once; 16-bit pattern repeats
* every two VRAM bytes. Apply endpoint masks only at the two edges.
* No Bresenham or per-pixel loop over the actual line length.
styled_horizontal
        ldd     gpattern
        lbeq    fast_line_return
        ldd     gx
        ldx     gxend
        cmpd    gxend
        bls     styled_h_order
        exg     d,x
styled_h_order
        std     fastleft
        stx     fastright
* Compute bit index for the physical byte containing fastleft.
* X increases through the two mask bytes even for reverse lines.
        ldd     gx
        cmpd    gxend
        bhi     styled_h_reverse
        ldd     fastleft
        andb    #$f8
        subd    gx
        bra     styled_h_phase
styled_h_reverse
        ldd     fastleft
        andb    #$f8
        pshs    d
        ldd     gx
        subd    ,s++
styled_h_phase
        andb    #15
        stb     linebit
        ldd     gpattern
        tst     linebit
        beq     styled_h_aligned
styled_h_rotate
        lslb
        rola
        adcb    #0
        dec     linebit
        bne     styled_h_rotate
styled_h_aligned
        sta     linebits     * temporary high byte; low saved separately
        stb     fastctl
* For forward lines the high/low bytes directly describe the
* two physical masks. Reverse lines use bit0 of the phase word
* after rotating left once, then rotate right for each pixel.
        ldd     gx
        cmpd    gxend
        bhi     styled_h_reverse_masks
        lda     linebits
        sta     fastplane
        lda     fastctl
        sta     fastsel
        bra     styled_h_edges
styled_h_reverse_masks
        lda     linebits
        ldb     fastctl
        lslb
        rola
        adcb    #0
        clr     fastplane
        clr     fastsel
        ldx     #16
styled_h_reverse_loop
        lsra
        rorb
        bcc     styled_h_reverse_zero
        ora     #$80
        orcc    #1
styled_h_reverse_zero
        rol     fastsel
        rol     fastplane
        leax    -1,x
        bne     styled_h_reverse_loop
styled_h_edges
* Store masks away from line_prepare_ops scratch.
        ldd     fastplane
        std     gpattern
        ldd     fastleft
        andb    #7
        ldx     #block_masks
        lda     b,x
        coma
        sta     fastlm
        ldd     fastright
        andb    #7
        incb
        lda     b,x
        sta     fastrm
        ldd     fastright
        lsra
        rorb
        lsra
        rorb
        lsra
        rorb
        pshs    d
        ldd     fastleft
        lsra
        rorb
        lsra
        rorb
        lsra
        rorb
        std     fastaddr
        puls    d
        subd    fastaddr
        incb
        stb     fastwidth
        ldd     fastleft
        std     gx
        lbsr    gfx_address
        stx     linepending
* Prepare one row of masks once, including both partial edges.
        ldx     #span_masks
        ldd     gpattern
        ldy     #span_masks
        ldb     fastwidth
        lsrb
        beq     styled_h_mask_tail
styled_h_mask_pairs
        lda     gpattern
        sta     ,x+
        lda     gpattern+1
        sta     ,x+
        decb
        bne     styled_h_mask_pairs
styled_h_mask_tail
        lda     fastwidth
        bita    #1
        beq     styled_h_mask_edges
        lda     gpattern
        sta     ,x+
styled_h_mask_edges
        lda     ,y
        anda    fastlm
        sta     ,y
        lda     -1,x
        anda    fastrm
        sta     -1,x
* Keep RAM-3 cache semantics, including tests/diagnostics of emitted
* kernel; plane-major paths reuse the same operation decision table.
        lbsr    line_prepare_ops
        clr     fastop       * 0=horizontal, 1=vertical
        bsr    styled_planes
        lbra    fast_line_return

* Patterned vertical line: constant physical bit and +/-80 stride.
* Rotate one 16-bit word per raster, no coordinate/error calculations.
styled_vertical
        ldd     gpattern
        lbeq    fast_line_return
        ldd     #80
        std     lineydelta
        ldd     gyend
        subd    gy
        bpl     styled_v_count
        coma
        comb
        addd    #1
        ldx     #-80
        stx     lineydelta
styled_v_count
        addd    #1
        std     linecount
        lbsr    gfx_address
        stx     linepending
        lda     gmask
        sta     linebit
        lbsr    line_prepare_ops
        lda     #1
        sta     fastop
        bsr     styled_planes
        lbra    fast_line_return

* Use the generated kernel as a compact plane/operation descriptor.
* Each fragment begins LDA #control; STA AFE1; TFR B,A.
* Byte 7 is ORA/COMA/EORA. Clear fragment is 12 bytes, others 11.
* AFE1 is set ONCE per plane. ROM loops below select the operation
* once, not per byte. No generated code modification here.
styled_planes
        ldu     #draw_ram
styled_plane_next
        lda     ,u
        cmpa    #$39
        lbeq    styled_planes_done
        lda     1,u
        sta     $afe1
        lda     7,u
        cmpa    #$43
        bne     styled_plane_short
        leau    12,u
        bra     styled_plane_dispatch
styled_plane_short
        leau    11,u
styled_plane_dispatch
        pshs    u
        tst     fastop
        lbne    styled_plane_vertical
        ldx     linepending
        ldy     #span_masks
        ldb     fastwidth
        cmpa    #$43
        beq     styled_h_clear
        cmpa    #$a8
        beq    styled_h_xor
* 8-bit periodic masks are especially common (8888, AAAA).
* For the full middle region use a constant operand instead of
* reading the mask buffer. Edge handling remains in the buffer.
        ldd     gpattern
        cmpa    gpattern+1
        beq    styled_h_set_repeat
        ldb     fastwidth
styled_h_set_loop
        lda     ,x
        ora     ,y+
        sta     ,x+
        decb
        bne     styled_h_set_loop
        lbra    styled_plane_done
styled_h_clear
        ldd     gpattern
        cmpa    gpattern+1
        beq    styled_h_clear_repeat
        ldb     fastwidth
styled_h_clear_loop
        lda     ,y+
        coma
        anda    ,x
        sta     ,x+
        decb
        bne     styled_h_clear_loop
        lbra    styled_plane_done
styled_h_xor
        ldd     gpattern
        cmpa    gpattern+1
        beq    styled_h_xor_repeat
        ldb     fastwidth
styled_h_xor_loop
        lda     ,x
        eora    ,y+
        sta     ,x+
        decb
        bne     styled_h_xor_loop
        lbra    styled_plane_done

* Equal pattern bytes: exact edge masks, repeated middle operand.
* Native uses D/W word logic; 6809 uses a constant B mask.
styled_h_set_repeat
        lda     ,y+
        ora     ,x
        sta     ,x+
        lda     fastwidth
        deca
        lbeq    styled_plane_done
        deca
        sta     fastn
        beq    styled_h_set_last
        ldb     gpattern
styled_h_set_middle
        tfr     b,a
        ora     ,x
        sta     ,x+
        leay    1,y
        dec     fastn
        bne     styled_h_set_middle
styled_h_set_last
        lda     ,y
        ora     ,x
        sta     ,x
        lbra    styled_plane_done
styled_h_clear_repeat
        lda     ,y+
        coma
        anda     ,x
        sta     ,x+
        lda     fastwidth
        deca
        lbeq    styled_plane_done
        deca
        sta     fastn
        beq    styled_h_clear_last
        ldb     gpattern
        comb
styled_h_clear_middle
        tfr     b,a
        anda     ,x
        sta     ,x+
        leay    1,y
        dec     fastn
        bne     styled_h_clear_middle
styled_h_clear_last
        lda     ,y
        coma
        anda     ,x
        sta     ,x
        lbra    styled_plane_done
styled_h_xor_repeat
        lda     ,y+
        eora     ,x
        sta     ,x+
        lda     fastwidth
        deca
        lbeq    styled_plane_done
        deca
        sta     fastn
        beq    styled_h_xor_last
        ldb     gpattern
styled_h_xor_middle
        tfr     b,a
        eora     ,x
        sta     ,x+
        leay    1,y
        dec     fastn
        bne     styled_h_xor_middle
styled_h_xor_last
        lda     ,y
        eora     ,x
        sta     ,x
        lbra    styled_plane_done

styled_plane_vertical
        sta     fastctl
        ldx     linepending
        ldy     linecount
        ldd     gpattern
        std     fastaddr
* Select a fixed operation once. Keep the original phase for each plane.
        lda     fastctl
        cmpa    #$43
        beq     styled_v_clear_loop
        cmpa    #$a8
        beq    styled_v_xor_loop
styled_v_set_loop
        ldd     fastaddr
        lslb
        rola
        bcc     styled_v_set_gap
        orb     #1
        std     fastaddr
        lda     linebit
        ora     ,x
        sta     ,x
        bra     styled_v_set_step
styled_v_set_gap
        std     fastaddr
styled_v_set_step
        leay    -1,y
        beq     styled_plane_done
        ldd     lineydelta
        leax    d,x
        bra     styled_v_set_loop
styled_v_clear_loop
        ldd     fastaddr
        lslb
        rola
        bcc     styled_v_clear_gap
        orb     #1
        std     fastaddr
        lda     linebit
        coma
        anda     ,x
        sta     ,x
        bra     styled_v_clear_step
styled_v_clear_gap
        std     fastaddr
styled_v_clear_step
        leay    -1,y
        beq     styled_plane_done
        ldd     lineydelta
        leax    d,x
        bra     styled_v_clear_loop
styled_v_xor_loop
        ldd     fastaddr
        lslb
        rola
        bcc     styled_v_xor_gap
        orb     #1
        std     fastaddr
        lda     linebit
        eora     ,x
        sta     ,x
        bra     styled_v_xor_step
styled_v_xor_gap
        std     fastaddr
styled_v_xor_step
        leay    -1,y
        beq     styled_plane_done
        ldd     lineydelta
        leax    d,x
        bra     styled_v_xor_loop
styled_plane_done
        puls    u
        lbra    styled_plane_next
styled_planes_done
        rts

* Compile the needed plane operations into ordinary 6809 code.
* Cache by active mask, color and mode; AFE3/page and origin are
* deliberately not embedded. Foreground only; interrupt handlers
* neither execute nor modify draw_ram. X=VRAM byte, B=affected mask
* on entry to kernel; A and CC scratch, X/B/Y/U preserved.
line_prepare_ops
        lda     activegfx
        anda    #7
        tst     line_cache_valid
        beq     line_compile
        cmpa    line_cache_mask
        bne     line_compile
        lda     gcolor
        cmpa    line_cache_color
        bne     line_compile
        lda     gmode
        cmpa    line_cache_mode
        bne     line_compile
        rts
line_compile
        pshs    y
        clr     line_cache_valid
        lda     activegfx
        anda    #7
        sta     line_cache_mask
        lda     gcolor
        sta     line_cache_color
        lda     gmode
        sta     line_cache_mode
        ldu     #draw_ram
        lda     #1
        sta     fastplane
        lda     #$38
        sta     fastsel
line_prepare_loop
        lda     activegfx
        bita    fastplane
        beq    line_prepare_next
        lda     gcolor
        bita    fastplane
        beq    line_prepare_zero
        lda     gmode
        cmpa    #3
        beq    line_prepare_next
        ldb     #0
        cmpa    #4
        bne    line_prepare_store
        ldb     #2
        bra    line_prepare_store
line_prepare_zero
        lda     gmode
        cmpa    #2
        beq    line_prepare_next
        cmpa    #4
        beq    line_prepare_next
        ldb     #1
line_prepare_store
* Emit LDA #control / STA >AFE1 (five bytes). The three
* operation bodies are assembled ROM templates, copied as-is:
* no PC-relative operands, calls or CPU-specific instructions.
        lda     fastsel
        ora     fastplane
        pshs    b
        tfr     a,b
        lda     #$86
        std     ,u++
        ldd     #$b7af
        std     ,u++
        lda     #$e1
        sta     ,u+
        puls    b
        tstb
        beq     line_compile_set
        cmpb    #2
        beq     line_compile_xor
        ldy     #draw_clear_template
        ldb     #draw_clear_end-draw_clear_template
        bra     line_compile_copy
line_compile_set
        ldy     #draw_set_template
        ldb     #draw_set_end-draw_set_template
        bra     line_compile_copy
line_compile_xor
        ldy     #draw_xor_template
        ldb     #draw_xor_end-draw_xor_template
line_compile_copy
        lda     ,y+
        sta     ,u+
        decb
        bne     line_compile_copy
line_prepare_next
        lsl     fastplane
        lda     fastsel
        adda    #$40
        sta     fastsel
        cmpa    #$f8
        blo    line_prepare_loop
        lda     #$39
        sta     ,u
        inc     line_cache_valid
        puls    y,pc

draw_set_template
        tfr     b,a
        ora     ,x
        sta     ,x
draw_set_end
draw_clear_template
        tfr     b,a
        coma
        anda    ,x
        sta     ,x
draw_clear_end
draw_xor_template
        tfr     b,a
        eora    ,x
        sta     ,x
draw_xor_end

* Dispatch once per nonempty physical byte, with no plane loop
* or runtime operation selection. Zero gaps leave VRAM unchanged.
line_flush
        ldb     linebits
        beq     line_flush_done
        ldx     linepending
        jsr     draw_ram
        clr     linebits
line_flush_done
        rts

* Solid axis-aligned paths. Endpoint clipping has already occurred.
* CONNECT's shared first vertex is excluded even on reversed lines.
* Always leave gx/gy at the original end, as the general line does.
gfx_fast_horizontal
        ldd     gx
        ldx     gxend
        tst     gskip
        beq     fast_h_order
        cmpd    gxend
        beq     fast_line_return
        blo     fast_h_skip_up
        subd    #1
        bra     fast_h_order
fast_h_skip_up
        addd    #1
fast_h_order
        cmpd    gxend
        bls     fast_h_store
        exg     d,x
fast_h_store
        std     fastleft
        stx     fastright
        ldd     gy
        std     fasttop
        std     fastbottom
        lbsr    fast_rectangle
        bra     fast_line_return
gfx_fast_vertical
        ldd     gy
        ldx     gyend
        tst     gskip
        beq     fast_v_order
        cmpd    gyend
        beq     fast_line_return
        blo     fast_v_skip_up
        subd    #1
        bra     fast_v_order
fast_v_skip_up
        addd    #1
fast_v_order
        cmpd    gyend
        bls     fast_v_store
        exg     d,x
fast_v_store
        std     fasttop
        stx     fastbottom
        ldd     gx
        std     fastleft
        std     fastright
        bsr    fast_rectangle
fast_line_return
        ldd     gxend
        std     gx
        ldd     gyend
        std     gy
        rts

* Solid rectangle. Outline uses disjoint spans, so XOR corners
* are touched exactly once (including one-row/one-column boxes).
gfx_fast_box
        ldd     gx
        std     fastleft
        std     gfirstx
        ldd     gxend
        std     fastright
        ldd     gy
        std     fasttop
        std     gfirsty
        ldd     gyend
        std     fastbottom
        lda     gkind
        cmpa    #2
        beq    fast_rectangle
        ldd     gx
        cmpd    gxend
        beq    fast_rectangle
        ldd     gy
        cmpd    gyend
        beq    fast_rectangle
        std     fastbottom
        bsr    fast_rectangle
        ldd     gyend
        std     fasttop
        std     fastbottom
        bsr     fast_rectangle
        ldd     gfirsty
        addd    #1
        std     fasttop
        ldd     gyend
        subd    #1
        std     fastbottom
        cmpd    fasttop
        blo     fast_box_done
        ldd     gfirstx
        std     fastleft
        std     fastright
        bsr     fast_rectangle
        ldd     gxend
        std     fastleft
        std     fastright
        bsr     fast_rectangle
fast_box_done
        rts

* Rectangle engine: calculate physical byte range and edge masks
* once. For replace (0/1) full bytes use hardware color/zero/hold
* in one write. Partial bytes and OR/AND/XOR use one selected
* plane at a time, preserving all bits outside the requested mask.
fast_rectangle
        lda     activegfx
        anda    #7
        lbeq    fast_rect_done
        sta     fastplanes
        ldd     fastleft
        std     gx
        andb    #7
        ldx     #block_masks
        lda     b,x
        coma
        sta     fastlm
        ldd     fastright
        andb    #7
        incb
        lda     b,x
        sta     fastrm
        ldd     fastright
        lsra
        rorb
        lsra
        rorb
        lsra
        rorb
        pshs    d
        ldd     fastleft
        lsra
        rorb
        lsra
        rorb
        lsra
        rorb
        std     fastaddr
        puls    d
        subd    fastaddr
        incb
        stb     fastwidth
        ldd     fasttop
        std     gy
        std     fastrow
        lbsr    gfx_address
        stx     fastaddr
* Precompute full-byte replace control: preserve inactive planes.
        lda     fastplanes
        coma
        anda    #7
        lsla
        lsla
        lsla
        sta     fastctl
        lda     gcolor
        anda    fastplanes
        ora     fastctl
        sta     fastctl
fast_rect_row
        ldx     fastaddr
        lda     fastwidth
        sta     fastn
        cmpa    #1
        bne     fast_rect_left
        lda     fastlm
        anda    fastrm
        bsr    fast_byte
        bra     fast_rect_nextrow
fast_rect_left
        lda     fastlm
        bsr    fast_byte
        leax    1,x
        dec     fastn
* Interior bytes: replace needs no VRAM read or plane loop.
        lda     gmode
        cmpa    #2
        bhs     fast_rect_middle
        lda     fastctl
        sta     $afe1
        lda     #$ff
fast_rect_bulk
        ldb     fastn
        cmpb    #1
        beq     fast_rect_last
        sta     ,x+
        dec     fastn
        bra     fast_rect_bulk
fast_rect_middle
        lda     fastn
        cmpa    #1
        beq     fast_rect_last
        lda     #$ff
        bsr     fast_byte
        leax    1,x
        dec     fastn
        bra     fast_rect_middle
fast_rect_last
        lda     fastrm
        bsr     fast_byte
fast_rect_nextrow
        ldd     fastrow
        cmpd    fastbottom
        beq     fast_rect_done
        addd    #1
        std     fastrow
        ldd     fastaddr
        addd    #80
        std     fastaddr
        bra    fast_rect_row
fast_rect_done
        rts

* A=affected bits, X=physical address (preserved).
fast_byte
        sta     fastmask
        cmpa    #$ff
        bne     fast_byte_planes
        lda     gmode
        cmpa    #2
        bhs     fast_byte_planes
        lda     fastctl
        sta     $afe1
        lda     #$ff
        sta     ,x
        rts
fast_byte_planes
        lda     #1
        sta     fastplane
        lda     #$38
        sta     fastsel
fast_byte_loop
        lda     fastplanes
        bita    fastplane
        beq     fast_byte_next
        lda     gcolor
        bita    fastplane
        beq     fast_byte_zero
        lda     gmode
        cmpa    #3
        beq     fast_byte_next
        cmpa    #4
        beq     fast_byte_xor
        lda     #1
        bra     fast_byte_op
fast_byte_zero
        lda     gmode
        cmpa    #2
        beq     fast_byte_next
        cmpa    #4
        beq     fast_byte_next
        clra
        bra     fast_byte_op
fast_byte_xor
        lda     #2
fast_byte_op
        sta     fastop
        lda     fastsel
        ora     fastplane
        sta     $afe1
        lda     fastop
        beq     fast_byte_clear
        cmpa    #2
        beq     fast_byte_toggle
        lda     ,x
        ora     fastmask
        bra     fast_byte_write
fast_byte_clear
        lda     fastmask
        coma
        anda    ,x
        bra     fast_byte_write
fast_byte_toggle
        lda     ,x
        eora    fastmask
fast_byte_write
        sta     ,x
fast_byte_next
        lsl     fastplane
        lda     fastsel
        adda    #$40
        sta     fastsel
        cmpa    #$f8
        blo     fast_byte_loop
        rts

* Pattern is MSB first and repeats every sixteen plotted points.
* Rotate even on a transparent point; never apply zero bits to VRAM.
gfx_line_pixel
        tst     gstyled
        beq     gfx_pixel
        ldd     gpattern
        lslb
        rola
        bcc     gfx_style_gap
        orb     #1
        std     gpattern
        bra     gfx_pixel
gfx_style_gap
        std     gpattern
        rts

* Pixel address = y*80 + x/8. AFE1 selects one read plane
* and enables only its write bit, preserving the other two.
* Keep AFE3 active page as configured by 21h.
gfx_pixel
        ldd     gx
        cmpd    #639
        lbhi    gfx_pixel_done
        ldd     gy
        cmpd    #399
        lbhi    gfx_pixel_done
        cmpd    #199
        bls     gfx_pixel_addr
        lda     displaygfx
        bita    #$40
        beq    gfx_pixel_done
gfx_pixel_addr
        bsr     gfx_address
        lda     #1
        sta     gplane
        clr     gselect
        bra     gfx_plane_loop
gfx_address
        ldd     gx
        andb    #7
        ldx     #tab_masks
        lda     b,x
        sta     gmask
        ifdef   NATIVE6309
        ldd     gy
        lsld
        lsld
        addd    gy
        lsld
        lsld
        lsld
        lsld
        tfr     d,w
        ldd     gx
        lsrd
        lsrd
        lsrd
        addr    w,d
        else
        ldd     gy
        lslb
        rola
        lslb
        rola
        addd    gy
        lslb
        rola
        lslb
        rola
        lslb
        rola
        lslb
        rola
        pshs    d
        ldd     gx
        lsra
        rorb
        lsra
        rorb
        lsra
        rorb
        addd    ,s++
        endc
        tfr     d,x
        rts
gfx_plane_loop
        lda     activegfx
        bita    gplane
        beq     gfx_plane_next
        lda     gselect
        ora     #$38
        ora     gplane
        sta     $afe1
        lda     gcolor
        bita    gplane
        beq     gfx_color_zero
        lda     gmode
        cmpa    #3
        beq     gfx_plane_next
        cmpa    #4
        beq     gfx_toggle
        lda     ,x
        ora     gmask
        bra     gfx_write
gfx_color_zero
        lda     gmode
        cmpa    #2
        beq     gfx_plane_next
        cmpa    #4
        beq     gfx_plane_next
        lda     gmask
        coma
        anda    ,x
        bra     gfx_write
gfx_toggle
        lda     ,x
        eora    gmask
gfx_write
        sta     ,x
gfx_plane_next
        lsl     gplane
        lda     gselect
        adda    #$40
        sta     gselect
        cmpa    #$c0
        bne     gfx_plane_loop
gfx_pixel_done
        rts

* 18h boundary fill. F9BA: x/y +3/+5, fill +7, count +8,
* boundary colors +9..+16. Bit 7 selects tile: fixed +17
* height 1..36, +18 onward three plane bytes per raster.
* Solid adds fill color to boundaries; tile uses only explicit
* boundaries and detects completed spans by exact pattern match.
cmd_paintgfx
        clr     painttile_len
        clr     paintmask
        clr     gmode
        ldx     #tab_masks
        lda     mail+7
        bmi     paint_tile_setup
        cmpa    #7
        lbhi    gfx_bad
        anda    activegfx
        anda    #7
        sta     gcolor
        lda     a,x
        sta     paintmask
        bra     paint_args
paint_tile_setup
        lda     mail+17
        lbeq    gfx_bad
        cmpa    #36
        lbhi    gfx_bad
        sta     painttile_len
paint_args
        ldb     activegfx
        bitb    #7
        lbeq    done
        ldb     mail+8
        cmpb    #8
        lbhi    gfx_bad
        ldu     #mail+9
paint_boundary
        tstb
        beq     paint_setup
        lda     ,u+
        cmpa    #7
        lbhi    gfx_bad
        anda    activegfx
        anda    #7
        lda     a,x
        ora     paintmask
        sta     paintmask
        decb
        bra     paint_boundary
paint_setup
* Precompute desired plane bytes for each boundary color.
* Match = NOT ((p0 XOR m0) OR (p1 XOR m1) OR (p2 XOR m2)).
        ldu     #paintpred
        clr     paintindex
paint_pred_next
        ldx     #tab_masks
        lda     paintindex
        lda     a,x
        bita    paintmask
        beq     paint_pred_skip
        ldb     paintindex
        clra
        lsrb
        bcc     paint_pred_p0
        coma
paint_pred_p0
        sta     ,u+
        clra
        lsrb
        bcc     paint_pred_p1
        coma
paint_pred_p1
        sta     ,u+
        clra
        lsrb
        bcc     paint_pred_p2
        coma
paint_pred_p2
        sta     ,u+
paint_pred_skip
        inc     paintindex
        lda     paintindex
        cmpa    #8
        blo     paint_pred_next
        stu     paintpredend
        ldd     #$ffff
        std     paintrowkey
        ldd     #199
        lda     displaygfx
        bita    #$40
        beq     paint_low
        ldd     #399
        bra     paint_height
paint_low
        ldd     #199
paint_height
        std     paintheight
        ldd     #$ffff
        std     paintcache
        ldd     mail+3
        std     gx
        ldd     mail+5
        std     gy
        lbsr    paint_open
        lbcs    done
* A binary hierarchy splits the 512-row logical screen at 256,
* 128/384, ..., odd rows. A pending bit identifies a crossing at
* that cut. One side was reached by a changed span; the other
* was found open. The directional union permits both visits if
* requests from both sides are pending.
* No horizontal clipping: original whole-span tile comparison stays
* intact. At most one cut per depth is live; 9*83 bytes total.
* Each header holds a nonempty-byte count, circular scan cursor,
* and union of requested directions (1=upper, 2=lower). Mixed
* directions visit both pixels; single-direction queues skip the
* already reached side. Clearing the last bit resets the union.
* Clear once;
* returning from a region leaves its bitmap empty for its sibling.
        ldx     #paintwork
paint_clear
        clr     ,x+
        cmpx    #paintlimit
        blo     paint_clear
        ldx     #paintwork
        ldd     #256
        ldy     #128
        lbsr    paint_region
        lbra    done

* D=cut row, X=bitmap, Y=distance to the next child cut.
* S frame holds these three words, independent of draw scratch.
paint_region
        pshs    d,x,y
        leau    ,s
        lbsr    paint_region_child
paint_region_next
        ldx     2,s
        tst     ,x
        lbeq    paint_region_done
        ldb     1,x
        leax    3,x
        leax    b,x
paint_region_scan
        lda     ,x
        bne     paint_region_bit
        leax    1,x
        incb
        cmpb    #80
        blo     paint_region_scan
        ldx     2,s
        leax    3,x
        clrb
        bra     paint_region_scan
paint_region_bit
        ldu     2,s
        stb     1,u
        clrb
paint_region_findbit
        lsla
        bcs     paint_region_found
        incb
        bra     paint_region_findbit
paint_region_found
        ldu     #tab_masks
        lda     b,u
        coma
        anda    ,x
        sta     ,x
        bne     paint_region_nonempty
        ldu     2,s
        dec     ,u
paint_region_nonempty
        pshs    b
        tfr     x,d
        subd    3,s
        subd    #3
        lslb
        rola
        lslb
        rola
        lslb
        rola
        addb    ,s+
        adca    #0
        std     gx
* Remove bit before descending: new crossings at the same cut
* can requeue it. For mixed directions both pixels are safe to
* visit: one is already reached and the other was found open.
* Closed/unchanged spans never generate requests.
        pshs    d
        ldu     4,s
        ldb     2,u
        tst     ,u
        bne     paint_region_direction
        clr     2,u
paint_region_direction
        pshs    b
        bitb    #1
        beq     paint_region_second
        ldd     3,s
        subd    #1
        std     gy
        lbsr    paint_pending_open
        bcs     paint_region_second
        leau    3,s
        lbsr    paint_region_child
paint_region_second
        puls    b
        bitb    #2
        beq     paint_region_skip
        puls    d
        std     gx
        ldd     ,s
        std     gy
        lbsr    paint_pending_open
        lbcs    paint_region_next
        leau    ,s
        lbsr    paint_region_child
        lbra    paint_region_next
paint_region_skip
        leas    2,s
        lbra    paint_region_next
paint_region_done
        clr     1,x
        clr     2,x
        puls    d,x,y,pc

* U points to parent frame. A zero child distance denotes a
* single row. Returning child has drained its bitmap.
paint_region_child
        ldy     4,u
        beq     paint_leaf
        ldd     ,u
        cmpd    gy
        bls     paint_region_lower
        subd    4,u
        bra     paint_region_enter
paint_region_lower
        addd    4,u
paint_region_enter
        ldx     2,u
        leax    paintstride,x
        pshs    d
        tfr     y,d
        lsra
        rorb
        tfr     d,y
        puls    d
        lbra    paint_region

paint_leaf
        ldd     gy
        std     painty
        lbsr    paint_open
        lbcs    paint_leaf_done
* Find the left edge of the horizontal run.
paint_findleft
        ldd     gx
        std     paintleft
        beq     paint_fill
        subd    #1
        std     gx
        lbsr    paint_open
        bcs     paint_fill
* At the rightmost bit of a completely open byte, skip seven pixels.
        ldd     gx
        andb    #7
        cmpb    #7
        bne     paint_findleft
        ldd     gx
        tst     paintbits
        bne     paint_findleft
        subd    #7
        std     gx
        bra     paint_findleft
paint_fill
        ldd     paintleft
        std     gx
paint_findright
        ldd     gx
        std     paintright
* At the leftmost bit of a completely open byte, skip seven pixels.
        bitb    #7
        bne     paint_right_step
* The cache already describes the current pixel (from the
* preceding left/right probe); first iteration may have a
* different cached byte, so refresh only if necessary.
        lbsr    paint_open
        tst     paintbits
        bne     paint_right_step
        ldd     gx
        addd    #7
        std     gx
        std     paintright
paint_right_step
        ldd     gx
        cmpd    #639
        beq     paint_span
        addd    #1
        std     gx
        lbsr    paint_open
        bcc     paint_findright
* Write only the known open span. Whole bytes need no read/modify/write.
paint_span
        ldd     #$ffff
        std     paintcache
        tst     painttile_len
        lbne    paint_tile_span
* Reuse the byte-span engine, including its single AFE1 setup
* for the continuous full-byte interior. No per-byte address
* multiplication, no per-pixel edge writes.
        ldd     paintleft
        std     fastleft
        ldd     paintright
        std     fastright
        ldd     painty
        std     fasttop
        std     fastbottom
        lbsr    fast_rectangle

paint_neighbors
        clr     paintside
paint_side
        ldd     painty
        tst     paintside
        bne     paint_below
        subd    #1
        bra     paint_checkrow
paint_below
        addd    #1
paint_checkrow
        std     gy
        cmpd    paintheight
        bhi     paint_side_done
* If a complete neighboring tile span already covers the
* source interval, every possible seed there is a no-op.
        tst     painttile_len
        beq     paint_scan_init
        lbsr    paint_tile_cache_slot
        ldd     gy
        addd    #1
        cmpd    ,x
        bne     paint_scan_init
        ldd     paintleft
        cmpd    2,x
        blo     paint_scan_init
        ldd     paintright
        cmpd    4,x
        bls     paint_side_done
paint_scan_init
        ldd     paintleft
        std     paintscan
        clr     paintrun
paint_scan
        ldd     paintscan
        std     gx
        lbsr   paint_open
        bcs     paint_closed
        tst     paintrun
        bne     paint_scan_open
        tst     painttile_len
        beq     paint_queue_run
        lbsr    paint_pending_open
        bcs     paint_run_mark
paint_queue_run
        lbsr    paint_queue
paint_run_mark
        inc     paintrun
paint_scan_open
        tst     paintbits
        bne     paint_scan_next
        bra     paint_scan_skip
paint_closed
        clr     paintrun
        lda     paintbits
        cmpa    #$ff
        bne     paint_scan_next
paint_scan_skip
* All eight bits have identical open/closed state; skip remainder
* of this byte but never beyond the parent's right edge.
        ldd     paintscan
        orb     #7
        cmpd    paintright
        bls     paint_scan_store
        ldd     paintright
paint_scan_store
        std     paintscan
paint_scan_next
        ldd     paintscan
        cmpd    paintright
        beq     paint_side_done
        addd    #1
        std     paintscan
        bra     paint_scan
paint_side_done
        inc     paintside
        lda     paintside
        cmpa    #2
        lblo   paint_side
paint_leaf_done
        rts
* Queue a seed at the unique ancestor cut crossed by painty/gy.
* Its row index is max(painty,gy); the least significant set bit
* selects the level (odd row => deepest bitmap). Only adjacent
* rows are passed here, and out-of-screen rows are rejected above.
paint_queue
        ldx     #2
        ldd     gy
        cmpd    painty
        bhs     paint_queue_cut
        ldx     #1
        ldd     painty
paint_queue_cut
        ldu     #paintbitmap_end-paintstride
paint_queue_level
        lsra
        rorb
        bcs     paint_queue_x
        leau    -paintstride,u
        bra     paint_queue_level
paint_queue_x
        tfr     x,d
        orb     2,u
        stb     2,u
        ldd     gx
        andb    #7
        ldx     #tab_masks
        lda     b,x
        pshs    a
        ldd     gx
        lsra
        rorb
        lsra
        rorb
        lsra
        rorb
        tfr     u,x
        leau    d,u
        leau    3,u
        tst     ,u
        bne     paint_queue_or
        inc     ,x
paint_queue_or
        puls    a
        ora     ,u
        sta     ,u
        rts
* For queued tile seeds only, a completed span can be skipped.
* All its pixels already match, and later tile writes cannot enlarge
* an open run (blocked pixels never become open). Four slots keyed
* by Y modulo four; a miss has exactly the ordinary paint behavior.
paint_pending_open
        tst     painttile_len
        beq     paint_open
        bsr     paint_tile_cache_slot
        ldd     gy
        addd    #1
        cmpd    ,x
        bne     paint_open
        ldd     gx
        cmpd    2,x
        blo     paint_open
        cmpd    4,x
        bhi     paint_open
        orcc    #1
        rts
paint_tile_cache_slot
        ldb     gy+1
        andb    #3
        lda     #6
        mul
        ldx     #painttilecache
        leax    d,x
        rts
* C=0 for fillable pixel. Read all active planes (inactive planes
* are ignored). No write to VRAM during the test.
paint_open
        ldd     gx
        cmpd    #639
        lbhi    paint_blocked
        ldd     gy
        cmpd    paintheight
        lbhi     paint_blocked
* Cache the eight boundary decisions for an aligned byte. X/Y
* identify a byte in the active page (constant throughout PAINT).
        ldd     gx
        andb    #$f8
        cmpd    paintcache
        bne     paint_loadbyte
        ldd     gy
        cmpd    paintcachey
        lbeq    paint_cached
paint_loadbyte
        ldd     gx
        andb    #$f8
        std     paintcache
        ldd     gy
        std     paintcachey
        cmpd    paintrowkey
        beq     paint_row_cached
        std     paintrowkey
* Compute Y*80 once per scanned row, not per byte.
        ifdef   NATIVE6309
        lsld
        lsld
        addd    gy
        lsld
        lsld
        lsld
        lsld
        else
        lslb
        rola
        lslb
        rola
        addd    gy
        lslb
        rola
        lslb
        rola
        lslb
        rola
        lslb
        rola
        endc
        std     paintrowbase
paint_row_cached
        ldd     paintcache
        ifdef   NATIVE6309
        lsrd
        lsrd
        lsrd
        else
        lsra
        rorb
        lsra
        rorb
        lsra
        rorb
        endc
        addd    paintrowbase
        tfr     d,x
        clr     paintp0
        clr     paintp1
        clr     paintp2
        lda     activegfx
        bita    #1
        beq     paint_load1
        lda     #$38
        sta     $afe1
        lda     ,x
        sta     paintp0
paint_load1
        lda     activegfx
        bita    #2
        beq     paint_load2
        lda     #$78
        sta     $afe1
        lda     ,x
        sta     paintp1
paint_load2
        lda     activegfx
        bita    #4
        beq     paint_build
        lda     #$b8
        sta     $afe1
        lda     ,x
        sta     paintp2
paint_build
* Fast path for homogeneous bytes (the usual case in solid fills).
        lda     paintp0
        beq     paint_uniform1
        cmpa    #$ff
        bne     paint_mixed
paint_uniform1
        lda     paintp1
        beq     paint_uniform2
        cmpa    #$ff
        bne     paint_mixed
paint_uniform2
        lda     paintp2
        beq     paint_uniform
        cmpa    #$ff
        bne     paint_mixed
paint_uniform
        clra
        tst     paintp0
        beq     paint_uni1
        ora     #1
paint_uni1
        tst     paintp1
        beq     paint_uni2
        ora     #2
paint_uni2
        tst     paintp2
        beq     paint_uni_test
        ora     #4
paint_uni_test
        ldx     #tab_masks
        lda     a,x
        bita    paintmask
        beq     paint_uni_open
        lda     #$ff
        bra     paint_savebits
paint_uni_open
        clra
paint_savebits
        sta     paintbits
        bra     paint_cached
* Mixed byte: compute exact color equality bitmaps. OR together
* matches for each selected boundary color (including fill color).
paint_mixed
        clr     paintbits
        ldx     #paintpred
paint_pred_match
        cmpx    paintpredend
        beq     paint_cached
        lda     paintp0
        eora    ,x+
        sta     paintmatch
        lda     paintp1
        eora    ,x+
        ora     paintmatch
        sta     paintmatch
        lda     paintp2
        eora    ,x+
        ora     paintmatch
        coma
        ora     paintbits
        sta     paintbits
        cmpa    #$ff
        bne     paint_pred_match

paint_cached
        ldb     gx+1
        andb    #7
        ldx     #tab_masks
        lda     b,x
        bita    paintbits
        bne     paint_blocked
        andcc   #$fe
        rts
paint_blocked
        orcc    #1
        rts

* Stock FE13 compares the complete span against the tile and
* FEAC writes only a nonmatching span. Compare and replace each
* masked plane byte together, then scan neighbors only if changed.
* In particular, do NOT treat the individual tile colors as
* boundaries: a tile may include the original background color.
* FF05 uses absolute Y modulo height; X phase is the VRAM byte.
paint_tile_span
        ldd     gy
paint_tile_mod
        tsta
        bne     paint_tile_sub
        cmpb    painttile_len
        blo     paint_tile_row
paint_tile_sub
        subb    painttile_len
        sbca    #0
        bra     paint_tile_mod
paint_tile_row
        lda     #3
        mul
        addd    #mail+18
        std     painttile_ptr
        clr     painttile_changed
* Calculate inclusive byte addresses and partial masks once.
        ldd     paintleft
        std     gx
        lbsr    gfx_address
        stx     painttilebase
        ldd     paintright
        std     gx
        lbsr    gfx_address
        stx     painttileend
        ldx     #block_masks
        ldb     paintleft+1
        andb    #7
        lda     b,x
        coma
        sta     fastlm
        ldb     paintright+1
        andb    #7
        incb
        lda     b,x
        sta     fastrm
* Plane-major traversal: one AFE1 write per active plane/span.
        lda     #1
        sta     gplane
        lda     #$38
        sta     gselect
paint_tile_plane
        lda     activegfx
        bita    gplane
        beq     paint_tile_nextplane
        lda     gselect
        ora     gplane
        sta     $afe1
        ldu     painttile_ptr
        lda     ,u
        sta     painttilemask
        ldx     painttilebase
        lda     fastlm
        cmpx    painttileend
        bne     paint_tile_first
        anda    fastrm
        bsr    paint_tile_edge
        bra     paint_tile_nextplane
paint_tile_first
        bsr    paint_tile_edge
        leax    1,x
        lda     painttilemask
paint_tile_middle
        cmpx    painttileend
        beq     paint_tile_last
        cmpa    ,x
        beq     paint_tile_skip
        sta     ,x
        ldb     #1
        stb     painttile_changed
paint_tile_skip
        leax    1,x
        bra     paint_tile_middle
paint_tile_last
        lda     fastrm
        bsr     paint_tile_edge
paint_tile_nextplane
        ldu     painttile_ptr
        leau    1,u
        stu     painttile_ptr
        lsl     gplane
        lda     gselect
        adda    #$40
        sta     gselect
        cmpa    #$f8
        blo     paint_tile_plane
        ldd     paintright
        subd    paintleft
        cmpd    #7
        blo     paint_tile_cache_done
        lbsr    paint_tile_cache_slot
        ldd     gy
        addd    #1
        std     ,x
        ldd     paintleft
        std     2,x
        ldd     paintright
        std     4,x
paint_tile_cache_done
        tst     painttile_changed
        lbeq    paint_leaf_done
        lbra    paint_neighbors
* A=edge mask, X=physical address, desired byte in painttilemask.
paint_tile_edge
        sta     paintwrite
        lda     ,x
        sta     painttileold
        eora    painttilemask
        anda    paintwrite
        beq     paint_tile_edge_done
        eora    painttileold
        sta     ,x
        lda     #1
        sta     painttile_changed
paint_tile_edge_done
        rts

* EXT-5D planar block transfer (stock 1Dh F3B2, 1Eh F5BC).
* Arbitrary inclusive X coordinates; packed rows are MSB first.
* Inclusive coordinates at +3/+5/+7/+9. Plane-major, then row-major.
* GET replies count +3, data +4, up to 124 bytes, bit7 more.
* PUT initial mode +12, count +13, data +14 (<=114 bytes);
* 64h continuation count +3, data +4 (<=124 bytes).
* No fake success for unsupported alignment or modes.
* 1Bh: select colors +12.., count +11. One packed bitmap, not
* one bitmap per plane. Inactive planes are ignored in comparisons.
* 23h stock F255 shares 1Bh and additionally ORs selected ANK
* glyph bits (F6B3). +20 is text-color count, +21..+28 colors.
* With zero text colors the stock path returns the graphics mask
* unchanged. Do not silently omit requested text composition.
cmd_composite_get
        clr     blk_text
        ldb     mail+20
        cmpb    #8
        lbhi    gfx_bad
        ldu     #mail+21
        ldx     #tab_masks
composite_colors
        tstb
        beq     mask_get_setup
        lda     ,u+
        cmpa    #7
        lbhi    gfx_bad
        lda     a,x
        ora     blk_text
        sta     blk_text
        decb
        bra     composite_colors
cmd_mask_get
        clr     blk_text
mask_get_setup
        lbsr    block_setup
        lbcs    gfx_bad
        clr     blk_colors
        ldb     mail+11
        cmpb    #8
        lbhi    gfx_bad
        ldu     #mail+12
        ldx     #tab_masks
mask_get_colors
        tstb
        beq     mask_get_begin
        lda     ,u+
        cmpa    #7
        lbhi    gfx_bad
        anda    blk_mask
        lda     a,x
        ora     blk_colors
        sta     blk_colors
        decb
        bra     mask_get_colors
mask_get_begin
* Build only selected predicates; duplicates already collapsed by
* blk_colors. Triple bytes are XOR masks for B/R/G equality.
        clr     blk_predn
        ldu     #blk_pred
        ldb     #0
mask_pred_build
        ldx     #tab_masks
        lda     b,x
        bita    blk_colors
        beq     mask_pred_next
        clra
        bitb    #1
        beq     mask_pred_p0
        coma
mask_pred_p0
        sta     ,u+
        clra
        bitb    #2
        beq     mask_pred_p1
        coma
mask_pred_p1
        sta     ,u+
        clra
        bitb    #4
        beq     mask_pred_p2
        coma
mask_pred_p2
        sta     ,u+
        inc     blk_predn
mask_pred_next
        incb
        cmpb    #8
        blo     mask_pred_build
        lda     #1
        sta     blk_format
        bra     block_get_begin
cmd_block_get
        lbsr    block_setup
        lbcs    gfx_bad
block_get_begin
        lda     #1
        sta     blk_kind
block_get_chunk
        ldx     #mail+4
        stx     blk_ptr
        clr     mail+3
block_get_loop
        tst     blk_format
        bne     mask_get_byte
        ldx     blk_addr
        lda     blk_select
        sta     $afe1
        lbsr    block_read_packed
        bra     block_get_store
mask_get_byte
        lbsr    mask_stream_get
block_get_store
        ldx     blk_ptr
        sta     ,x+
        stx     blk_ptr
        inc     mail+3
        tst     blk_format
        bne     block_get_check
        lbsr    block_advance
block_get_check
        tst     blk_kind
        lbeq    done
        lda     mail+3
        cmpa    #124
        blo     block_get_loop
        lda     #$80
        sta     mail+1
        lbra    done
* 1Ch: color +11, mode +12, count +13, data +14.
* Source one bits select pixels; zero bits are transparent.
cmd_mask_put
        lbsr    block_setup
        lbcs    gfx_bad
* Stock F45Bh/ECF1h selects operations using the three color bits.
* F-BASIC86 PRINT@ passes 8..15 unchanged with mode 5 (NOT mask).
        lda     mail+11
        anda    #7
        sta     blk_colors
        lda     #1
        sta     blk_format
        bra     block_put_mode
cmd_block_put
        lbsr    block_setup
        lbcs    gfx_bad
block_put_mode
        lda     mail+12
        cmpa    #5
        lbhi    gfx_bad
        cmpa    #1
        bne     block_put_mode_valid
* F6AA planar mode 1 is invalid; mask PUT uses ECF1 color mode.
        tst     blk_format
        lbeq    gfx_bad
        lda     #1
block_put_mode_valid
        sta     blk_mode
        sta     blk_op
        tst     blk_format
        beq     block_put_planar
* Non-continuation commands abandon the transfer, so activegfx
* and the generated kernel remain valid through all 64h chunks.
        tfr     a,b
        cmpb    #5
        bne     mask_put_compile
        clrb                 * NOT source then replace
mask_put_compile
        lda     blk_colors
        lbsr    gfx_set_mode
        lbsr    line_prepare_ops
block_put_planar
        lda     #2
        sta     blk_kind
        lda     mail+13
        cmpa    #114
        bhi    block_bad
        ldx     #mail+14
        bra     block_put_begin
block_put_continue
        lda     mail+3
        cmpa    #124
        bhi    block_bad
        ldx     #mail+4
block_put_begin
        sta     blk_count
        stx     blk_ptr
block_put_loop
        tst     blk_count
        beq     block_put_end
        tst     blk_kind
        beq    block_bad
        ldx     blk_ptr
        lda     ,x+
        stx     blk_ptr
        sta     blk_data
        tst     blk_format
        bne     mask_put_byte
        ldx     blk_addr
        lda     blk_select
        ora     blk_plane
        sta     $afe1
        lbsr    block_write_packed
        bra     block_put_advance
mask_put_byte
        lbsr    mask_stream_put
        bra     block_put_count
block_put_advance
        lbsr    block_advance
block_put_count
        dec     blk_count
        bra     block_put_loop
block_put_end
        tst     blk_kind
        lbeq    done
        lda     reqflags
        bita    #$80
        beq     block_bad
        lda     #$80
        sta     mail+1
        lbra    done
block_bad
        clr     blk_kind
        lbra    gfx_bad
block_setup
        clr     blk_get_eof
        clr     blk_rowbyte
        clr     blk_rown
        clr     blk_format
        lda     activegfx
        anda    #7
        lbeq    block_invalid
        sta     blk_mask
        ldd     mail+3
        cmpd    #639
        lbhi    block_invalid
        std     gx
        andb    #7
        stb     blk_shift
        ldd     mail+7
        cmpd    #639
        lbhi    block_invalid
        cmpd    gx
        blo    block_invalid
        subd    gx
        addd    #1
        pshs    d
        andb    #7
        bne     block_tail_count
        ldb     #8
block_tail_count
        stb     blk_tailn
        ldx     #block_masks
        lda     b,x
        sta     blk_tail
        puls    d
        addd    #7
        lsra
        rorb
        lsra
        rorb
        lsra
        rorb
        stb     blk_width
        ldd     mail+5
        std     gy
        ldd     mail+9
        cmpd    #399
        bhi     block_invalid
        cmpd    #199
        bls     block_height_ok
        lda     displaygfx
        bita    #$40
        beq     block_invalid
        ldd     mail+9
block_height_ok
        cmpd    gy
        blo     block_invalid
        subd    gy
        addd    #1
        std     blk_height
        lbsr    gfx_address
        stx     blk_base
        lda     #1
        sta     blk_plane
        lda     #$38
        sta     blk_select
block_first_plane
        lda     blk_mask
        bita    blk_plane
        bne     block_reset_plane
        lsl     blk_plane
        lda     blk_select
        adda    #$40
        sta     blk_select
        bra     block_first_plane
block_reset_plane
        ldd     blk_base
        std     blk_row
        std     blk_addr
        ldd     blk_height
        std     blk_rows
        lda     blk_width
        sta     blk_cols
        andcc   #$fe
        rts
block_invalid
        orcc    #1
        rts
* Packed row bytes are MSB-first. Last byte padding is zero on
* GET and ignored on PUT. No access beyond the right screen edge.
block_valid_mask
        lda     #$ff
        ldb     blk_cols
        cmpb    #1
        bne     block_valid_store
        lda     blk_tail
block_valid_store
        sta     blk_valid
        rts
block_masks
        fcb     0,$80,$c0,$e0,$f0,$f8,$fc,$fe,$ff
block_read_packed
        bsr    block_valid_mask
        lda     ,x
        ldb     blk_shift
        beq     block_read_mask
        sta     blk_temp
        lda     blk_valid
        clrb
        pshs    d
        lda     blk_shift
        sta     blk_bits
        puls    d
block_read_check
        lsra
        rorb
        dec     blk_bits
        bne     block_read_check
        tstb
        beq     block_read_zero
        ldb     1,x
        bra     block_read_shift_start
block_read_zero
        clrb
block_read_shift_start
        lda     blk_shift
        sta     blk_bits
        lda     blk_temp
block_read_shift
        lslb
        rola
        dec     blk_bits
        bne     block_read_shift
block_read_mask
        anda    blk_valid
        rts
* Shift data and mask together; merge only selected physical bits.
block_write_packed
        bsr    block_valid_mask
        lda     blk_data
        anda    blk_valid
        sta     blk_data
        lda     blk_valid
        clrb
        pshs    d
        lda     blk_shift
        sta     blk_bits
        lda     blk_data
        clrb
        tst     blk_bits
        beq     block_write_split
block_write_shift_data
        lsra
        rorb
        dec     blk_bits
        bne     block_write_shift_data
block_write_split
        sta     blk_part
        stb     blk_temp
        puls    d
        pshs    d
        lda     blk_shift
        sta     blk_bits
        puls    d
        tst     blk_bits
        beq     block_write_masks
block_write_shift_mask
        lsra
        rorb
        dec     blk_bits
        bne     block_write_shift_mask
block_write_masks
        sta     blk_keep
        pshs    b
        bsr     block_merge
        puls    a
        tsta
        beq     block_write_done
        sta     blk_keep
        lda     blk_temp
        sta     blk_part
        leax    1,x
        bsr     block_merge
block_write_done
        rts
block_merge
        lda     ,x
        sta     blk_old
        lda     blk_mode
        beq     block_merge_replace
        cmpa    #5
        beq     block_merge_invert
        cmpa    #2
        beq     block_merge_or
        cmpa    #3
        beq     block_merge_and
        lda     blk_old
        eora    blk_part
        bra     block_merge_mask
block_merge_or
        lda     blk_old
        ora     blk_part
        bra     block_merge_mask
block_merge_and
        lda     blk_old
        anda    blk_part
        bra     block_merge_mask
block_merge_invert
        lda     blk_part
        coma
        bra     block_merge_mask
block_merge_replace
        lda     blk_part
block_merge_mask
        anda    blk_keep
        sta     blk_part
        lda     blk_keep
        coma
        anda    blk_old
        ora     blk_part
        sta     ,x
        rts

* MASK transfers are continuous MSB-first streams, with padding
* only at the end. blk_rowbyte holds left-aligned residual bits
* and blk_rown their count, surviving 64h continuation.
* Most units are 8 bits; no bit-by-bit mailbox assembly.
mask_row_count
        ldb     #8
        lda     blk_cols
        cmpa    #1
        bne     mask_count_done
        ldb     blk_tailn
mask_count_done
        rts

mask_stream_get
* Direct full-byte path when no residual and >=8 row bits.
        tst     blk_rown
        bne     mask_get_join
        bsr     mask_row_count
        cmpb    #8
        bne     mask_get_join
        lbsr    mask_read
        pshs    a
        lbsr    block_advance
        puls    a,pc
mask_get_join
* Start with saved high byte, zero low byte.
        tst     blk_get_eof
        beq     mask_get_residual
        clr     blk_kind
        clr     blk_get_eof
        clr     blk_rown
        lda     blk_rowbyte
        clr     blk_rowbyte
        rts
mask_get_residual
        lda     blk_rowbyte
        clrb
        std     blk_resword
        lda     blk_rown
        sta     blk_resn
mask_get_append
        tst     blk_kind
        beq    mask_get_finish
        bsr    mask_row_count
        stb     blk_unitn
        lbsr    mask_read
        clrb
* Shift new unit right by the number of already queued bits.
        ldb     blk_resn
        beq     mask_get_unshifted
        stb     blk_bits
        clrb
mask_get_shift
        lsra
        rorb
        dec     blk_bits
        bne     mask_get_shift
        bra     mask_get_combine
mask_get_unshifted
        clrb
mask_get_combine
        ora     blk_resword
        orb     blk_resword+1
        pshs    d
        lda     blk_resn
        adda    blk_unitn
        sta     blk_resn
        lbsr    block_advance
        puls    d
        std     blk_resword
        lda     blk_resn
        cmpa    #8
        blo    mask_get_append
mask_get_finish
        lda     blk_resn
        suba    #8
        bcc     mask_get_save
        clra                 * last wire byte zero-padded
mask_get_save
        sta     blk_rown
        beq     mask_get_save_byte
        tst     blk_kind
        bne     mask_get_save_byte
        inc     blk_get_eof
        lda     #1
        sta     blk_kind
mask_get_save_byte
        lda     blk_resword+1
        sta     blk_rowbyte
        lda     blk_resword
        rts

mask_stream_put
* Most transfers start at an exact wire-byte boundary.
        tst     blk_rown
        bne     mask_put_join
        lbsr    mask_row_count
        cmpb    #8
        bne     mask_put_join
        lda     blk_data
        lbsr    mask_write
        lbra    block_advance
mask_put_join
* Combine prior residual (high-aligned) and this wire byte.
        lda     blk_data
        clrb
        ldb     blk_rown
        beq     mask_put_unshifted
        stb     blk_bits
        clrb
mask_put_shift
        lsra
        rorb
        dec     blk_bits
        bne     mask_put_shift
        bra     mask_put_combine
mask_put_unshifted
        clrb
mask_put_combine
        ora     blk_rowbyte
        std     blk_resword
        lda     blk_rown
        adda    #8
        sta     blk_resn
mask_put_consume
        lbsr    mask_row_count
        stb     blk_unitn
        cmpb    blk_resn
        bhi    mask_put_save
        lda     blk_resword
        lbsr    mask_write
        lbsr    block_advance
        tst     blk_kind
        beq     mask_put_finish
        ldd     blk_resword
        lda     blk_unitn
        cmpa    #8
        bne     mask_put_short
        tfr     b,a
        clrb
        bra     mask_put_shifted
mask_put_short
        sta     blk_bits
        ldd     blk_resword
mask_put_shift_loop
        lslb
        rola
        dec     blk_bits
        bne     mask_put_shift_loop
mask_put_shifted
        std     blk_resword
        lda     blk_resn
        suba    blk_unitn
        sta     blk_resn
        bne    mask_put_consume
mask_put_finish
        clr     blk_rown
        clr     blk_rowbyte
        rts
mask_put_save
        lda     blk_resn
        sta     blk_rown
        lda     blk_resword
        sta     blk_rowbyte
        rts

* Read physical color masks, then align the result ONCE, rather
* than shifting each plane separately. Never read beyond the
* last physical byte when a partial unit does not cross it.
mask_read
        ldx     blk_addr
        bsr    mask_read_physical
        ldb     blk_shift
        beq     mask_read_valid
        pshs    a
        lbsr    mask_row_count
        addb    blk_shift
        cmpb    #8
        bls     mask_read_nocross
        leax    1,x
        bsr     mask_read_physical
        tfr     a,b
        bra     mask_read_align
mask_read_nocross
        clrb
mask_read_align
        puls    a
        pshs    a
        lda     blk_shift
        sta     blk_bits
        puls    a
mask_read_shift
        lslb
        rola
        dec     blk_bits
        bne     mask_read_shift
mask_read_valid
        ldb     blk_cols
        cmpb    #1
        bne     mask_read_return
        anda    blk_tail
mask_read_return
        rts
mask_read_physical
        clr     blk_p0
        clr     blk_p1
        clr     blk_p2
        lda     blk_mask
        bita    #1
        beq     mask_read1
        lda     #$38
        sta     $afe1
        lda     ,x
        sta     blk_p0
mask_read1
        lda     blk_mask
        bita    #2
        beq     mask_read2
        lda     #$78
        sta     $afe1
        lda     ,x
        sta     blk_p1
mask_read2
        lda     blk_mask
        bita    #4
        beq     mask_read_compare
        lda     #$b8
        sta     $afe1
        lda     ,x
        sta     blk_p2
mask_read_compare
        ldb     blk_predn
        beq     mask_read_empty
        ldy     #blk_pred
        clr     blk_result
mask_read_color
        lda     blk_p0
        eora    ,y+
        sta     blk_source
        lda     blk_p1
        eora    ,y+
        ora     blk_source
        sta     blk_source
        lda     blk_p2
        eora    ,y+
        ora     blk_source
        coma
        ora     blk_result
        sta     blk_result
        cmpa    #$ff
        beq     mask_read_physical_done
        decb
        bne     mask_read_color
        bra     mask_read_physical_done
mask_read_empty
        clra
mask_read_physical_done
        tst     blk_text
        bne     composite_start
        rts
composite_start
* F6B3 ORs selected text glyph bits into the graphics mask.
* X is the physical graphics byte offset; preserve it for alignment.
        pshs    a,x
        tfr     x,d
        ldx     #0
composite_y
        cmpd    #80
        blo     composite_xy
        subd    #80
        leax    1,x
        bra     composite_y
composite_xy
        stb     kcol
        lda     #16
        ldb     nrows
        cmpb    #20
        bne     composite_height
        lda     #20
composite_height
        ldb     displaygfx
        bitb    #$40
        bne     composite_height_ready
        lsra
composite_height_ready
        sta     symrow
        tfr     x,d
        clr     krow
composite_row
        tsta
        bne     composite_row_sub
        cmpb    symrow
        blo     composite_raster
composite_row_sub
        subb    symrow
        sbca    #0
        inc     krow
        bra     composite_row
composite_raster
        stb     symstep
        lda     krow
        cmpa    nrows
        bhs    composite_done
        lda     ncols
        cmpa    #40
        bne     composite_cell
        lsr     kcol
composite_cell
        lbsr    kanji_cell
        lda     1,x
        sta     symflags
        anda    #7
        ldu     #tab_masks
        lda     a,u
        bita    blk_text
        beq    composite_done
        ldb     ,x
        lbsr    ank_select
        ldx     symfont
* Stock F6E5..F71A: use an 8-row font in both modes;
* double each row at 400 lines, with blank 20-row padding.
        ldb     symstep
        lda     displaygfx
        bita    #$40
        bne     composite_font_row
        lslb
composite_font_row
        cmpb    #16
        bhs     composite_done
        andb    #$fe
        leax    b,x
        lda     ,x
        ora     1,x
        lbsr    ank_reverse
        ldb     symflags
        bitb    #8
        beq     composite_width
        coma
composite_width
        ldb     ncols
        cmpb    #40
        bne     composite_or
* 40 columns: select left/right nibble then double every bit.
        ldb     2,s
        bitb    #1
        bne     composite_nibble
        lsra
        lsra
        lsra
        lsra
composite_nibble
        anda    #15
        ldx     #composite_expand
        lda     a,x
composite_or
        ora     ,s
        sta     ,s
composite_done
        puls    a,x,pc
composite_expand
        fcb     $00,$03,$0c,$0f,$30,$33,$3c,$3f
        fcb     $c0,$c3,$cc,$cf,$f0,$f3,$fc,$ff

* A=left-aligned row unit. For NOT, invert only valid bits.
* Split the affected mask once, then use generated plane code.
mask_write
        ldb     blk_op
        cmpb    #5
        bne     mask_write_valid
        coma
mask_write_valid
        ldb     blk_cols
        cmpb    #1
        bne     mask_write_shift
        anda    blk_tail
mask_write_shift
        tsta
        beq     mask_write_done
        ldb     blk_shift
        stb     blk_bits
        clrb
        tst     blk_bits
        beq     mask_write_split
mask_write_shift_loop
        lsra
        rorb
        dec     blk_bits
        bne     mask_write_shift_loop
mask_write_split
        ldx     blk_addr
        pshs    b
        tfr     a,b
        tstb
        beq     mask_write_second
        jsr     draw_ram
mask_write_second
        puls    b
        tstb
        beq     mask_write_done
        leax    1,x
        jsr     draw_ram
mask_write_done
        rts

block_advance
        dec     blk_cols
        beq     block_nextrow
        ldd     blk_addr
        addd    #1
        std     blk_addr
        rts
block_nextrow
        ldd     blk_rows
        subd    #1
        std     blk_rows
        beq     block_nextplane
        ldd     blk_row
        addd    #80
        std     blk_row
        std     blk_addr
        lda     blk_width
        sta     blk_cols
        rts
block_nextplane
        tst     blk_format
        bne     block_complete
        lsl     blk_plane
        lda     blk_plane
        cmpa    #8
        beq     block_complete
        lda     blk_select
        adda    #$40
        sta     blk_select
        lda     blk_mask
        bita    blk_plane
        beq     block_nextplane
        lbra     block_reset_plane
block_complete
        clr     blk_kind
        rts

cmd_activegfx
        lda     mail+3
        anda    #$1f
        tfr     a,b
        eora    activegfx
        bita    #$18
        beq     activegfx_same
        pshs    b
        bsr    forget_kanji_map
        puls    b
activegfx_same
        stb     activegfx
        andb    #$18
        stb     $afe3
        bsr     load_access_origin
        lbra    done

* Stock D0CD indexes four words by page bits 3..4 shifted twice.
* Keep the unmasked word for relative arithmetic; the hardware
* masks access/display offsets when the low register is written.
gfx_origin_index
        anda    #$18
        lsra
        lsra
        ldx     #page_starts
        leax    a,x
        rts
load_access_origin
        lda     activegfx
        bsr     gfx_origin_index
        ldd     ,x
        std     $afe8
        rts
load_display_origin
        lda     displaygfx
        bsr     gfx_origin_index
        ldd     ,x
        std     $afea
        rts
* 26h: +3 zero = absolute, nonzero = relative; +4/+5 BE word.
cmd_gfx_origin
        lda     activegfx
        bsr     gfx_origin_index
        ldd     mail+4
        tst     mail+3
        beq     gfx_origin_store
        addd    ,x
gfx_origin_store
        cmpd    ,x
        beq     gfx_origin_apply
        std     ,x
* A caller-controlled origin breaks the console metadata mapping.
* Do not erase graphics at the new origin using old cell ownership.
        bsr     forget_kanji_map
gfx_origin_apply
        bsr     sync_active_origin
        lbra    done
sync_active_origin
        bsr    load_access_origin
        lda     activegfx
        eora    displaygfx
        bita    #$18
        bne     gfx_origin_return
        bsr    load_display_origin
gfx_origin_return
        rts
* Drop ownership only, not graphics data. Used on explicit page/
* origin changes and text-only scrolling.
forget_kanji_map
        ldd     kcount
        beq     forget_map_done
        ldx     #$8000
forget_map_loop
        lda     1,x
        bita    #$40
        beq     forget_map_next
        tst     ,x
        bne     forget_map_next
        clr     1,x
forget_map_next
        leax    2,x
        cmpx    #$9000
        blo     forget_map_loop
forget_map_done
        clr     maprow
        clr     kcount
        clr     kcount+1
        rts

* 22h stock D057: display page and 400-line request. Hardware
* 400-line availability is reported by AFE6 bit 6.
cmd_displaygfx
        lda     mail+3
        anda    #$5f
        ldb     $afe6
        bitb    #$40
        bne     displaygfx_store
        anda    #$bf
displaygfx_store
        sta     displaygfx
        sta     $afe2
        bsr    load_display_origin
        lbsr    console_crtc_geometry
        lbra    done

* 25h stock D00F: fill the active page with a color, NOT a
* plane erase mask. AFE1 write bits = color & active planes;
* preserve bits = complement of active planes. FF writes set
* selected color planes and clear other active planes in hardware.
* In particular color zero clears every active plane.
cmd_erasegfx
        lda     mail+3
        sta     erasemask
        bsr     erasegfx_fill
        lbra    done
erasegfx_fill
        lda     activegfx
        anda    #7
        beq     erasegfx_done
        tfr     a,b
        coma
        anda    #7
        lsla
        lsla
        lsla
        andb    erasemask
        pshs    b
        ora     ,s+
        sta     $afe1
        ldx     #0
        ldy     #$4000
        lda     displaygfx
        bita    #$40
        beq     erasegfx_loop_start
        ldy     #$8000
erasegfx_loop_start
* Both builds use a compact four-byte unrolled word store.
* Y is the aperture length (4000h or 8000h), divisible by four.
        ldd     #$ffff
erasegfx_loop
        std     ,x++
        std     ,x++
        leay    -4,y
        bne     erasegfx_loop
erasegfx_done
        rts

cmd_graphics_status
        lda     $afe6
        sta     mail+3
        lda     activegfx
        sta     mail+4
        lda     displaygfx
        sta     mail+5
        lda     erasemask
        sta     mail+7
        ldx     #graphics_status_bounds
        ldu     #mail+8
        ldb     #4
graphics_status_copy
        pshs    b
        ldd     ,x++
        std     ,u++
        puls    b
        decb
        bne     graphics_status_copy
        lda     displaygfx
        bita    #$40
        bne     graphics_status_done
        ldd     #199
        std     mail+14
graphics_status_done
        lbra    done
graphics_status_bounds
        fdb     0,0,639,399

* K-1: JIS78 KANJI OUT, 640x400 graphics plane.
* The main CPU owns FDA0 layer gating; never change it here.
* 28h READ FONT. Type +3, JIS word +4/+5, raster reply +3.
* Stock F979 branches to E868 for nonzero high byte. Zero high
* byte selects ANK, using the compatible ROM's embedded font.
* User glyphs: 3008 bytes per row, 32 bytes per glyph.
* D=JIS code, carry set if outside user-defined range.
ext_offset
        suba    #$75
        cmpa    #10
        bhs     ext_invalid
        subb    #$21
        cmpb    #94
        bhs     ext_invalid
        ldx     #0
        tsta
        beq     ext_column
ext_row
        leax    3008,x
        deca
        bne     ext_row
ext_column
        lda     #32
        mul
        leax    d,x
        andcc   #$fe
        rts
ext_invalid
        orcc    #1
        rts

* Stock E96C: use plane 2, page 2. In 200-line mode, move to
* page 3 for offsets >=16000, subtracting 16000 (not 16384).
* Save/restore hardware mapping rather than changing activegfx.
ext_map
        lda     $afe1
        sta     extsave
        lda     $afe3
        sta     extsave+1
        ldd     $afe8
        std     extsave+2
        lda     #$bc
        sta     $afe1
        lda     #$10
        ldb     displaygfx
        bitb    #$40
        bne     ext_map_page
        cmpx    #$3e80
        blo     ext_map_page
        leax    -16000,x
        lda     #$18
ext_map_page
        sta     $afe3
        ldd     #0
        std     $afe8
        rts
ext_unmap
        ldd     extsave+2
        std     $afe8
        lda     extsave+1
        sta     $afe3
        lda     extsave
        sta     $afe1
        rts

* 35h DEFINE FONT. Invalid codes do not touch VRAM.
cmd_define_font
        ldd     mail+3
        bsr    ext_offset
        lbcs    gfx_bad
        bsr    ext_map
        ldu     #mail+5
        ifdef   NATIVE6309
* TFM decrements W until zero; W is the byte count.
        ldw     #32
        tfm     u+,x+
        else
        ldb     #32
ext_define_loop
        lda     ,u+
        sta     ,x+
        decb
        bne     ext_define_loop
        endc
        bsr    ext_unmap
        lbra    done

* Load a JIS glyph source. Normal glyphs retain hardware AFF6
* stream; external glyphs are copied into private scratch first.
* X/U may be clobbered; carry means invalid JIS.
font_select_jis
        clr     extflag
        pshs    d
        lbsr    ext_offset
        bcs     font_select_builtin
        leas    2,s
        bsr    ext_map
        ldu     #extbuf
        ifdef   NATIVE6309
* TFM decrements W until zero; W is the byte count.
        ldw     #32
        tfm     x+,u+
        else
        ldb     #32
ext_fetch_loop
        lda     ,x+
        sta     ,u+
        decb
        bne     ext_fetch_loop
        endc
        bsr    ext_unmap
        ldd     #extbuf
        std     extptr
        inc     extflag
        andcc   #$fe
        rts
font_select_builtin
        puls    d
        anda    #$7f
* FM-JWP uses 2120h as an empty full-width label cell.
* Stock E8D4 accepts column zero in the symbol group.
* Render this slot as a blank raster, including reverse video.
        cmpd    #$2120
        beq     font_select_blank
        lbsr    jis_selector
        bcs     font_select_fail
        std     $aff4
* Stock E868 is shared by E605 (34h console KANJI OUT) and
* F979 (28h READ FONT). The sentinel belongs to the font source,
* not to an individual consumer. Cache the first raster so the
* hardware selector is programmed only once per glyph.
* extflag: 0=ROM stream, 1=external, 2=cached ROM first row,
*          3=blank ROM sentinel. External data is never tested.
        ldd     $aff6
        cmpd    #1
        beq     font_select_blank
        std     extbuf
        lda     #2
        bra     font_select_mode
font_select_blank
        lda     #3
font_select_mode
        sta     extflag
        andcc   #$fe
font_select_fail
        rts
* Preserve X/U/Y (console renderer's address and row counter).
font_next_jis
        lda     extflag
        beq     font_next_rom
        cmpa    #1
        beq     font_next_external
        cmpa    #2
        beq     font_next_first
        clra
        clrb
        rts
font_next_first
        clr     extflag
        ldd     extbuf
        rts
font_next_rom
        ldd     $aff6
        rts
font_next_external
        pshs    x
        ldx     extptr
        ldd     ,x++
        stx     extptr
        puls    x,pc

cmd_read_font
* Stock F979: U=9F83, X=[9F84], A=[9F84], B=[9F83].
* Negative B selects JIS. Return raster over the request at +3.
        lda     mail+3
        bpl     font_read_ank_arg
        ldd     mail+4
        bsr    font_select_jis
        bcs     font_read_blank
        ldx     #mail+3
* The shared font source already handles the stock ROM sentinel.
        lda     extflag
        cmpa    #3
        beq     font_read_blank
        cmpa    #2
        bne     font_read_generic
        clr     extflag
        ldd     extbuf
        std     ,x++
        ldy     #15
font_read_rom
        ldd     $aff6
        std     ,x++
        leay    -1,y
        bne     font_read_rom
        lbra    done
font_read_generic
        ldb     #16
font_read_loop
        pshs    b
        bsr    font_next_jis
        std     ,x++
        puls    b
        decb
        bne     font_read_loop
        lbra    done
* Stock E868 invalid/unmapped glyph path returns a blank raster.
* In particular PRINT@ uses JIS 0000 for a full-width space.
* Do not leave the request or the preceding character in the reply.
font_read_blank
        ldx     #mail+3
        ldy     #16
        ldd     #0
font_read_blank_loop
        std     ,x++
        leay    -1,y
        bne     font_read_blank_loop
        lbra    done

* F985/F98D: mode 0 or 8 returns 8 rows; other nonnegative
* modes duplicate each row for 16 bytes. ANK code is at +4.
font_read_ank_arg
        clr     symdouble
        cmpa    #0
        beq     font_read_ank_code
        cmpa    #8
        beq     font_read_ank_code
        inc     symdouble
font_read_ank_code
        ldb     mail+4
font_read_ank
        bsr     ank_select
        ldu     #mail+3
        lda     #8
        sta     symrow
font_read_ank_loop
        ldx     symfont
        lda     ,x+
        ora     ,x+
        stx     symfont
        bsr     ank_reverse
        sta     ,u+
        tst     symdouble
        beq     font_read_ank_next
        sta     ,u+
font_read_ank_next
        dec     symrow
        bne     font_read_ank_loop
        lbra    done
* B=ANK code. Raw 8x16 font uses LSB-left raster bytes.
ank_select
        lda     #16
        mul
        addd    #ank_font
        std     symfont
        rts
* Reverse A's bit order; result A MSB-left, preserves X/U.
ank_reverse
        ldb     #8
        clr     symglyph+1
ank_reverse_loop
        lsra
        rol     symglyph+1
        decb
        bne     ank_reverse_loop
        lda     symglyph+1
        rts

* 19h ANK and 27h KANJI SYMBOL share the graphics raster loop.
* ANK uses byte codes, 8x8 base glyphs, flag bit7 doubles height.
* JIS uses 16x16 glyphs. Low two flags select quarter turns;
* +6/+7 are nonzero replication counts along source glyph axes.
cmd_ank_symbol
        clr     symtype
        bra     sym_setup
* 27h KANJI SYMBOL: F78A selects JIS words at +13, count +12.
* +3/+4 color/mode, +5 orientation/size flags, +6/+7 scaling,
* +8/+10 origin. No console metadata.
cmd_kanji_symbol
        lda     #1
        sta     symtype
sym_setup
        lda     mail+5
        sta     symflags
* Stock F7A1..F7AD masks orientation to low two bits. Other
* flag bits do not reject a SYMBOL request.
        lda     mail+6
        lbeq    gfx_bad
        sta     symsx
        lda     mail+7
        lbeq    gfx_bad
        sta     symsy
        clr     symdouble
        lda     #8
        sta     symwidth
        sta     symheight
        ldb     #115
        tst     symtype
        bne     sym_setup_kanji
        lda     symflags
        bpl     sym_count
        inc     symdouble
        lda     #16
        sta     symheight
        bra     sym_count
sym_setup_kanji
        lda     #16
        sta     symwidth
        sta     symheight
        ldb     #57
sym_count
        stb     symstep
        lda     mail+12
        cmpa    symstep
        lbhi    gfx_bad
        sta     symcount
        lbeq    done
        ldd     mail+3
        cmpb    #5
        lbhs    gfx_bad
        lbsr    gfx_set_mode
        ldd     mail+8
        cmpd    #639
        lbhi    gfx_bad
        std     symx
        ldd     mail+10
        cmpd    #399
        lbhi    gfx_bad
        std     symy
        ldx     #mail+13
        stx     symptr
* Source horizontal unit vector (dx,dy), vertical vector (rx,ry).
        lda     symflags
        anda    #3
        lsla
        lsla
        lsla
        ldx     #sym_vectors
        leax    a,x
        ldd     ,x++
        std     symdx
        ldd     ,x++
        std     symdy
        ldd     ,x++
        std     symrx
        ldd     ,x
        std     symry
* Glyph-to-glyph advance = width * X scale along horizontal vector.
        lda     symwidth
        ldb     symsx
        mul
        pshs    d
        ldd     symdx
        lbsr    sym_signed_advance
        std     symadvx
        ldd     symdy
        lbsr    sym_signed_advance
        std     symadvy
        leas    2,s
        clr     symfast
        lda     symflags
        anda    #3
        bne     sym_next
        inc     symfast
        lbsr    line_prepare_ops
sym_next
        ldx     symptr
        tst     symtype
        beq     sym_next_ank
        ldd     ,x++
        stx     symptr
* E868 returns a blank raster for an unmapped character.
* In a string this is a full-width space, not a command error.
* E8D3 masks bit 7 of the JIS high byte for ROM glyph lookup.
        lbsr    font_select_jis
        lbcs    sym_advance_glyph
        bra     sym_start_raster
sym_next_ank
        ldb     ,x+
        stx     symptr
        lbsr    ank_select
sym_start_raster
* Unrotated glyphs use a raster mask or scaled horizontal runs.
* Retain the general rotation path for all other orientations.
        tst     symfast
        beq    sym_start_general
        ldd     symx
        cmpd    #639
        lbhi    sym_advance_glyph
        ldd     symy
        cmpd    #399
        lbhi    sym_advance_glyph
        ldd     #199
        lda     displaygfx
        bita    #$40
        beq     sym_fast_low
        ldd     #399
        bra     sym_fast_limit
sym_fast_low
        ldd     #199
sym_fast_limit
        std     symlimit
        cmpd    symy
        lblo    sym_advance_glyph
        lda     symsx
        cmpa    #1
        bne    sym_start_general
        lda     symsy
        cmpa    #1
        bne    sym_start_general
        ldd     symx
        std     gx
        andb    #7
        stb     symshift
        ldd     symy
        std     gy
        lbsr    gfx_address
        stx     symaddr
* Limit the number of destination bytes to the end of this row.
        ldd     symx
        andb    #$f8
        subd    #640
        coma
        comb
        addd    #1
        lsra
        rorb
        lsra
        rorb
        lsra
        rorb
        cmpb    #3
        bls     sym_fast_count
        ldb     #3
sym_fast_count
        stb     symfastend
sym_start_general
        clr     symrowidx
        lda     symheight
        sta     symrow
* sympx/py are the first pixel of this source raster, advanced
* by symsy * vertical unit vector after each source row.
        ldd     symx
        std     sympx
        ldd     symy
        std     sympy
sym_raster
        tst     symtype
        bne     sym_raster_kanji
        tst     symdouble
        beq     sym_raster_ank_new
        lda     symrowidx
        bita    #1
        beq     sym_raster_ank_new
        lda     symrowbyte
        clrb
        bra     sym_raster_store
sym_raster_ank_new
        ldx     symfont
        lda     ,x+
        ora     ,x+
        stx     symfont
        lbsr    ank_reverse
        sta     symrowbyte
        clrb
        bra     sym_raster_store
sym_raster_kanji
        lbsr    font_next_jis
sym_raster_store
        std     symglyph
        tst     symfast
        lbeq    sym_general_raster
        lda     symsx
        cmpa    #1
        lbne    sym_scaled_raster
        lda     symsy
        cmpa    #1
        lbne    sym_scaled_raster
* 8/16-bit glyph -> at most three destination byte masks.
* Shift once per raster; zero source bits always transparent.
        ldd     sympy
        cmpd    symlimit
        lbhi    sym_advance_glyph
        ldd     symglyph
        clr     symtail
        tst     symshift
        beq     sym_fast_flush
        pshs    a
        lda     symshift
        sta     symrepX
        puls    a
sym_fast_shift
        ifdef   NATIVE6309
        lsrd
        else
        lsra
        rorb
        endc
        ror     symtail
        dec     symrepX
        bne     sym_fast_shift
sym_fast_flush
        std     symglyph
        ldx     symaddr
        stx     linepending
        sta     linebits
        lbsr    line_flush
        lda     symfastend
        cmpa    #1
        beq     sym_fast_nextrow
        ldd     symaddr
        addd    #1
        std     linepending
        lda     symglyph+1
        sta     linebits
        lbsr    line_flush
        lda     symfastend
        cmpa    #2
        beq     sym_fast_nextrow
        ldd     symaddr
        addd    #2
        std     linepending
        lda     symtail
        sta     linebits
        lbsr    line_flush
sym_fast_nextrow
        ldd     symaddr
        addd    #80
        std     symaddr
        ldd     sympy
        addd    #1
        std     sympy
        inc     symrowidx
        dec     symrow
        lbne    sym_raster
        lbra    sym_advance_glyph

* Unrotated scaled glyph: merge adjacent foreground source bits
* into one horizontal run and draw the replicated rectangle.
* Clip before calling fast_rectangle; it may modify gx/gy.
sym_scaled_raster
        ldd     sympy
        cmpd    symlimit
        lbhi    sym_advance_glyph
        ldd     sympx
        std     symrun
        lda     symwidth
        sta     symbitn
sym_scaled_next
        tst     symbitn
        beq    sym_scaled_nextrow
        ldd     symrun
        cmpd    #639
        bhi    sym_scaled_nextrow
        lsl     symglyph+1
        rol     symglyph
        bcs     sym_scaled_start
        dec     symbitn
        clra
        ldb     symsx
        addd    symrun
        std     symrun
        bra     sym_scaled_next
sym_scaled_start
        ldd     symrun
        std     fastleft
sym_scaled_more
        clra
        ldb     symsx
        addd    symrun
        std     symrun
        dec     symbitn
        beq     sym_scaled_draw
        tst     symglyph
        bpl     sym_scaled_draw
        lsl     symglyph+1
        rol     symglyph
        bra     sym_scaled_more
sym_scaled_draw
        subd    #1
        cmpd    #639
        bls     sym_scaled_right
        ldd     #639
sym_scaled_right
        std     fastright
        ldd     sympy
        std     fasttop
        clra
        ldb     symsy
        addd    sympy
        subd    #1
        cmpd    symlimit
        bls     sym_scaled_bottom
        ldd     symlimit
sym_scaled_bottom
        std     fastbottom
        lbsr    fast_rectangle
        bra    sym_scaled_next
sym_scaled_nextrow
        clra
        ldb     symsy
        addd    sympy
        std     sympy
        inc     symrowidx
        dec     symrow
        lbne    sym_raster
        bra    sym_advance_glyph
sym_general_raster
* gx/gy hold the current source pixel origin. The expanded pixel
* routine preserves them (including when completely clipped).
        ldd     sympx
        std     gx
        ldd     sympy
        std     gy
        lda     symwidth
        sta     symbitn
sym_pixel
        lsl     symglyph+1
        rol     symglyph
        bcc     sym_skip
        bsr    sym_plot_scaled
sym_skip
        lda     symsx
        sta     symrepX
sym_step_pixel
        ldd     gx
        addd    symdx
        std     gx
        ldd     gy
        addd    symdy
        std     gy
        dec     symrepX
        bne     sym_step_pixel
        dec     symbitn
        bne     sym_pixel
        lda     symsy
        sta     symrepY
sym_step_row
        ldd     sympx
        addd    symrx
        std     sympx
        ldd     sympy
        addd    symry
        std     sympy
        dec     symrepY
        bne     sym_step_row
        inc     symrowidx
        dec     symrow
        lbne     sym_raster
sym_advance_glyph
        ldd     symx
        addd    symadvx
        std     symx
        ldd     symy
        addd    symadvy
        std     symy
        dec     symcount
        lbne     sym_next
        lbra    done

* Plot a symsx by symsy block, rotating both axes. Preserve the
* source-pixel origin on stack, and each replicated row's origin.
sym_plot_scaled
        lda     symsx
        cmpa    #1
        bne     sym_plot_expand
        lda     symsy
        cmpa    #1
        lbeq    gfx_pixel
sym_plot_expand
        ldd     gx
        ldx     gy
        pshs    d,x
        lda     symsy
        sta     symrepY
sym_plot_row
        ldd     gx
        ldx     gy
        pshs    d,x
        lda     symsx
        sta     symrepX
sym_plot_pixel
        lbsr    gfx_pixel
        ldd     gx
        addd    symdx
        std     gx
        ldd     gy
        addd    symdy
        std     gy
        dec     symrepX
        bne     sym_plot_pixel
        puls    d,x
        addd    symrx
        std     gx
        tfr     x,d
        addd    symry
        std     gy
        dec     symrepY
        bne     sym_plot_row
        puls    d,x
        std     gx
        stx     gy
        rts
sym_signed_advance
        cmpd    #0
        beq     sym_advance_zero
        bmi     sym_advance_negative
        ldd     2,s
        rts
sym_advance_negative
        ldd     #0
        subd    2,s
sym_advance_zero
        rts
sym_vectors
        fdb     1,0,0,1
        fdb     0,-1,1,0
        fdb     -1,0,0,-1
        fdb     0,1,-1,0

cmd_kanji
        lda     ncols
        cmpa    #40
        beq     kanji_select
        lda     col
        cmpa    lastcol
        lbhs    done
kanji_select
        ldd     mail+3
        std     kanji_jis
        lbsr    font_select_jis
        lbcs    done
        lda     #$80
        sta     kdrawmode
        bsr     draw_kanji
        lbra    done

* Shared glyph renderer: kcode is selector, cursor stays unchanged.
draw_kanji
* Replacing an existing glyph at the same two cells overwrites
* all 32 graphics bytes anyway. Avoid a redundant erase pass.
        lda     row
        sta     krow
        lda     col
        sta     kcol
        lbsr    kanji_cell
        anda    #3
        cmpa    #1
        bne     kanji_clear_overlap
        ldd     kcount
        subd    #1
        std     kcount
        bra     kanji_clear_text
kanji_clear_overlap
        lbsr    erase_at_cursor
        lda     ncols
        cmpa    #40
        beq     kanji_clear_text
        inc     col
        lbsr    erase_at_cursor
        dec     col
kanji_clear_text
        lbsr    cell_address
        clra
        ldb     #$40
        tst     kdrawmode
        beq     kanji_mark_left
        orb     #$10
kanji_mark_left
        std     ,x++
        lda     ncols
        cmpa    #40
        beq     kanji_mark_done
        cmpx    #$9000
        blo     kanji_mark_right
        ldx     #$8000
kanji_mark_right
        clra
        orb     #$80
        std     ,x
kanji_mark_done
        ldd     col
        sta     kcol
        stb     krow
kanji_metadata_done
        lbsr    kanji_code_store
        ldd     kcount
        addd    #1
        std     kcount
        lda     attr
        lbsr    kanji_plane_control
        lbsr    graphics_address
        ldy     #16
* Last raster at X+1200, second byte at X+1201. No wrap
* when X <= 7B4Eh. Use a tight word-store loop in that case.
        cmpx    #$7b4e
        bhi    kanji_wrapped
        lda     attr
        bita    #8
        bne     kanji_fast_reverse_select
        lda     extflag
        cmpa    #2
        bne     kanji_fast_normal
        clr     extflag
        ldd     extbuf
        bra     kanji_fast_rom_store
kanji_fast_rom
        ldd     $aff6
kanji_fast_rom_store
        std     ,x
        leax    80,x
        leay    -1,y
        bne     kanji_fast_rom
        rts
kanji_fast_normal
        lbsr    font_next_jis
        std     ,x
        leax    80,x
        leay    -1,y
        bne     kanji_fast_normal
        rts
kanji_fast_reverse_select
        lda     extflag
        cmpa    #2
        bne     kanji_fast_reverse
        clr     extflag
        ldd     extbuf
        bra     kanji_fast_reverse_rom_store
kanji_fast_reverse_rom
        ldd     $aff6
kanji_fast_reverse_rom_store
        ifdef   NATIVE6309
        comd
        else
        coma
        comb
        endc
        std     ,x
        leax    80,x
        leay    -1,y
        bne     kanji_fast_reverse_rom
        rts
kanji_fast_reverse
        lbsr    font_next_jis
        ifdef   NATIVE6309
        comd
        else
        coma
        comb
        endc
        std     ,x
        leax    80,x
        leay    -1,y
        bne     kanji_fast_reverse
        rts
kanji_wrapped
        lda     attr
        bita    #8
        bne    kanji_reverse
* Separate loops avoid an attribute test and stack traffic per raster.
kanji_raster
        lbsr    font_next_jis
        sta     ,x+
        cmpx    #$8000
        blo     kanji_raster_right
        ldx     #0
kanji_raster_right
        stb     ,x
        leax    79,x
        tfr     x,d
        anda    #$7f
        tfr     d,x
        leay    -1,y
        bne     kanji_raster
        rts
kanji_reverse
        lbsr    font_next_jis
        ifdef   NATIVE6309
        comd
        else
        coma
        comb
        endc
        sta     ,x+
        cmpx    #$8000
        blo     kanji_reverse_right
        ldx     #0
kanji_reverse_right
        stb     ,x
        leax    79,x
        tfr     x,d
        anda    #$7f
        tfr     d,x
        leay    -1,y
        bne     kanji_reverse
        rts

* 37h primary and auxiliary selectors, stock EAF9..EB41.
cmd_sjis
* EAF4..EB42: 0 disables, 1 enables the native JIS prefix,
* FF selects Shift-JIS stream and JIS prefix. Other selectors
* leave the previous primary mode intact.
        lda     mail+5
        beq     sj_aux_input_clear
        cmpa    #1
        bne     sj_mode_primary
        lda     sjaux
        ora     #1
        bra     sj_aux_input_store
sj_aux_input_clear
        lda     sjaux
        anda    #$fe
sj_aux_input_store
        sta     sjaux
sj_mode_primary
        lda     mail+3
        beq     sj_mode_native
        cmpa    #1
        beq     sj_mode_native
        cmpa    #$ff
        bne     sj_mode_done
        sta     sjmode
        clr     sjlead
        lda     mail+4
        beq     sj_aux_lead_clear
        cmpa    #$ff
        bne     sj_mode_done
        lda     sjaux
        ora     #$40
        bra     sj_aux_lead_store
sj_aux_lead_clear
        lda     sjaux
        anda    #$bf
sj_aux_lead_store
        sta     sjaux
        bra     sj_mode_done
sj_mode_native
        sta     sjmode
        clr     sjlead
        clr     sjkey_pending
sj_mode_done
        lbsr    pf_display
        lbra    done

* Return selector D, carry set for unsupported JIS codes.
* Table groups follow the compatible font generator, including A16.
jis_selector
        cmpa    #$21
        lblo    jis_bad
        cmpa    #$73
        bhi    jis_bad
        cmpb    #$21
        blo    jis_bad
        cmpb    #$7e
        bhi    jis_bad
        suba    #$20
        subb    #$20
        cmpa    #8
        blo    jis_symbols
        cmpa    #16
        blo    jis_bad
        cmpa    #48
        blo    jis_first
* Second level: group = 3*((ku-48)/16) + ten/32.
        pshs    d
        suba    #48
        lsra
        lsra
        lsra
        lsra
        ldb     #3
        mul
        lda     1,s
        lsra
        lsra
        lsra
        lsra
        lsra
        pshs    b
        adda    ,s+
        lsla
        bita    #$10
        beq     jis_second_normal
        lda     #$1d
        bra     jis_second_base
jis_second_normal
        anda    #$0e
        ora     #$10
jis_second_base
        clrb
        bra     jis_add_offset
jis_first
        pshs    d
        lda     1,s
        lsra
        lsra
        lsra
        lsra
        lsra
        lsla
        adda    #4
        ldb     ,s
        cmpb    #32
        blo     jis_first_base
        adda    #6
jis_first_base
        clrb
        bra     jis_add_offset
jis_symbols
        pshs    d
        lda     1,s
        lsra
        lsra
        lsra
        lsra
        lsra
        ldx     #symbol_bases
        lda     a,x
        clrb
jis_add_offset
        pshs    d
        lda     2,s
        anda    #15
        ldb     #32
        mul
        addd    ,s++
        pshs    d
        ldb     3,s
        andb    #31
        clra
        addd    ,s++
        leas    2,s
        andcc   #$fe
        rts
jis_bad
        orcc    #1
        rts
symbol_bases
        fcb     0,2,1

* Text cell is the ownership marker: zero character, bit6 set,
* bit7 right half, bit4 pending direct placeholder. Return A in
* legacy normalized form (1/2, bit7 pending), X points to cell.
kanji_cell
        lda     krow
        ldb     ncols
        mul
        addb    kcol
        adca    #0
        lslb
        rola
        addd    start
        anda    #$0f
        ora     #$80
        tfr     d,x
        clra
        tst     ,x
        bne     kanji_cell_done
        ldb     1,x
        bitb    #$40
        beq     kanji_cell_done
        lda     #1
        bitb    #$80
        beq     kanji_cell_pending
        inca
kanji_cell_pending
        bitb    #$10
        beq     kanji_cell_done
        ora     #$80
kanji_cell_done
        rts
* 40 buckets per metadata row. For 80 columns floor(col/2)
* is unique among nonoverlapping two-cell glyph leads: their
* columns differ by at least two. In 40 columns use col itself.
* Retain the row ring for the JIS records; no per-cell RAM map.
kanji_code_address
        lda     krow
        adda    maprow
        cmpa    nrows
        blo     kanji_code_row
        suba    nrows
kanji_code_row
        ldb     #120
        mul
        pshs    d
        ldb     kcol
        lda     ncols
        cmpa    #40
        beq     kanji_code_col
        lsrb
kanji_code_col
        lda     #3
        mul
        addd    ,s++
        addd    #kcodes
        tfr     d,x
        rts
kanji_code_store
        pshs    d,x,y,u
        bsr    kanji_code_address
        ldd     kanji_jis
        std     ,x
        lda     attr
        sta     2,x
        puls    d,x,y,u,pc
kanji_code_read
        pshs    x,y,u
        bsr    kanji_code_address
        lda     2,x
        sta     ct_kattr
        ldd     ,x
        puls    x,y,u,pc

* Preserve graphics planes outside the active plane mask.
* A = color; AFE1 bits 3..5 inhibit writes to inactive planes.
kanji_plane_control
        anda    activegfx
        anda    #7
        pshs    a
        lda     activegfx
        coma
        anda    #7
        lsla
        lsla
        lsla
        ora     ,s+
        sta     $afe1
        rts
graphics_address
        lbsr    graphics_row_stride
        lda     krow
        lbsr    region_graphics_offset
* Hardware AFE8/9 already applies the active page origin.
        addb    kcol
        adca    #0
        pshs    a
        lda     ncols
        cmpa    #40
        puls    a
        bne     kanji_address_ready
        addb    kcol
        adca    #0
kanji_address_ready
        anda    #$7f
        tfr     d,x
        rts
erase_at_cursor
        lda     row
        sta     krow
        lda     col
        sta     kcol
        bra     erase_one
* Clear both halves of any Kanji touched by a single-cell operation.
erase_one
        pshs    d,x,y,u
        lbsr    kanji_cell
        anda    #3
        beq    erase_one_done
        cmpa    #2
        bne     erase_pair
        dec     kcol
        lbsr    kanji_cell
erase_pair
        clr     1,x
        lda     ncols
        cmpa    #40
        beq     erase_metadata_done
        leax    2,x
        cmpx    #$9000
        blo     erase_marker_right
        ldx     #$8000
erase_marker_right
        clr     1,x
erase_metadata_done
        ldd     kcount
        subd    #1
        std     kcount
        bsr    graphics_address
        clra
        bsr    kanji_plane_control
        ldy     #16
erase_raster
        clra
        clrb
        sta     ,x+
        cmpx    #$8000
        blo     erase_right
        ldx     #0
erase_right
        stb     ,x
        leax    79,x
        tfr     x,d
        anda    #$7f
        tfr     d,x
        leay    -1,y
        bne     erase_raster
* Both text cells were transparent blank cells; no stale glyph remains.
erase_one_done
        puls    d,x,y,u,pc
erase_range
        tfr     d,u
range_loop
        cmpu    #0
        beq     range_done
        ldd     kcount
        beq     range_done
        lda     kcol
        pshs    a
        bsr    erase_one
        puls    a
        inca
        cmpa    ncols
        blo     range_next
        clra
        inc     krow
range_next
        sta     kcol
        leau    -1,u
        bra     range_loop
range_done
        rts

scroll_kanji
* Stock D3A0..D3DC: full-screen hardware text scroll (flag 6)
* without graphics coupling (flag 14) leaves graphics stationary.
* Retain the legacy coupled policy for other console configurations.
        lda     conflags+1
        bita    #$40
        beq     scroll_coupled
        lda     conflags
        bita    #$40
        bne     scroll_coupled
        lbra    forget_kanji_map
scroll_coupled
        ldd     kcount
        beq     scroll_map_origin
* Retire the old top row before advancing either graphics or map origin.
* Its cleared metadata becomes the new bottom row.
        clr     krow
        clr     kcol
        clra
        ldb     ncols
        bsr    erase_range
scroll_map_origin
        inc     maprow
        lda     maprow
        cmpa    nrows
        blo     scroll_gstart
        clr     maprow
scroll_gstart
        lbsr    graphics_row_stride
        lda     activegfx
        lbsr    gfx_origin_index
        ldd     ,x
        addd    region_rbytes
        std     ,x
        lbra    sync_active_origin
clear_kanji
        ldd     kcount
        beq     clear_gstart
        clr     krow
        clr     kcol
        lda     ncols
        ldb     nrows
        mul
        bsr    erase_range
clear_gstart
        clr     maprow
        lda     activegfx
        lbsr    gfx_origin_index
        ldd     #0
        std     ,x
        lbra    sync_active_origin

* Stock console flag 12 (DP+50 bit 4 at E3D6) enables keyboard
* SUB EVENT notification. E3FB sets event type 08; CB6A/CB6D
* publish type and two data bytes, CB70 reads AFE7. CB5B polls AFF3.
* Keep the existing raw FIFO as the producer queue in both modes.
* AFF3 itself can reassert ATTENTION, so read it only with an event
* outstanding. Do not overwrite event data until bit 7 acknowledges it.
* Blocking GET and GET KEY also allow timer/PF events and ACKs.
* Never consume normal cooked input here; flag 12 was rejected
* at entry to both blocking commands.
service_blocked_events
        tst     eventbusy
        bne     service_key_event
        tst     timer_events
        bne     service_key_event
        tst     pen_pending
        bne     service_key_event
        lda     pf_irq_head
        cmpa    pf_irq_tail
        bne     service_key_event
        rts

service_key_event
* ACK handling is shared by timer and keyboard, independent of
* console flag 12. Timer events are collected as one bit mask.
        tst     eventbusy
        beq     service_timer_event
        lda     $aff3
        bita    #$80
        lbeq     service_key_done
        clr     eventbusy
service_timer_event
        lda     end_pending
        beq     service_timer_only
        ldb     end_pending+1
        std     $aff1
        clr     end_pending
        lda     #1
        bra    service_event_publish
service_timer_only
        com     timer_lock
        lda     timer_events
        clr     timer_events
        clr     timer_lock
        tsta
        beq     service_key_check
* Stock CB6D stores X as event data; the timer path does not
* define a stable payload. Use zero for the two unused bytes.
        clr     $aff1
        clr     $aff2
        bra     service_event_publish
service_key_check
* Publish the newest pending pen position, never overwrite an
* unacknowledged event. Snapshot and clear atomically against FIRQ.
        pshs    cc
        orcc    #$40
        tst     pen_pending
        beq     service_pen_empty
        ldd     pen_xy
        std     $aff1
        clr     pen_pending
        puls    cc
        lda     #4
        bra     service_event_publish
service_pen_empty
        puls    cc
* E3EE..E400: interrupt PF uses event 08 and raw D as payload,
* regardless of console flag 12. Queue separate from cooked input.
        lda     pf_irq_head
        cmpa    pf_irq_tail
        beq     service_cooked_event
        ldx     #pf_irq_fifo
        ldb     a,x
        inca
        anda    #$1f
        sta     pf_irq_head
        lda     #1
        std     $aff1
        lda     #8
        bra     service_event_publish
service_cooked_event
* Raw keyboard allocation excludes the ordinary cooked consumer.
* Dedicated PF events above remain independent of this gate.
        tst     keyalloc
        bne     service_key_done
        lda     conflags
        bita    #$10
        beq     service_key_done
service_key_next
* Stock E3DA calls the same E2B7 wire decoder as 29h.
* Do not depend on the last mailbox command being 29h.
        lbsr    cooked_dequeue_wire
        cmpa    #$80
        beq     service_key_done
* Translated cooked key: FD21 flags=0, FD22 character.
        tsta
        bne     service_key_next
        std     $aff1
        lda     #8
service_event_publish
        sta     $aff0
        inc     eventbusy
        tst     $afe7
service_key_done
        rts

* AFE4 is read-clear: handle both sources from the same sample.
firq
        pshs    d,x
        lda     firqreg
        bita    #$80
        beq     firq_key
        pshs    a
        lda     conflags
        bita    #8
        beq     firq_pen_done
        lbsr    pen_coordinates
        std     pen_xy
        lda     #1
        sta     pen_pending
firq_pen_done
        puls    a
firq_key
        bita    #1
        beq     firq_done
        ldd     keyreg
        bita    #2
        bne     firq_done
        bsr     pf_interrupt_key
        bcs     firq_done
        bsr     queue_key
firq_done
        puls    d,x
        rti
queue_key
        pshs    d
        lda     tail
        inca
        anda    #$3f
        cmpa    head
        beq     queue_full
        ldx     #fifo
        ldb     tail
        lslb
        leax    b,x
        sta     tail
        puls    d
        std     ,x
        rts
queue_full
        puls    d,pc
* FIRQ diverts interrupt-enabled PFs before the ordinary raw FIFO.
* Preserve D for non-interrupt keys. Overflow drops the newest event,
* matching the existing bounded raw queue policy.
pf_interrupt_key
        pshs    d
        cmpa    #1
        bne     pf_interrupt_no
        bitb    #$10
        bne     pf_interrupt_no
        andb    #$0f
        lbsr    pf_slot
        bcs     pf_interrupt_no
        tst     ,x
        bpl     pf_interrupt_no
        puls    d
        pshs    b
        lda     pf_irq_tail
        inca
        anda    #$1f
        cmpa    pf_irq_head
        beq     pf_interrupt_full
        ldx     #pf_irq_fifo
        ldb     pf_irq_tail
        leax    b,x
        puls    b
        stb     ,x
        sta     pf_irq_tail
        orcc    #1
        rts
pf_interrupt_full
        leas    1,s
        orcc    #1
        rts
pf_interrupt_no
        puls    d
        andcc   #$fe
        rts
irq
        tst     $afe5
        rti
nmi
        tst     kbd_init_ticks
        beq     nmi_key_init_done
        dec     kbd_init_ticks
nmi_key_init_done
        tst     timer_lock
        beq     timer_nmi_ready
        inc     timer_pending
        rti
timer_nmi_ready
* NMI saves the full CPU frame; only use common 6809 registers.
        bsr     timer_tick
timer_nmi_pending
        tst     timer_pending
        beq     timer_nmi_done
        dec     timer_pending
        bsr     timer_tick
        bra     timer_nmi_pending
timer_nmi_done
* Stock E57C draws the clock inside the NMI service, not only
* while READY. All timer updates are complete before rendering.
        lda     clock_flags
        cmpa    #3
        bne     timer_nmi_return
        lbsr    service_clock
timer_nmi_return
        rti
* E510..E57C: hour/minute/second/tick, increment from low end.
* Stock E524 BLO: reset fields at or above their limit.
timer_tick
        ldx     #timer_state+5
        ldu     #timer_limits
        ldb     #4
timer_tick_carry
        inc     ,-x
        lda     ,x
        cmpa    ,u+
        blo     timer_alarm
        clr     ,x
        lda     clock_flags
        ora     #2
        sta     clock_flags
        decb
        bne     timer_tick_carry
        lda     timer_state
        bita    #8
        beq     timer_alarm
        lda     timer_events
        ora     #$40
        sta     timer_events
timer_alarm
        lda     timer_state
        bita    #1
        beq     timer_down
        ldd     timer_state+1
        cmpd    timer_state+5
        bne     timer_down
        ldd     timer_state+3
        cmpd    timer_state+7
        bne     timer_down
        lda     timer_events
        ora     #$10
        sta     timer_events
timer_down
* Always decrement the 32-bit binary count, including zero -> FFFFFFFF.
        ldd     timer_state+11
        subd    #1
        std     timer_state+11
        bcc     timer_down_check
        ldd     timer_state+9
        subd    #1
        std     timer_state+9
        rts
timer_down_check
        cmpd    #0
        bne     timer_tick_done
        ldd     timer_state+9
        bne     timer_tick_done
        ldd     timer_state+13
        std     timer_state+9
        ldd     timer_state+15
        std     timer_state+11
        lda     timer_state
        bita    #2
        beq     timer_tick_done
        ldb     timer_events
        orb     #$20
        stb     timer_events
        bita    #4
        beq     timer_tick_done
        eora    #2
        sta     timer_state
timer_tick_done
        rts
timer_limits
        fcb     50,60,60,24
unused
        rti
crtc_init
* Stock 80x25, 400-line CRTC timing (CDD7h and CDE9h tables).
* R9 must be 15: the Japanese CP/M-86 loader selects raster 15.
        fcb     $35,$28,$2c,$04,$1a,$08,$19,$19,$00,$0f
* Full-height blinking cursor (16 rasters per 80x25 character).
        fcb     $40,$0f,0,0,0,0
rom_payload_end
* Versioned opt-in idle hint, separate from the ANK metadata.
* The firmware does not require emulator support for this hint.
* Negative fill is a build-time error if firmware exceeds its budget.
        fill    $ff,$efe0-*
        fcc     "FM11I1"
        fdb     idle_wait
* Fixed data-only area, loaded from configured ANK image by the
* emulator or patched into the ROM file before physical use.
        fcc     "FM11ANK1"
ank_font
        fill    0,$1000
        fill    $ff,$fff0-*
        fdb     unused     * 6309 illegal-instruction/divide trap
        fdb     unused,unused,firq,irq,unused,nmi,reset
