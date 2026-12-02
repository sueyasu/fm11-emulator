# Compatible console commands

Current status: see SUBSYSTEM-STATUS.md and DISPLAY.md (RAM-6). All
listed console commands have handlers, with partial semantics or idle
light-pen support as documented there. The table and sections below
are historical investigation/implementation notes, not a current list
of missing commands.

Current Kanji ownership uses zero-character transparent text cells
with attributes 40h/C0h and pending bit4; the independent kmap has
been removed. JIS/attribute records are three bytes each at A100..ACB7
in existing emulator backing RAM, not physical FM-11 RAM. Ordinary
PF/console state is at 9200..92E1; editor buffer uses shared 9500..9DFF
workspace. Full layout and remaining limitations: DISPLAY.md and
SUBSYSTEM-STATUS.md.

## EXT-4A: historical console command inventory

Scope: 01h..13h, 20h, 37h (21 commands). Evidence: supplied stock
20 KiB display6809.bin, loaded at B000h, dispatch range descriptors
CB7Ah onward, and current independent display6809.asm. The addresses
below are stock addresses, not compatible firmware entry points.
Names are descriptive, not claimed official manual names. Unknown
arguments/semantics are deliberately marked unresolved.

| Command | Table entry | Handler | Compatible status | Observed ABI / investigation |
| --- | --- | --- | --- | --- |
| 01 | CB92 | CC7E | partial | Console configuration; +4 selects 28h or other column mode, +5 selects 14h or other row mode; inspect other arguments and CRTC tables. |
| 02 | CB94 | CEEF | partial | +4 sets attribute via E7FF; +3 selects branch; resets cursor/state in zero branch; exact screen initialization semantics unresolved. |
| 03 | CB96 | D12E | partial | Count at +3, data +4; continuation 64h; existing parser subset. |
| 04 | CB98 | D753 | partial | Interactive screen editing/input; calls E239 keyboard availability check and E2B7, enters wait path E2A9. End/result/continuation protocol must be verified. |
| 05 | CB9A | DC17 | partial | Screen read/edit-related; copies private 59h to +3 and walks screen cells; result format unresolved. |
| 06 | CB9C | DE7D | absent | Shared handler with 08h, initial A=0; emits count at +3 and data from +4; exact selection unresolved. |
| 07 | CB9E | DF23 | absent | Shared handler with 09h, initial A=0; reads +7/+8 and processes screen region; exact ABI unresolved. |
| 08 | CBA0 | DE7C | absent | Opcode 86h immediately before 06h entry (LDA #4Fh); paired variant. |
| 09 | CBA2 | DF22 | absent | Opcode 86h immediately before 07h entry (LDA #4Fh); paired variant. |
| 0A | CBA4 | DE58 | absent | Returns state in +4..+12: current cursor coordinates, attribute, dimensions, and flags among the observed fields; map exact encodings before implementation. |
| 0B | CBA6 | DFCF | implemented | Copy ten bytes from +3 to tab bitmap; existing ESC 1/2/3 handling. |
| 0C | CBA8 | CDFB | partial | Word +3/+4; cursor, AFE0 bit4, event bit12 supported; alternate control table only partially supported. |
| 0D | CBAA | CF81 | absent | Reads +5 attribute, +4 private 7Ch, +3 control argument; screen operation, exact semantics unresolved. |
| 0E | CBAC | CE3E | partial | +3 flag index, clears one flag. |
| 0F | CBAE | CE33 | partial | +3 flag index, sets one flag. |
| 10 | CBB0 | DFDC | absent | Multi-byte structure starting +3; coordinate/range arithmetic; exact ABI unresolved. |
| 11 | CBB2 | D026 | absent | Copies +3 to DP+14h; inspect all references to that state. Not the stream control byte 11h. |
| 12 | CBB4 | D1AC | partial | +3 character; native/ESC parser subset. |
| 13 | CBB6 | E3B1 | absent | Reads AFE6 bit0 (complement to +3); conditionally reads keyboard data through E3BF-area path and stores word +4; verify exact status semantics. |
| 20 | CBCE | EE1D | absent | +13 mode bits, coordinate pairs +6/+8 and +10/+12; screen/graphics operation, exact semantics unresolved. |
| 37 | CBE8 | EAF4 | partial | Existing Shift-JIS stream subset; stock auxiliary +4/+5 behavior needs investigation. |

At EXT-4A: 12 absent, 8 partial, 1 implemented. See SUBSYSTEM-STATUS.md for the cross-category current inventory. Unsupported commands return 46h. Do not replace
unresolved commands with success stubs.

## F-BASIC priority

User's live trace at "How many disks?": main PC F4FBh; sub PC E2ABh,
DP=90h, S=9E1Eh, U=C880h, X=80DEh, Y=8002h; mailbox
00 00 04 00 11 07 2D 34 29 3F 20 79 20 49 4F 4E 0D 0A 00 00.
Console flags 0ED7h. Stock waits at E2A9..E2B4. Before EXT-4B, compatible firmware
returned 46h immediately for 04h. Both boot ROMs work with stock
subsystem ROM; both exhibit the input issue with compatible subsystem.
This isolates the missing command; exact return bytes remain unknown.
Capture stock completion after entering a digit and CR, plus editing
(BS, cursor movement, empty line) and long-line continuation. Do not
infer result bytes from the stale input mailbox.

## ROM budget (historical EXT-4A note)

B000h..FFFFh inclusive = 5000h bytes (20 KiB).
FFF0h..FFFFh are 16 vector bytes; payload capacity before vectors
is 4FF0h (20464 bytes). `rom_payload_end` marks the exclusive end of
assembled code/data before fill. Both CPU variants use the same source
and conditional native optimizations. CMake emits
`display6809.bin.map` and `display6309.bin.map` beside the binaries.
Find the symbol in each map; payload = end - B000h,
remaining = FFF0h - end. Verify each binary is exactly 20480 bytes.
Assembler is not available in the investigation environment, so actual
assembled payload sizes are not yet measured. Do not estimate them
from source line counts. Existing fill provides a hard size limit. Current source uses no extra ROM mapping; code/data must end at or before EFE8h, before the fixed ANK marker/font and vector area. Check rom_payload_end against EFE8h rather than FFF0h.

No expansion into 0000h..9FFFh (VRAM/RAM), A000h..AFFFh (I/O aperture),
or other memory. If capacity becomes insufficient, first optimize common
code and tables; only then consider explicitly compatible-ROM-only
emulator assistance, preserving the mailbox ABI and stock ROM behavior.
No emulator assistance is implemented now.

## Implementation batches

* EXT-4B: 04h interactive editor first, together with 05h..09h and
  0Ah screen state/read/write operations where the verified ABI shares
  helpers. Establish normal termination, editing, continuation and
  no-key waiting in both CPU variants before extending scope.
* EXT-4C: 01h/02h setup, 0Dh/10h/11h/13h/20h and remaining console
  flags/parser/37h semantics; group related implementations after
  stock ABI verification. Preserve existing CP/M and NitrOS-9 behavior.
* EXT-4D: remaining keyboard behavior, including PF and raw/cooked
  semantics and allocation effects. Keep polling and event modes distinct.
* EXT-4E: shared regression for MC6809/native HD6309, then F-BASIC
  startup and demo, FM Calc, NitrOS-9, CP/M-80 and CP/M-86. Check ROM
  budget after each batch. No claim of complete hardware compatibility.

## EXT-4B initial line editor

F-BASIC raw A4B5..A55A sends 04h with counted prompt, then copies
FC83 as termination status and FC84 bytes from FC85 onwards; FC81
bit 7 requests continuation 64h. Stock D753 invokes D175 counted
output before saving cursor, then waits for keys. CR dispatch DC00
joins DC17 screen extraction, which writes status at +3 and count at
+4. Initial independent editor supports a single physical ANK row,
overwrite, left/right, backspace, CR and provisional Ctrl-C status.
No multi-block prompt, full-screen edit, PF, Kanji, or result
continuation support yet. 05h has since been implemented as a subset; 06h..0Ah remain pending ABI investigation.

### Stock 04h reply position prefix

Live stock-ROM F-BASIC FILES trace at DD09h: +3=00, +4 increases
from 03 to 07 as +8..+12 receive 66 69 6C 65 73. +5..+7 are
12 18 00 (position sequence for row 24, column 0). The count at
DD09h precedes its increment. The independent reply now emits 12h,
origin row, origin column, followed by input bytes; count includes
three prefix bytes. Row/column ordering is inferred from the observed
bottom-row prompt. Other reply decorations and final count after
completion remain to be verified. User subsequently confirmed F-BASIC input and basic commands work.

### EXT-4B command 05h

Stock DC17 sets DP+52h to FFh and falls into DC1B, the common
04h screen extraction path. DC1B copies DP+59h (last input termination)
to mailbox +3; DC41 clears count for the empty case; DC6F emits the
position prefix. The independent 05h implementation reads the current
physical ANK row without key input, preserves the cursor, retains interior
spaces and strips trailing blank cells. It shares the 04h reply encoder
and retains the last input termination byte. Logical multiline fields,
attribute boundary selection, Kanji, and continuation are not reproduced;
exact cursor/field selection and trimming need stock integration checks.

### 0Ah — console parameters (stock DE58)

Response offsets from mailbox base: +3 column, +4 row, +5 attribute,
+6 unchanged, +7 columns, +8 rows, +9 region top, +10 region height,
+11 reserved-last-row setting, +12/+13 console flags. Compatible ROM
reports its actual full-screen region (top 0, height rows, reserved
setting 0); stock regional console operation remains unimplemented.
This is read-only and must not reset the text parser or cursor.
F-BASIC LOCATE uses 0Ah before conditionally sending 12h,column,row.

### EXT-6E character block and end mode

Reopened stock SubRom.h: DE7C/DE7D (08/06), DF22/DF23 (09/07),
DED4..DF1C validates/normalizes two inclusive column,row pairs at
+3..+6; DE99 emits a 124-byte count/data block at +3/+4 and
calls CACB for continuation. DE87..DE98 emits attribute then ANK
character in 08; DECC converts blank to space. DF31..DF40 reads
attribute/count at +7/+8, data at +9; DF86..DF9C reads continuation
count/data +3/+4. 09 consumes attribute/character records; the stock
Kanji attribute-bit-6 path has extra bytes, not implemented here.
Independent implementation handles in-screen ANK rectangles (rejects
out-of-range instead of stock adjustment), normalizes endpoints,
uses text ring origin, leaves cursor unchanged, supports 64h chunking
and retires overwritten console-owned Kanji. 08/09 reject bit-6
records; 06/07 Kanji conversion remains incomplete.
D026 stores +3 as command-end mode; CA88..CA99 issues event 01 with
original command/result, CAE1 emits 6400 for intermediate continuation.
Compatible implementation queues completion on the shared ACK path;
READY and precise event timing differ from stock. Tests exercise both
block formats, GET/PUT continuation (including a split attribute pair),
command completion and disabling it. No local assembly or CTest run.

### EXT-6E region erase and console copy

CEEF/CF81 select mode 0 whole screen, 1 configured console region,
2 above, 3 below (CF2B indexes 9060+2*mode). 02 takes attribute +4;
0D takes graphics erase value +4 and attribute +5. E853 derives
raster height from 20/25 rows and 200/400 mode. With the compatible
full-screen-only 01 geometry, modes 2/3 are empty; mode 1 blanks
visible text without resetting ring origin, mode 0 keeps prior CLS
behavior. 0D additionally fills 16000/32000 visible graphics bytes
with selected-plane color, not page padding. Stock field markers,
regional geometry, exact CRTC/graphics-origin behavior remain partial.
DFDC reads source rectangle +3..6, signed dx/dy +7/+8; +9 low two
bits select character, attribute, or both (E0CF/E103/E15B). Implement
ANK copy with overlap-safe traversal, preserving cursor. Reject out
of range and any tracked Kanji rather than silently destroy glyphs;
stock Kanji copying and coordinate clipping remain pending. Tests
cover overlapping copy, component modes, empty regions, region erase,
and erase 2. No local assembly or CTest run.

### EXT-6E console regions

Stock CC7E..CCDD: +4 width, +5 rows, +6 top, +7 height,
+8 reserved-last-row byte, +9 clear flag, +3 attribute used when
clear requested. The reserved row reduces the usable bottom by one;
top is clamped, and zero/excessive height extends to the usable end.
Compatible 01 stores these bounds; 0A returns top/height/reservation.
Geometry-only changes retain legacy clear behavior; same-geometry
region changes without clear preserve existing screen. LF at the
region bottom scrolls only the region (full-screen uses prior ring
scroll), HOME goes to region top. Partial scrolling copies ANK text
and retires tracked Kanji within the moved region; raster relocation
and exact stock cursor flags remain incomplete. 02/0D select whole,
region, above or below; 0D fills corresponding raster span based on
row count and graphics mode, preserving outside pixels/planes.
Tests cover preservation, scroll, region query, all region erase
selectors, raster boundaries and reserved row. No local build/CTest.

### EXT-6E JIS block records (initial)

Reopened SubRom.h: E67E/E69D/E6D0 retain JIS in reserved
third-plane VRAM (AFE1 BC, AFE3 10/18, base 7580/3580, zero origin),
indexed by text cell. DE87 tests attr bit6; DEB3..DECA emits
first attribute, JIS high, second attribute, JIS low. DF43..DF7D
consumes this pair. Compatible code retains JIS in the same reserved
VRAM area, indexed by the compatible metadata ring (not exact stock
physical index); attr low five bits in existing kmap, bit5 in saved
JIS high byte bit7. Preserve transparent text placeholders and
existing pending/direct bit7. 08/09 support complete 80-column
full-width pairs and chunking; 40-column and clipped-half records,
06/07 JIS behavior, copy and regional scroll still pending. Graphics
writes to reserved plane/page or switching 200/400 mode may invalidate
saved codes; this area is shared with stock-style external font storage
but uses the tail beyond defined glyph bytes. No local build/CTest.

### EXT-6E JIS console copy and regional scroll

Reuse saved JIS/attribute and existing glyph renderer for 10h mode 3
and partial-region scroll. Source traversal follows signed displacement;
consume both cells as one glyph in 80-column mode, including descending
traversal. In 40-column mode one cell is consumed. Reject source rectangles
cutting a glyph at either edge; reject modes 1/2 while tracked glyphs exist.
Copy re-renders current font instead of copying raw graphics raster, so
external font redefinition or direct pixel changes can differ from stock.
Partial scroll preserves outside rows and full-screen ring behavior.
Tests 405..411 cover overlapping glyph copy, vertical copy, split rejection,
regional movement, JIS readback and graphics. 06/07, 40-column block
records, coordinate clipping, and exact stock attribute-only behavior
remain unresolved. No local assembly or CTest run.

### EXT-6E 40-column JIS block and idle light pen

Rechecked actual stock bytes DE87..DED3 and DF38..DF7D: 06/07
transfer raw character bytes, without the attribute-bit-6 JIS path.
No independent JIS wire encoding added to 06/07. 08/09 use existing
four-byte full-width attribute/code pair record in 40-column mode,
advancing one physical cell instead of two. This is a compatible
extension inferred from current cell geometry; exact stock 40-column
wire behavior is not established (stock code uses an adjacent cell
and a last-column check). Tests 412..414 verify mixed JIS/ANK and raster.
13h E3B1 reads AFE6 bit0, complements and stores +3, returns without
changing +4/+5 when zero. Compatible idle-only handler returns zero
and leaves coordinates untouched; no light-pen input emulation or
non-idle event. Test 415 covers idle. No local assembly or CTest run.

### JIS metadata VRAM corruption fix

User verified all previous builds/tests but reported garbage near the
bottom of the AD2/BS feature screens in both F-BASIC versions. The
former 7580h/3580h JIS code area overlaps visible graphics (400-line
32000 bytes, 200-line 16000 bytes); page selection cannot guarantee
it remains invisible. Move the 2000-byte code table to A100..A8CF,
using DisplaySubsystem's existing ioRam_ fallback for undecoded
A000..AFDF. PF and console scratch already use A000..A0E1. No new
emulator mapping, no writes to VRAM or AFE registers for metadata,
no overlap with external font storage. Clear at firmware reset;
existing kmap ownership still controls validity. This is explicitly
an emulator-compatible firmware private RAM area, not physical
FM-11 RAM; stock ROM and hardware register decoding unchanged.
Tests 425..427 cover drawing at first/last cells without modifying
the other graphics page, and JIS readback after overwriting former
storage. No local assembly or CTest run. Actual DEMO retest needed.
