# Compatible Display Sub System

Independent MC6809 firmware, 20 KiB at B000–FFFF. Build with lwasm
through the normal CMake build. Select build/roms/compatible/display6809.bin
with the emulator's --rom option. No proprietary ROM or HLE is required.

## Current implementation

Common MC6809/native HD6309 source supports 40/80 columns, 20/25 rows,
ANK and JIS console output, keyboard/PF, timers, console regions and
character transfers, and graphics including LINE, PAINT, SYMBOL and
GET/PUT. All 56 commands in the current inventory have handlers; many
remain partial and light pen is idle-only. See SUBSYSTEM-STATUS.md for
exact status and limitations. Use [display_cpu] cpu = 6309 with the
native ROM. No new emulator-side graphics acceleration is used.

Private memory layout (inclusive ranges):

| Range | Bytes | Use |
|---|---:|---|
| 9000..91FF | 512 | DP, raw FIFO, graphics/timer scratch |
| 9200..92E1 | 226 | Persistent PF/console state |
| 92E2 | 1 | Keyboard recognition NMI countdown |
| 92E3..92FF | 29 | Free |
| 9300..94FF | 512 | Executable kernel cache (max 37 bytes currently) |
| 9500..9DFF | 2304 | Shared foreground workspace, 576 PAINT seeds |
| 9E00..9E0F | 16 | S-stack guard |
| 9E10..9F5F | 336 | Descending S stack |
| 9F60..9F7F | 32 | Reserved |
| 9F80..9FFF | 128 | Shared mailbox |
| A100..ACB7 | 3000 | JIS and attribute records, emulator backing RAM only |

Text ownership: zero character with attribute 40h/C0h marks a Kanji
lead/trail, bit4 marks a pending direct placeholder; 40-column glyphs
use one cell. JIS records contain two code bytes and original attribute,
40 buckets per row, indexed by column (40-column) or floor(column/2)
(80-column), with a row ring for scrolling. No independent kmap.

Drawing kernels are compiled once for active plane mask, color and
logical mode, cached in normal RAM and executed by the sub-CPU. Patterned
axes select a plane once per span; equal-byte horizontal patterns use
native word operations where available. MASK GET/PUT process a continuous
MSB-first bit stream with byte fast paths, residual bits through 64h,
and shared alignment/compiled drawing operations. Plain planar 1D/1E
retain their existing packed-row implementation. PAINT uses a bounded
scanline seed stack, shared with foreground editor, line masks, GET
predicates, color change and row-copy buffers. No interrupt uses these
buffers, and non-continuation dispatch abandons pending transfers.

The user verified RAM-5 build, tests and guest operation, and reported
a dramatic stacked-graph improvement after the RAM-4 block-transfer
change. Exact stock ABI and cycle equivalence, physical hardware support
and arbitrary guest machine-code stack safety are not claimed.

## Keyboard power-on recognition

Both the original and compatible ROM use the same emulated keyboard
hardware protocol. The first AFE0 write after reset enables NMI and
schedules one recognition word 0050h ahead of any queued host input.
The periodic keyboard/NMI service publishes it at AFEC/AFED and
asserts AFE4 bit 0. No ROM identity check or ordinary P-key filtering
is involved.

The original AD2+ ROM analysis found the expected D=0050h in the
startup routine at CA1Dh..CA50h, with a 100-tick timeout and shared
error records at 9F83h, 9F93h and 9FA3h. The compatible ROM previously
sampled AFE4 once; unlimited CPU pacing could finish graphics
initialization before the first real-time NMI and leak P to the guest.

Current compatible firmware keeps FIRQ masked until recognition is
complete. It waits for the keyboard response, decrementing a private
countdown at 92E2h on each 50 Hz NMI, up to 100 ticks (about two seconds).
0050h is consumed without entering the raw FIFO. 0051h..0053h report
errors 01h..03h. A missing response reports FFh. Other early make events
are preserved and release events ignored; this differs from the
stock invalid-code error-04h path. Errors set bit 6 of 9F83h/9F93h/9FA3h
and store the code at 9F90h/9FA0h/9FB0h. A subsequent reset clears
these startup records. Both success and failure proceed to READY
and ordinary FIRQ service.

The emulator models a connected keyboard; no user-facing disconnect
option is provided. The regression harness drains or substitutes the
recognition word to test timeout and error paths. Tests cover both
6809 and native 6309 builds, normal and unlimited-speed startup,
actual P input after recognition and recovery after failed recognition.
The user confirmed all tests and maximum-speed OS startup without
spurious P after the correction.

## Real-time idle hint

Ordinary command idle uses the emulated AFE0 READY wait boundary for
both original and compatible ROMs. HALT and interrupt events release
that wait according to the hardware model. The compatible firmware
exports FM11I1 metadata at EFE0h..EFE7h for outstanding FD04 ACK
polling only. `idle = auto` enables the optional ACK optimization;
`idle = off` disables it without disabling READY waiting. Original
ROMs do not use speculative idle suspension. See the
[developer guide](../../docs/DEVELOPMENT.md#cpu-speed-and-idle-settings).

## Historical implementation notes

The following sections record the original implementation stages;
old memory addresses, command coverage and limitations are historical.
For present behavior use the current section above and SUBSYSTEM-STATUS.md.

## K-1 Kanji

Command 34h uses mailbox +3/+4 as JIS78 code, draws two cells at the
current cursor without moving it. Both font banks use the existing
compatible generator layout. Color and reverse are supported; blink
and intensity for graphics glyphs are not. Invalid ranges and column
79 are ignored. The second bank must be installed for level-2 glyphs.

The compatible main ROMs now use the stock FDA0 values F3h (6809)
and FFh (8088). The sub-ROM does not change main CPU layer gating.
Applications may select the layers via FDA0.
Use 400-line presentation; 200-line conversion remains deferred. The firmware owns the graphics region
used by console Kanji; arbitrary overlapping graphics are not preserved.
Text and graphics rings scroll independently; a circular 2000-byte
cell map tracks glyph halves, avoiding metadata packing overhead.

## K-2 Shift-JIS stream

Command 37h with +3=FFh enables Shift-JIS decoding in command 12h;
+3=00h or 01h disables it. Mode changes discard an incomplete pair.
The +4/+5 auxiliary modes are not implemented. Native control argument
states take priority over Shift-JIS detection. Lead ranges are 81–9F
and E0–EF; valid trails are 40–FC excluding 7F. Half-width Kana remain
ANK. An invalid trail discards the pending lead and is reprocessed.
Unsupported JIS rows are ignored. Stream glyphs advance two cells,
wrapping before drawing at column 79, and scrolling as needed. Direct
command 34h still does not advance the cursor. Layer enable remains
main-CPU controlled; NitrOS-9 kanjitest uses FDA0=0Dh.

## OPT-1 common 6809 optimizations

The 25-row metadata ring advances its row origin on scroll; retiring
old top-row glyphs clears their entries before reuse. No 1920-byte
metadata copy is necessary. A ROM row-offset table replaces MUL for
text cell addresses. The last programmed CRTC cursor address is cached,
so non-moving commands skip redundant I/O. Graphics reset is unrolled
four ways; normal and reverse glyph loops test attributes only once.
Private state uses DP=90h with explicit SETDP. External ABI and main
CPU layer gating are unchanged. Regression coverage includes 52 scrolls,
glyph retirement, overwriting after ring wrap, and reverse glyph rasters.

## Stock boot ROM interoperability

The 6809 stock ROM at 57D8–57F1 releases HALT without installing a
command before jumping to IPL at 0400. Poll AFE0 bit 0 and reassert
READY for an empty mailbox, preserving its other bytes. Both stock
boot ROMs use command 03h: count at +3 and bytes at +4. The independent
implementation feeds the existing character parser and bounds the
count to the mailbox capacity (124 bytes). Stock-ROM-only escape
sequences are not all implemented. Boot with actual stock ROMs still
requires integration verification.

ESC . consumes two raw bytes for cursor shape: CRTC R10 = first & 7Fh,
R11 = second & 1Fh. The stock 6809 Loading message uses 40h,13h;
the default 40h,0Fh remains unchanged until an explicit shape command.

## OPT-2 native HD6309 variant

CMake builds display6809.bin and display6309.bin from the same source.
The second uses --6309 --define=NATIVE6309=1 and LDMD #1 at reset.
Set [display_cpu] cpu = 6309 and select display6309.bin as rom (or use
--rom with that configuration). Never run the native ROM on MC6809.
The main CPU type is independent. Both ROMs have the same mailbox ABI.
Native paths use Q stores for RAM/graphics initialization and paired
text cells, W for column arithmetic, COMD for reverse glyphs, and word
stores for graphics raster pairs except at the 32 KiB boundary.
FIRQ remains short and preserves D/X; it does not modify W. Native
IRQ/NMI full frames are handled by hardware/RTI. TFM is unnecessary
because OPT-1 removed metadata copying. Both CTests run the same cases;
the native test also checks MD bit 0. Speedup remains to be measured.

## Legacy CP/M console extensions

0Bh copies ten bytes from mailbox +3 into the 80-column horizontal tab
bitmap (MSB first). ESC 1 enables custom tabs and sets the current stop,
ESC 2 clears it, ESC 3 restores regular tabs. 29h ordinary input returns
ASCII in +3 and 1 in +4, or 80h/00h when no character is available.
2Dh remains raw flags/code. 29h bit 0 requests waiting and bit 1 clears
the queue before reading. Bit 2 selects status/peek modes (see F-BASIC notes below).
PF expansion is not implemented. Extended raw events are skipped in ordinary input.

## Cursor control compatibility

Stock ROM inspection: ESC . (D63Eh) stores the two masked shape bytes
(7Fh,1Fh); CD3Eh programs R10/R11, forcing R10=20h when console
flag bit 0 (low byte) is clear. A set bit enables the cursor. Command 0Ch (CDFBh) replaces both flag
bytes; 0Eh (CE3Eh) clears and 0Fh (CE33h) sets a numbered bit.
The compatible ROM now preserves requested shape independently from
visibility and implements these flag commands. High-byte bit 3 maps
to AFE0 bit 4. Other flag effects, including the alternate console
control table selected by high-byte bit 0, are not yet implemented.
The default full-height shape is unchanged. Tests exercise the CP/M-80
banner suffix ESC . 67h 07h via command 03h, hide/show, and changing
shape while hidden. The exact cause of the reported full block on a
real CP/M boot remains to be confirmed by integration testing.

Correction: stock CD3Eh reads DP+51h, tests bit 0, and uses BNE
at CD44h to skip LDB #20h. Thus 06D3h (the CP/M-80 flag word)
permits cursor display. Regression checks that exact word.

## Counted console output continuation

Command 03h accepts up to 124 bytes in mailbox +4..+7Fh, with count
at +3. If +1 bit 7 is set, a further block is expected as command 64h.
The independent ROM now accepts these continuation blocks and retains
its stream parser state across them. A 64h request without a preceding
open stream returns 46h. The distributed CP/M-80 image's BIOS (file
offset 312Bh onward) uses this protocol for the 171-byte boot banner:
124 bytes in 03h and 47 bytes in 64h. The final four bytes specify
ESC . 67h 07h; the previous implementation lost the second block.
Regression coverage includes 124+47 bytes, an ESC split across blocks,
and a continuation without an open stream.

## EXT-3A asynchronous keyboard events

Stock ROM binary (v128 SubRom.h, also matches supplied display6809.bin):
CDFBh/CE33h/CE3Eh implement console flag commands 0C/0F/0E;
E3D6 tests DP+50 bit 4 (console flag 12). The keyboard event path
at E3F8..E3FF selects type 08h and enters CB39h. CB6Ah writes AFF0,
CB6Dh stores the two-byte payload at AFF1/AFF2, CB70h reads AFE7.
CB5Bh polls AFF3 for acknowledgement. Japanese CP/M-86 CPM.SYS file
offset 7920h issues 0Eh/0Fh with argument 0Ch; its handler at 7557h
reads FD04, FD20, FD22, FD21, writes FD04 and issues PIC EOI. At
75E4h it queues DH (FD22) when type bit 3 is set and FD21 bit 0 clear.

The independent implementation uses the existing FIRQ FIFO and a
nonblocking foreground event service. Flag 12 selects asynchronous
ordinary-character delivery (08h,00h,char) instead of polling.
AFF3 bit 7 releases the outstanding event; no new payload overwrites
it before ACK. 0C, 0E and 0F all update the same flag word. Extended
keys/PF expansion and other event types are not implemented in this
mode. This is an ordinary-character subset, not a complete clone of
the stock keyboard driver. Tests cover flag transitions, two queued
characters, event stability before ACK, and return to polling, using
both MC6809 and HD6309 builds. Japanese CP/M-86 boot and keyboard input with the compatible ROM
have since been confirmed by the user.

### Attention retry race (Japanese CP/M-86)

CPM.SYS file offsets 7560h..7566h read FD04 and branch to 75DAh
if ATTENTION bit 0 is clear. The normal path reads FD20, FD22, FD21,
writes FD04 at 757Dh and issues PIC EOI at 7580h. AFF3 in reference
v128 reasserts ATTENTION when neither ACK nor pending status is set.
In the Linux threaded emulator this permits a retry between FD04 read
and write, producing a second edge in the 8259 IRR which survives ACK.
The shared-board handshake now serializes the event state and marks
an ATTENTION read as claimed until FD04 write ACK. AFF3 retry is inhibited
in that window only. This is an explicit emulator synchronization refinement
of the reference model, not a verified physical hardware rule. AFE7 still
starts a new event, and AFF3 retains its retry behavior outside the claimed
window. The PIC regression interleaves polling with the guest ISR sequence.

## EXT-3B direct JIS graphics and CP/M-86 cursor placeholders

The Japanese CP/M-86 image contains a Shift-JIS banner at CPM.SYS file
offset 9109h. Its own console code at 29C4h parses lead/trail bytes,
2FEAh converts to JIS, and 30EDh..3117h sends command 34h with BH/BL
in mailbox +3/+4. The direct drawing path at 2F19h..2F6Ch sends two
ordinary characters after the glyph to advance the cursor; the normal
placeholder is 20h and the reverse placeholder is 87h (2C53h/2C61h).
Stock display ROM dispatch range 33h..37h points command 34h to E5D5h;
that routine draws graphics independently of the subsequent ANK output.
The compatible ROM previously erased a glyph on any printable overwrite,
including those placeholders. It now marks direct JIS glyphs separately
from Shift-JIS stream glyphs in the existing cell metadata. Normal space
or reverse 87h on a direct glyph leaves its raster data intact and advances
one cell with transparent text. Non-placeholder overwrite, clear and scroll
retirement retain the existing compatible console policy. This is a focused
compatibility fix, not a complete replication of stock text/graphics
interaction or every Japanese console command. Tests reproduce the CP/M
output sequence, full-width F (JIS 2346h), adjacent glyphs, reverse
placeholders, ordinary overwrite and stream glyph erase. The user subsequently confirmed the full-width Japanese CP/M-86
boot banner.

### EXT-3B: actual boot banner selection (command 24h)

The supplied Japanese CP/M-86 V1.1L3.0 D88, with sectors ordered by R,
contains the loader at raw offset 1400h. At raw 1600h..164Dh it sends
command 24h through its subsystem call (three result bytes), tests
result byte FC83 bits 5 and 6 and sets 0040:0017 and 0040:0016.
CPM.SYS file offsets 878Dh..87BEh choose between the full-width banner
at 9109h and ASCII at 9083h; both flags and the Kanji input module
availability flag CS:85B9 must be set. At 87FDh the module loader
checks 0040:0017 before opening KJDICIN.SYS/KJIIN.SYS (BDOS open).
Thus a missing 24h command can suppress Japanese initialization before
any command 34h is issued. The supplied stock sub-ROM dispatches 24h
through table CB(B8h) entry CBD6h to D10Bh. D10Bh copies AFE6 to
mailbox +3, combines two private graphics bytes into +4, stores graphics
mode at +5, leaves +6 unchanged, stores a private byte at +7, then copies
8 bytes from 9087h to +8..+15. AFE6 bit 5 means Kanji ROM and bit 6
means 400-line mode (reference SubCpu.cpp). The compatible handler now
returns the live AFE6 status and fixed configuration values for the
remaining fields; these latter values are provisional rather than a
verified reproduction of all stock graphics state. The loader uses only
+3 capability bits. Tests check the successful response and flags on
both CPU variants. The user subsequently confirmed the Japanese CP/M-86 boot banner.
The previous direct-JIS placeholder fix is independent and not evidence
that the original boot banner had actually been drawn and erased.

### EXT-3B: 400-line cursor raster timing

The Japanese CP/M-86 loader at raw offsets 1615h..1633h tests
command 24h response bit 6. It selects the escape string at runtime
21BCh (raw 23BCh: 1B 2E 4F 0F FF) in 400-line mode, otherwise
21B7h (raw 23B7h: 1B 2E 47 07 FF). R10=4Fh and R11=0Fh request
a blinking underline at hardware raster 15. The compatible ROM had
advertised 400 lines but initialized R9 to 07h, making that raster
unreachable in both display renderers. Stock CCf3h..CD39h selects
CRTC tables CDD7h and CDE9h for 80x25/400 lines. The compatible
initialization now matches these tables (R4=1Ah, R5=08h, R9=0Fh).
No cursor forcing or renderer workaround is needed. Regression uses
the actual loader escape, checks composed pixels in both host output
resolutions and blink-off phase, and tests the Japanese console flag
word 56D3h (CPM.SYS file offset 50B0h) and hide/show. Both compatible
CPU variants share the corrected initialization. The user subsequently confirmed normal Japanese CP/M-86 cursor display.

## FM Calc native attribute control (11h)

The supplied FMCALC V1.0 D88 contains linked 256-byte sectors (four
header bytes per sector) and binary load records. In the reconstructed
program, A178h issues command 03h with count 02h and payload 11h,color.
Startup at 9E35h onward selects 06h for the title, 05h for copyright,
and 07h for the prompt. Stock default control table CBFEh maps 11h to
D2C6h: fetch one byte, call E7FFh (mask to 3Fh, same attribute setter
as ESC G), then OR 80h into the current cell attribute. Alternate
control table CC3Eh maps 11h to the no-op D2A4h. The compatible
parser now supports this prefix, including across counted-string
continuations, without moving the cursor. It retains the field-boundary
bit in text RAM at the current cell, but does not implement all stock
field editing semantics. No renderer changes are needed. Tests exercise
the FM Calc sequence and alternate-table no-op on both CPU variants.

## EXT-3C regression coverage and EXT-3D documentation (2026-11-29)

The planned ordinary-character keyboard regressions are already present
in `tests/compatible_display.cpp` (both MC6809 and native HD6309 builds):
0Fh/0Eh flag 12 switching, event bytes, stable payload until ACK,
next event after ACK, no extra pending event after final ACK, polling
fallback and 0Ch flag-word selection. The existing regression is not
extended here merely to duplicate those checks. Mode changes with an
outstanding unacknowledged event, FIFO overflow, extended/PF events and
physical hardware validation remain outside this coverage.

User integration reports: Japanese CP/M-86 keyboard input, Japanese
banner and cursor work; CP/M-80 boots normally with compatible ROMs;
FM Calc startup colors now display correctly. These reports do not
establish a complete current CTest pass or validation of every CPU/ROM
combination. EXT-3D updates the driver design notes in the three OS
repositories without changing the polling drivers:

- [NitrOS-9 notes](https://github.com/sueyasu/fm11-nitros9/commit/5c2888b713a8439c4afcb2a728d7b2334ec958f6)
- [CP/M-80 notes](https://github.com/sueyasu/fm11-cpm80/commit/d85729fa23649dd7b215aa70fc16292703867d83)
- [CP/M-86 notes](https://github.com/sueyasu/fm11-cpm86/commit/6cccd1284f6a31f98338163255c8c88862d9f7d0)

## F-BASIC V5.0 keyboard status modes (29h)

The supplied F-BASIC V50L1 disk contains input-vector calls with B=07h
(e.g. sorted raw offsets 5CEFh, 98EFh), and a console wrapper at raw
A126h..A150h which chooses 29h or 2Dh and passes the argument byte.
Stock command 29h dispatches to E228h. Its bit-2 branch at E22Dh tests
bit 0 via LSRA: set returns 00h/count (E234h..E237h), clear uses the
non-consuming peek path E248h..E280h. Bit 1 does not flush in this
branch. The compatible implementation previously rejected all of these
modes with 46h. It now supports count (05h/07h) and peek (04h/06h)
for ordinary characters, without consuming input, with FIRQ masked
while inspecting the FIFO. Count is 0000h when empty, peek is 8000h
when empty. Extended/PF expansion remains unsupported; the count is
of ordinary queued characters, not a full reproduction of the stock
cooked input buffer. Tests exercise empty and populated status/peek,
including bit 1 and subsequent consumption, in both CPU variants.
F-BASIC boot/input still needs integration verification.

## Keyboard allocation command 2Eh and cooked input restrictions

Stock dispatch table entries CB EAh (29h), CBF4h (2Eh) select E228h
and D02Ch respectively. D02Ch copies mailbox +3 to DP+2Ah. E228h
calls E239h before decoding mode bits; a nonzero allocation byte or
console flag 12 branches to CB20h (46h error). The compatible ROM
now stores the allocation byte (initially zero) and applies both
checks to every 29h mode before modifying or consuming the FIFO.
The denied request preserves mailbox arguments. This implements the
verified cooked-input restriction, not all possible effects of stock
keyboard allocation. Tests cover nonzero values, re-enabling input,
argument preservation, queued character retention and flag 12.
F-BASIC's actual failing command sequence still needs verification.

## EXT-4A console compatibility inventory

See [CONSOLE-COMMANDS.md](CONSOLE-COMMANDS.md) for the stock dispatch
addresses, observed ABI evidence, implementation status and staged plan.
Keep the ROM at B000h..FFFFh (20 KiB); do not place firmware code in RAM.
The normal build now emits separate assembler maps for both CPU variants.

## EXT-4B initial command 04h

Single-row ANK input subset: waits while no key, echoes printable
characters, supports backspace and cursor left/right, returns status
at +3, count at +4, characters at +5. Counted prompt is output first.
See CONSOLE-COMMANDS.md for remaining limitations and F-BASIC evidence.

The 04h reply now includes a 12h,row,column prefix before ANK text,
with the prefix included in the returned count, matching the observed
stock F-BASIC input trace. This is independent of the output parser's
coordinate convention.

Command 05h now supports a nonblocking physical ANK row read using the
04h reply encoder. See CONSOLE-COMMANDS.md for limitations.

## EXT-5A initial screen control

Command names cross-checked against https://haserin09.la.coocan.jp/fm1116rom.html.
Stock handlers: 02h CEEF (full erase when +3=0, attribute +4),
21h D0AD (active page bits 3..4, mask bits 0..2), 22h D057
(display page and 400-line request), 24h D10B (status), 25h D00F
(erase mask intersected with active mask). Independent ROM now implements
these subsets and reports selected page/mask rather than constant values.
25h uses zero pixel bits, matching the current emulator's VRAM polarity;
stock ROM uses FFh. It preserves unselected planes with AFE1 bits 3..5.
Actual 200/400-line display switching, page/address mapping, palette,
01h console geometry, 02h regional modes, 26h offsets, and interactions
with Kanji metadata are not complete. Test and verify F-BASIC integration
before claiming full SCREEN/WIDTH/COLOR/CLS compatibility.

### EXT-5A console geometry

01h now recognizes +4=28h (40 columns), otherwise 80; +5=14h
(20 rows), otherwise 25. CRTC R1/R6, cursor bounds, packed text
stride, tab/wrap, line editor and erase counts follow geometry.
Geometry changes clear the old screen before changing dimensions.
Kanji metadata retains its 80-byte physical row stride; 40-column
Kanji raster scaling and exact CRTC timing are not complete. 01h
other arguments are still ignored. The 20-row mode keeps R9=15,
so its vertical geometry is provisional. Palette and actual graphics
scanout mode switching remain pending; do not infer them from 24h.

### EXT-5A guest graphics scanout and palette

Stock D057 writes the complete display option byte to AFE2 after
checking AFE6 bit 6. Source v128 SubCpu.cpp OnDraw and fm11.hlsl
use bit 6 for 200/400-line graphics and bits 0..2 as a mask before
PalTab lookup. MainCpu.cpp already writes PalTab via FD98..FD9F;
current MainBoard and both renderers already implement this palette.
Keep host presentation height independent from guest graphics height:
software capture resamples the selected guest scanout, OpenGL maps
presentation Y to guest Y. Both apply the plane mask before palette.
Preserve explicit diagnostic frame APIs. Compatible ROM starts AFE2
at 47h, and 22h retains the low plane-mask bits. Actual BASIC mode
and palette behavior still require integration tests; exact 02h regional
erase, 26h offsets and 200/400-line drawing addressing are pending.

## EXT-5B initial graphics primitives

Stock dispatch 15h=EE5Ch, 16h=F211h, 17h=F427h (range descriptor
15h..28h at CB83h). 15h color/mode +3/+4, coordinates +5..+12,
shape +13; 16h color/mode +3/+4, vertex count +5, coordinate pairs
from +6; 17h count +3, six-byte x/y/color/mode records from +4.
The independent implementation uses Bresenham and per-plane pixel
read-modify-write through AFE1. Modes 0/1 replace, 2 OR, 3 AND,
4 XOR inferred from stock F157 table and ED6D operations. Rectangle
shape 1 outline, 2 filled are provisional. Active page via AFE3,
mode height via display option bit 6. Coordinate clipping currently
clamps line endpoints; point outside viewport is ignored. Exact stock
clipping, line patterns, rectangle flags, CONNECT shared-vertex XOR,
and graphics offsets need further verification. No code in RAM, no HLE.
Tests cover points, horizontal and connected segments, XOR, color planes.

### EXT-5B drawing follow-up

CONNECT skips the initial pixel of each segment after the first, so
shared vertices are not XORed twice. This is an independent polyline
policy, pending comparison with stock ROM. Validate mode bytes for all
three commands. Negative signed line endpoints clamp to zero rather
than the far edge; this is still endpoint saturation, not full line
clipping. Outline rectangles skip interior pixels. Tests exercise
filled rectangles, OR/AND, XOR joints, and drawing/display page separation
using 400-line physical page slots 0 and 2. Line-pattern encoding and
26h ABI are not verified and are deliberately unchanged.

## EXT-5D initial planar block transfer

See SUBSYSTEM-STATUS.md for verified stock entry points, argument
layout and restrictions. 1D/1E byte-aligned raw planar subset only;
64h continuation state is independent of the console string stream.
No HLE and no ROM code in RAM. Unaligned rectangles and other block
formats remain pending.

### EXT-5D arbitrary X coordinates

1Dh/1Eh no longer require byte-aligned rectangles. Packed MSB-first
rows use ceil(width/8) bytes; last-byte padding is zero on GET and
ignored on PUT. Unaligned writes preserve pixels outside the region.
This is a provisional packing policy until stock/BASIC comparison.

### EXT-5D selected-color bitmap

1Bh returns a single packed bitmap matching the requested colors
in active planes; 1Ch applies a packed transparent mask to a color.
Both reuse arbitrary-X packing and counted continuation. Mode1 and
23h transformation remain unresolved. See SUBSYSTEM-STATUS.md for
stock binary evidence and test status.

### EXT-5D composite GET

23h includes optional ANK text raster composition. The zero-text-color
subset (+20=0) uses 1Bh; nonzero is explicitly rejected pending access
to compatible ANK font data. See SUBSYSTEM-STATUS.md for binary evidence
and F-BASIC integration checkpoint. Multi-chunk PUT regression added.

### EXT-5D mask wire packing correction

1Bh/1Ch (and graphics-only 23h) now carry residual bits across rows,
matching stock F31F/F390/F2B0. Padding is only at transfer end;
1Dh/1Eh unchanged pending separate verification. See status notes.

## EXT-5E initial JIS font commands

28h reads a 16x16 JIS glyph into mailbox +3..+34. 27h draws
horizontal unit-scale JIS glyphs at graphics coordinates without
modifying console state. Other transformations, ANK SYMBOL and
external glyphs are pending; see SUBSYSTEM-STATUS.md.

### EXT-5E ANK font operations

Compatible ROM reserves EFE8 marker and EFF0..FFEF ANK data, with
vectors unchanged. Image loading copies the existing configured ANK
font, not a guest HLE operation. Firmware converts raw 8x16 LSB-first
rows to provisional 8x8 MSB-first rasters for 19h/28h; shares JIS
SYMBOL raster loop. See FONTS.md and status notes.

### EXT-5E SYMBOL transforms

19h/27h use the same source-axis scaling and quarter-turn vectors,
with nonzero +6/+7 replication counts and +5 low two orientation
bits. ANK flag bit7 selects 16 rows. 28h ANK returns 16 bytes
(duplicated base rows), matching F979/F9A3 stock control flow.
See SUBSYSTEM-STATUS.md for remaining integration work.

### EXT-5E external glyphs

35h registers 32 bytes for JIS 7521h..7E7Eh. The stock VRAM mapping
uses plane 2/page 2, and in 200-line mode page 3 above offset 16000.
28h/27h/34h use the common font source; external glyphs are staged in
32-byte private RAM. Mapping is mode-dependent, not a new RAM bank.

### EXT-5G correction: 25h graphics erase

25h +3 is a fill color. D00F writes FF to the aperture with AFE1
low bits = color & active plane mask, preserve bits = complement
of active planes. Thus color zero clears all active planes; other
colors fill them. Inactive planes and other nonoverlapping pages
are preserved. This supersedes the original plane-mask interpretation.

### EXT-5G JIS graphics string compatibility

27h treats invalid/unmapped JIS words as blank full-width cells
and continues the string (stock E868). ROM glyph lookup ignores
bit 7 of the high byte; orientation uses only low two bits.
External glyph range is checked before ROM alias masking.

### READ FONT ABI correction (EXT-5G)

Stock PRINT@ trace confirms 28h request +3=FFh (JIS), +4/+5=JIS
word, response raster beginning at +6. This supersedes earlier
+3/+4 word and +3 response interpretation. ANK type zero uses
low byte +5, pending stock ANK trace confirmation.

### READ FONT final offset correction

Direct stock ROM inspection supersedes previous response-offset claim:
F979 loads U=#9F83 and E888 stores raster words via STD ,U++.
Return data starts +3, overwriting request. Negative type selects
JIS word +4/+5; nonnegative type selects ANK code +4, mode 0 or 8
returns 8 rows, other nonnegative modes 16 duplicated rows.

28h invalid/unmapped JIS requests (including 0000) return 32 zero
bytes at +3 with success, replacing stale request/raster data.

EXT-5G: retained original native 12h input column,row order after
user observed regression from reversing it. The AD2/form positioning
issue remains under investigation.

### EXT-5G LOCATE / console query

F-BASIC LOCATE D621 calls E80C (0Ah console parameters), reads
column,row and omits redundant 12h position output. Implemented 0Ah
for the existing full-screen console. Native 12h remains column,row.

Stock READ FONT E875 treats a first ROM raster word of 0001h as
an absent glyph and returns 32 zero bytes. This includes JIS 2321h
used before 2331h in DEMO's day field. External glyphs are exempt.

The absent-ROM-glyph sentinel is handled by the common JIS font
source, not just READ FONT: stock KANJI OUT E605 also calls E868.
The DEMO date subroutine uses KANJI (F7), not PRINT@. First ROM
raster cached without a second selector write; external data exempt.

### Tile PAINT (18h)

Bit 7 of +7 selects tile. +8 boundary count (0..8), +9..+16
reserved boundary slots, +17 height (1..36), +18 onward raster-major
three bytes per row (planes 0,1,2; MSB left). Phase is absolute
X modulo 8, Y modulo height, per stock FF05/FE81. Only explicit
boundary colors are used. Completed spans are detected by matching
the tile across the span, as in FE13; active planes only. Existing
bounded seed stack and full-screen limits apply.

15h LINE shape 3 is a patterned line, +14/+15 big-endian
16-bit mask, MSB first, repeating; zero bits leave VRAM unchanged.
Shape >=4 patterned outline is provisional (row-major phase).

Solid LINE axis segments and B/BF now use a byte-span engine;
full replace bytes use AFE1 color/zero/hold in one store. Edges
and logical modes are masked per plane. Patterned and diagonal
lines retain the previous renderer in performance pass 1.

General and patterned straight LINE/CONNECT use incremental
VRAM address/bit updates and accumulate a byte mask before
performing precomputed plane operations. Bresenham tie rules,
style phase, shared vertex handling and clipping are unchanged.
Patterned outline remains on the previous path.

36h LINE 2: F-BASIC CIRCLE F uses radial segments, shape 0.
Stock EFD7 inclusive column/row coverage is distinct from 15h
Bresenham. Implemented incremental byte-mask version. PAINT
uses precomputed boundary predicates, cached row address, solid
span engine and plane-major tile writes. Existing traversal
semantics retained.

Performance pass 4: unrotated SYMBOL/KANJI SYMBOL use raster
byte masks at unit scale and clipped horizontal runs when scaled.
Rotations retain general path. Console full-width glyph rendering
uses non-wrapping word stores and direct ROM stream; same-cell
overwrite avoids redundant erase. READ FONT streams valid ROM
rasters directly. No host-side drawing acceleration.

HD6309 native optimization: Q bulk erase and solid interior
stores, 16-bit shifts and register arithmetic, TFM external
font copies, Q blank-font reply. 6809 code paths preserved.
