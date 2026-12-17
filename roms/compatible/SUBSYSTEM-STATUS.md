# Compatible display subsystem — implementation status

Updated after COMPAT-1..5, the FM-JWP display fixes and LP-1A..D. This is the current command inventory; the chronological
implementation notes below describe earlier states, not current omissions.
"Implemented" means the principal documented operation is available,
not proof of complete stock ABI equivalence. "Partial" means supported
with known limitations; "Idle only" means no attached device support.
"Verified" refers to user-reported guest behavior; mailbox regressions
are distinct from guest verification. Stock addresses are from the supplied
display6809.bin (B000h base), dispatch descriptors CB7Eh..CB91h and
pointer tables CB92h..CBFDh; 3Fh=FF5Ch, 40h=D032h, 7Fh calls mailbox
9F83h, 64h is a continuation protocol rather than a normal table entry.
Names/command categories: https://haserin09.la.coocan.jp/fm1116rom.html
Console detail: CONSOLE-COMMANDS.md; graphics details: DISPLAY.md.

## Current implementation inventory

All 56 listed commands have explicit handlers in the common
6809/HD6309 firmware source. No listed command is wholly absent.
13h supports active light-pen input; unknown command numbers still return 46h.

| Hex | Stock entry | Function | Status / evidence |
|---|---|---|---|
| 01 | CC7E | Console init | Partial; stock CRTC geometry tables, region and PF row display; partial-region scroll includes JIS |
| 02 | CEEF | Console erase | Partial; whole/region/above/below erase; BASIC CLS verified |
| 03 | D12E | String output | Partial; counted ANK/Shift-JIS stream and continuation; CP/M, NitrOS-9, BASIC |
| 04 | D753 | Interactive GET | Partial; bounded multiline (79 cells), ANK/JIS/SJIS editor, PF, field limits and bounded scroll; BASIC input verified; multi-block prompt unsupported |
| 05 | DC17 | GETC | Partial; field-aware ANK/JIS/SJIS extraction, continuation, latest completed multiline edit readback; no general logical-line map |
| 06 | DE7D | Get character block 1 | Partial; raw character rectangle, continuation; no separate JIS encoding |
| 07 | DF23 | Put character block 1 | Partial; raw character rectangle with common attribute, continuation |
| 08 | DE7C | Get character block 2 | Partial; ANK and complete JIS attribute/code records, 40/80 columns, continuation; exact 40-column and half-glyph ABI pending |
| 09 | DF22 | Put character block 2 | Partial; ANK/JIS records, 40/80 columns, continuation; exact 40-column and half-glyph ABI pending |
| 0A | DE58 | Console parameters | Implemented current cursor, attribute, geometry, region/reserved row and flags query; BASIC LOCATE verified |
| 0B | DFCF | Tab set | Implemented tab bitmap; custom tab enable remains stream-controlled |
| 0C | CDFB | Console flags | Partial; console flags including cursor, scroll coupling, alternate controls and keyboard events |
| 0D | CF81 | Erase 2 | Partial; selected text and graphics region erase, 200/400 lines |
| 0E | CE3E | Clear flag | Partial; individual flag clear; not all flags have full semantics |
| 0F | CE33 | Set flag | Partial; individual flag set; not all flags have full semantics |
| 10 | DFDC | Copy console | Partial; overlap-safe ANK copy; complete JIS glyphs in mode 3, 40/80 columns; clipping and JIS component-only copy pending |
| 11 | D026 | Command end mode | Partial; original-command final completion, 64h intermediate SUB EVENT, shared ACK; exact timing differs |
| 12 | D1AC | Character out | Partial; native and ESC control/character output; user verified |
| 13 | E3B1 | Light pen | Implemented; contact and cell coordinates, flag 11 / SUB EVENT 04h; see [light pen](../../docs/light-pen.md) |
| 15 | EE5C | Line | Partial; solid/patterned lines, outline/filled rectangles, logical operations; BASIC drawing verified; patterned outline follows perimeter; exact raster ties and clipping not established |
| 16 | F211 | Chain | Partial; connected segments and logical modes; shared-vertex handling, including XOR; exact raster ties not established |
| 17 | F427 | Point | Partial; counted points and logical modes; BASIC PSET verified |
| 18 | F9BA | Paint | Partial; optimized solid/tile PAINT (8x1..36); 576-seed bounded stack; exact boundary/overflow semantics pending |
| 19 | F78D | Symbol | Partial; ANK SYMBOL, independent scales, rotations, double raster height; BASIC scaling verified |
| 1A | ED91 | Change color | Partial; simultaneous rectangle color replacement; pixel implementation |
| 1B | F258 | Get block 1 | Partial; byte-oriented selected-color bitmap, continuous bit stream and continuation; BASIC GET G verified |
| 1C | F45B | Put block 1 | Partial; generated masked-byte kernel, logical modes, continuous stream; BASIC PUT G verified; mode 1 uses saved erase color |
| 1D | F3B2 | Get block 2 | Partial; planar packed rows, arbitrary X and continuation; exact stock packing pending |
| 1E | F5BC | Put block 2 | Partial; planar packed rows, arbitrary X, logical modes and continuation; stock exact packing not established; mode 1 rejected as in stock dispatch |
| 1F | B003 | Graphics cursor | Partial; interactive XOR cursor, movement/step and multiple point selection; fixed 20-dot shifted movement, edge wrapping, XOR intersection; stock undo/blink/termination not exact |
| 20 | EE1D | Character line | Partial; text line and rectangle, attribute and Kanji erase flags; exact boundary semantics pending |
| 21 | D0AD | Active VRAM | Partial; active page/planes and per-page access origin; BASIC page switching verified |
| 22 | D057 | Display VRAM | Partial; display page and 200/400 mode, per-page display origin; BASIC page switching verified |
| 23 | F255 | Get block 3 | Partial; selected-color graphics and ANK text composition, 20/25 rows, 40/80 columns, continuation; managed JIS text-color selection not established |
| 24 | D10B | Display status | Partial; display status, page/mode and bounds; CP/M and BASIC verified |
| 25 | D00F | Erase graphics | Implemented active-page color fill, inactive-plane preservation; common unrolled word-store path |
| 26 | D0D9 | Start address | Implemented absolute/relative per-page graphics origins, access/display synchronization; exact hardware behavior not fully verified |
| 27 | F78A | Kanji symbol | Partial; JIS SYMBOL, scaling/rotation and external glyphs; mailbox tests passed |
| 28 | F979 | Read font | Implemented ANK/JIS/external raster read, sentinel handling; F-BASIC86 PRINT@ path exercised |
| 29 | E228 | Inkey 1 | Partial; cooked polling/wait/status, PF expansion, special-key translation; SJIS conversion, expanded-byte status/count and flush; exact stock raw count differs |
| 2A | E421 | Define PF | Implemented PF 1..10 definitions, up to 15 bytes; preserve interrupt selection and unrelated pending expansion; redraw raw/converted PF fields |
| 2B | E46B | Get PF | Implemented PF definition readback |
| 2C | E486 | PF interrupt | Implemented PF interrupt mask and queued SUB EVENT, preserve pending expansion |
| 2D | E29B | Inkey 2 | Partial; raw keyboard FIFO polling; exact stock buffer semantics pending |
| 2E | D02C | Allocate keyboard | Partial; keyboard allocation excludes ordinary cooked reads/events, retains dedicated PF event delivery |
| 33 | E998 | Copy graphics | Partial; byte-rectangle graphics copy, single-source broadcast, multi-source identity, clipping, origins and overlap-safe rows; exact ring alias behavior not established |
| 34 | E5D5 | Kanji out | Partial; JIS output, external glyphs, 40/80 columns, transparent text ownership markers and private JIS records; BASIC/CP/M verified; geometry-aware raster stride and 2120h blank support; FM-JWP display verified |
| 35 | E81C | Define external font | Implemented VRAM-backed external glyph definition; stock-style storage can overlap graphics use |
| 36 | EE59 | Line 2 | Partial; solid radial segments for filled CIRCLE; exact coverage/guest edge cases pending |
| 37 | EAF4 | Shift JIS | Partial; Shift-JIS stream selection, conversion and glyph output; auxiliary selectors, PF conversion and cooked/event wire encoding |
| 3D | E4AC | Set timer | Implemented fixed-slot timer setting; 50 Hz NMI and alarm/countdown controls |
| 3E | E4D4 | Read timer | Implemented timer snapshot and shared-ACK timer events; TIME$ verified |
| 3F | FF5C | Test | Implemented TEST copy/jump/call/terminate stream; internal stock ROM/RAM addresses not compatible |
| 40 | D032 | Display clock | Implemented clock enable/disable, attribute/position, NMI refresh; F-BASIC86 CLOCK ON/OFF verified |
| 64 | CACB (protocol) | Continue | Partial; strings, character and graphics block transfers; original-command completion and intermediate reply flags; saved-state model differs from stock suspended call |
| 7F | CA65 (calls 9F83) | Call machine | Implemented inline machine-code call at mailbox +3; private ROM/RAM ABI not compatible |

## Startup recognition and real-time integration (RT-6D-9)

The compatible firmware now waits for the common hardware recognition
word 0050h before READY, with FIRQ masked and a 100-NMI timeout.
Errors 01h..03h and missing keyboard FFh use stock-style shared
status records; the guest can continue after failure. Other early
make events are preserved rather than reporting stock invalid-code 04h.
The emulator always models a connected keyboard and does not branch
on ROM type. Tests inject missing/error responses and verify recovery,
including both native CPU builds. The user confirmed build, CTest
and OS startup at maximum speed without spurious P.

Both CPU speeds default to unlimited. Ordinary command idle uses
AFE0 READY waiting for all ROMs. FM11I1 metadata is used only for
compatible firmware ACK polling; original ROMs have no speculative
idle suspension. See [DISPLAY.md](DISPLAY.md) for current behavior.

## Current verification and remaining compatibility work

COMPAT-1 through COMPAT-5 are complete as practical compatibility
milestones at 0134cdd. The user confirmed all CTests on that revision
and confirmed the FM-JWP PF box defect is resolved. Earlier guest
checks during the series include F-BASIC/F-BASIC86 DEMOs, Japanese
CP/M-86 and Japanese MS-DOS display, and Fujitsu OS-9 startup PF
display. FM-JWP's 20-row position and 2120h reverse blank fixes were
confirmed separately. These are observations of exercised paths,
not fresh exhaustive guest checks on every final ROM variant.
No local assembler, CTest or guest execution is claimed for the
final review.

The dispatch inventory was checked against the current assembly:
56 distinct command numbers, all with explicit handlers, including
64h continuation and 13h active light pen. No wholly absent
listed command. Unknown commands return 46h.

Remaining limitations (deferred unless a real guest issue warrants
reopening):
- Console: bounded 79-cell editor, no multi-block prompt or general
  stock logical-line map; exact field markers, all flags, clipped
  JIS wire records and partial component copies not established.
  JIS relocation re-renders glyphs; 200-line glyph raster/page
  behavior is not exhaustively verified.
- Graphics: exact raster ties, malformed coordinates, ring aliases
  across different origins, managed JIS color selection in 23h,
  1Fh undo/blink/termination and finite PAINT seed capacity.
- Keyboard/events: expanded-byte count instead of exact stock raw
  count, FIFO capacities, PF redefinition policy, arbitration and
  exact READY/ACK timing. Light-pen optical and beam timing are approximate.
- Internal ABI: private stock ROM/RAM entry points and arbitrary
  machine-code callers depending on them are not compatible.
  JIS/attribute metadata uses 3000 bytes at A100..ACB7 in emulator
  backing RAM, not physical FM-11 RAM. Physical hardware portability
  is not established. External glyphs use graphics VRAM.
- Resource limits: common 20 KiB ROM layout, code before EFE0h,
  fixed idle metadata/ANK/font/vectors, 9300..94FF drawing kernel,
  9500..9DFF foreground workspace (576 PAINT seeds), 9E00..9E0F
  stack guard, 9E10..9F5F stack. Actual remaining ROM bytes not
  measured in this review.

No further speculative firmware changes are proposed. Prioritize
reproducible application incompatibilities and verified ABI defects.
See COMPAT-1.md through COMPAT-5.md for historical evidence and scope.

---

## Historical implementation notes

The following sections retain the development history and evidence.
Statements such as "absent", "pending", or "not yet implemented" refer
to the revision described in that section; use the current inventory
above for present status.

## DEMO roadmap (historical)

EXT-5A: WIDTH, CLS, COLOR, SCREEN basic integration verified; exact
geometry, regional erase, offsets remain. EXT-5B: PSET, LINE and page
switch verified by user; CONNECT, BF and detailed pattern/clipping
still need stock comparison. EXT-5C: solid PAINT and CIRCLE user verified. No dedicated
circle command appears in the published command list or stock dispatch;
User confirmed BASIC CIRCLE displays the same circle as the source
emulator; ellipse/arc remain unverified. Tile PAINT and exact boundary behavior pending. EXT-5D:
GET@/PUT@; EXT-5E: SYMBOL and external glyphs; EXT-5F/G: remaining
I/O and whole DEMO integration. Do not declare a stage complete
solely because command handlers return success.

## PAINT subset

F9BA: loads +7 as color, tests bit7, reads +8 boundary count (<=8),
inserts fill color in boundary list, reads x/y from +3/+5. Independent
scanline seed fill, 4-connected, includes fill color as stop, reads
active planes. Solid color only; tile bit7 rejected. Seed stack
9A60..9DFF (232 seeds), bounded; overflow returns error 41h with
partial drawing. No executable RAM or emulator assistance. Large
or intricate regions may exceed the seed capacity; exact stock
boundary behavior, active mask handling and performance need testing.

### Solid PAINT byte optimization

Confirmed stock mailbox for PAINT (200,200),4,7: 00 00 18 00 C8
00 C8 04 01 07. User subsequently verified PAINT (200,200),2,7
inside the 100,100–400,300 outline; slow but correct. New implementation
caches eight exact boundary decisions per VRAM byte, skips homogeneous
bytes during horizontal and neighbor scans, and writes full interior
bytes with one graphics-aperture store using AFE1 write/preserve masks.
Partial bytes retain per-pixel writes. Cache invalidated before span
writes. Seed stack and boundary semantics unchanged. New regression
covers unaligned edges, mixed pixels, inactive-plane preservation.
User subsequently confirmed the speedup after branch fix c8bbf44.
No measured timings or current full CTest results were supplied. CIRCLE matches source emulator; no
ROM aspect correction planned (host CRT aspect option separate).

## EXT-5D initial block transfer

Stock ROM reinspection: CB B8..CB DF gives 1B=F258, 1C=F45B,
1D=F3B2, 1E=F5BC, 23=F255. EC71 copies four coordinate words
from +3..+10; F3B2 iterates selected planes 1,2,4, F3E2 reads
rows and F302 returns up to 124 bytes with CACB continuation.
F4D9/F53A for 1E read mode +12, count +13, initial data +14;
F590 requests continuation and reads count +3/data +4. F6A7 mode
jump table is 0,2,3,4,5 (1 rejected). Initial independent subset
implements byte-aligned inclusive rectangles only (x1 multiple of 8,
x2 ends in 7), raw plane-major bytes, 64h continuation and modes
0 replace, 2 OR, 3 AND, 4 XOR, 5 inverted replace. Exact partial-byte
packing, stock flag/error behavior and F-BASIC format selection still
need verification. 1B/1C/23 were absent at that revision, not successful stubs.
Tests cover aligned GET/PUT, plane ordering, rejecting unaligned
requests and GET continuation. No assembly or integration test run
in the development environment. DEMO's unaligned GET@/PUT@ cannot
be claimed supported yet. Capture BASIC G-mode command/reply to
identify the actual format before extending the implementation.

### EXT-5D packed rows

User reported build and all tests passed for initial 32eeec6.
1Dh/1Eh now accept arbitrary inclusive X coordinates. The independent
packing policy is MSB-first, ceil(width/8) bytes per row, zero GET
padding and ignored PUT padding. Shift across two physical bytes only
when requested bits cross the boundary; preserve surrounding bits for
all logical operations. Added unaligned GET/PUT/XOR and right-edge
regressions. Exact stock packing and BASIC G-mode selection remain
unconfirmed; 1B/1C/23 were still absent at that revision. No new build/test run here.

### EXT-5D selected-color bitmap commands

User reported build/tests passed for e3eb774. Reinspected supplied
20 KiB stock ROM: F258 clears A, F259 stores mode, F25C calls F2BA,
F26E reads +11 count (<=8), F274 reads colors from +12, F2DE..F2FB
prepares color-bit predicates, FCF5..FD54 matches selected colors
against active planes. F28B calls FCF5 per physical byte, F29E packs
row and F302 emits counted chunks. 1Bh is thus a one-bit color mask,
not a stream of color indices. 1Ch F45B/F4D9 uses color +11, mode
+12, count +13, bytes +14; F4C1 table dispatches per-color-bit OR,
AND-complement, XOR, or no-op. Implement 1Bh/1Ch with existing packed
row and continuation helpers. 1Ch modes 0,2,3,4,5 implemented as
transparent bitmap operations; mode1 (stock EC F1 uses private 7Ch)
remains rejected. 23h entry F255 sets mode1, calls same GET path but
also F6B3 per byte and copies nine extra bytes +20..+28; transformation
not yet established, remains absent. Reinspection of 1Eh F6A7 table
confirms modes 0 replace, 2 OR, 3 AND, 4 XOR, 5 complemented source;
no change to existing mapping. Synthetic tests added, not run here.
Actual F-BASIC G-mode request/reply and mask semantics still need
integration confirmation.

### EXT-5D composite GET (23h)

User reported build and tests passed for 19f81aa. Reopened supplied
stock display6809.bin and inspected F255..F3B1 and F6B3..F789.
F255 selects mode 1 and F260 copies nine bytes from 9F94h (+20)
to 9101h. F293 calls F6B3 with the graphics mask. F6B3 derives text
cell/raster coordinates from the graphics address, with branches for
40 columns and 20 rows; CE83 resolves the text VRAM address. It reads
attribute low 3 bits and reverse bit, checks the counted list at 9101h,
and uses EC3B (character code times 8 plus C000h) to get an ANK raster.
The 40-column path expands nibbles with F77A..F789. F774 restores the
graphics mask and ORs the generated text raster. With count zero,
F6B3 clears DP+F6 and skips text contribution. This verified subset
now routes 23h to 1Bh only when +20 is zero; other values return 41h.
Full text composition requires the compatible ANK font to be accessible
from firmware (currently renderer-owned), and geometry/raster rules.
Do not claim complete 23h support. Added 23h graphics-only/unsupported
cases and multi-chunk PUT (114+46) tests for both CPUs; not run here.

### F-BASIC integration checkpoint

DEMO uses GET @(438,91)-(567,111),B%,G,4 and
PUT @(437,90)-(566,110),B%,OR,1. The actual command and continuation
sequence for G has not yet been observed. Test with a small unaligned
rectangle, integer array, and GET/PUT in the same session; compare
against stock ROM. If needed stock entry breakpoints F258, F3B2,
F255, F45B, F5BC identify the command. Capture mailbox +0..+31 on
entry, and reply after completion before the next request. Do not
infer F-BASIC compatibility from self-generated ABI tests alone.

### EXT-5D F-BASIC bottom-edge fix

User reported GET@/PUT@ 130x21 copies with incomplete bottom line,
while source emulator with stock ROM draws it correctly. Stock F31F
subtracts start bit offset from DP+EE residual, shifts into retained
byte at 9122h; F390 adds residual to width and divides by eight;
F2B0..F2B8 flushes remaining bits only after the last row. Prior
1Bh/1Ch incorrectly padded every row (357 bytes vs 342 for 2730 bits).
Now mask transfer streams bits continuously across row and mailbox
boundaries; final padding only. Internal packed row helpers unchanged.
1Dh/1Eh remain row-padded pending separate plane-stream verification.
Added full 130x21 GET/PUT 3-chunk regression including final row and
zero padding. Not built or run here. 23h graphics-only shares fix.

### EXT-5D integration result

User confirmed the blue copied rectangle now draws completely after
1f9b124. BASIC GET@/PUT@ G-mode basic integration verified. Defer
23h text composition, 1Dh/1Eh exact plane packing and mode 1.

### EXT-5E initial JIS font operations

Reopened supplied stock display6809.bin (20 KiB, B000 base).
F979 loads U=9F83, X=9F84, A=+4 and B=+3; nonzero high byte
branches to E868, which reads sixteen AFF6 words into U. Implement
28h JIS raster reply at +3 using existing selector and font register.
F78A selects JIS mode, F78D ANK mode; common path reads +8/+10
coordinates, +3/+4 operation word (F7BA), +5 flags, +12 count,
+13 onward character codes (F83A..F85B). +6/+7 are transformation
parameters consumed at F8AA. Initial 27h subset accepts zero flags
and unit scale bytes 1/1, draws horizontal 16x16 JIS glyphs using
existing pixel operations. These restrictions and advance are
provisional pending BASIC trace. No console cursor/metadata changes.
19h ANK SYMBOL and 35h external glyphs remain absent. Stock E81C
reads JIS word +3 and copies 32 bytes from +5 into external glyph
storage; compatible RAM budget and lookup mapping need design.
28h ANK also needs access to compatible font data. Tests compare
27h VRAM with 28h raster; no local assembler/build/test run.

### EXT-5E ANK font data and SYMBOL

User reported afcc890 build and tests passed. The configured 4096-byte
ANK image is copied into compatible ROM EFF0..FFEF at image load,
identified by eight-byte FM11ANK1 marker at EFE8. Both load orders
are supported. Stock images lacking marker are unchanged, vectors
untouched. No guest I/O extensions or drawing HLE. Raw 8x16 LSB-first
font is combined in pairs and bit-reversed by firmware to obtain
8x8 MSB-first rasters. Initial 19h horizontal unit-scale ANK symbol
and 28h ANK 8-byte raster share this data with the JIS symbol loop.
8x8 format and unit-scale ABI remain provisional pending actual BASIC
comparison. New tests cover asymmetric glyph, two-character drawing,
font load order and stock ROM isolation. ROM payload must fit before
EFE8 (negative fill should fail assembly if not); no local assembly
or CTest run. External glyphs, transformations and 23h text composition
remain pending. Physical ROM usage needs font preinserted.

### EXT-5E SYMBOL scaling and rotations

User reported f77f5a5 build and tests passed. Stock binary rechecked:
F79D..F7B0 selects 8 ANK rows or 16 with flag bit7 (32 bytes for
JIS). F7D1..F7FD swaps coordinate pointers for odd orientations;
F80A..F82F uses orientation-dependent signs for +6/+7 scaling.
F88A..F93A traverses glyph columns and rasters separately. Implement
source-axis replication, orientation vectors (0: +x,+y; 1: -y,+x;
2: -x,-y; 3: +y,-x), glyph advance along first vector, and clipping
via existing gfx_pixel. Bit7 ANK duplicates the eight base rows.
F979 branches to F98D for ANK with B=0; F9A3..F9B8 duplicates
8 raster bytes, so 28h ANK reply corrected to 16 bytes. Added tests
for unequal scale, all rotations, two-character advance, bit7 and
rotated JIS. Exact scaled-pixel anchoring/stock comparison and BASIC
SYMBOL ABI still need real execution; no local build/CTest run.
External glyphs remain pending: stock E8A9 accepts 7521..7E7E
and E96C selects graphics-plane storage, needs page/address mapping
verified before allocating it; avoid overwriting visible VRAM.

### EXT-5E external glyphs

User reported 7eb0f2e build and tests passed. Reopened supplied stock
20 KiB display ROM: E81C reads code +3 and copies 16 words from +5;
E8A9 checks 75h..7Eh/21h..7Eh and computes ((ku-75h)*94+ten-21h)*32;
E96C sets AFE1=BCh, AFE3=10h, or in 200-line mode AFE3=18h when
offset>=3E80h and subtracts 3E80h. AFE8/9 cleared. Implement this
mapping with register preservation. Storage is mode-dependent, reserved
third-plane graphics pages, not persistent across graphics erases or
mode changes; same trade-off as stock mapping, no additional RAM bank.
35h writes 32 bytes; 28h and 27h read external glyphs; 34h direct
console JIS uses same glyph source. External glyph copied into 32-byte
scratch before graphics drawing, to avoid mapping conflicts. Normal
JIS uses AFF6 as before. Tests cover endpoints, page threshold, readback,
SYMBOL rendering, invalid code and restoration; no local build/CTest.
F-BASIC SYMBOL integration and exact transformation comparison remain.

### EXT-5E console external glyph coverage

User reported 0783d0c build and tests passed. Shift-JIS stream now
uses shared JIS font source, including external codes, after any
line wrap/scroll; validation before wrap preserves invalid-code behavior.
Added 34h external glyph console rendering and stream EB40h (JIS
7521h), cursor, and overwrite regressions. No local build/test run.
Remaining validation: actual F-BASIC SYMBOL calls and stock visual
comparison. Synthetic mailbox tests do not establish full BASIC ABI.

### EXT-5E BASIC verification / EXT-5F direct I/O

User confirmed SYMBOL (x,y),"FM-11",sx,sy,color displays identically
in source emulator and compatible firmware for unit, unequal, 2x and
3x scales. Color zero is black; the fifth argument is color, not
rotation. BASIC rotation syntax remains unverified; mailbox rotation
regressions passed. EXT-5E is sufficient for the known DEMO use.

EXT-5F audit: MainBoard::writeIo already handles FD98..FD9F (low
four palette bits), FDA0 display control, and FD03 beeper. Main6809Board
forwards palette and sound writes; Main8088Bus also forwards them.
SDL software remaps graphics indices through mainDisplayPalette;
OpenGlRenderer captures the same palette into shader uniforms. Both
paths use referenceColor. Stage 2-D beeper_device covers both CPUs,
continuous/pulse/reset, 1200Hz and 205ms, host/virtual timing.
No firmware or device change needed for these known operations.
Extended display_control regression covers full palette animation,
background, high bits, 8088 path, unchanged VRAM, reset and one-shot
sound independence. No local build/test run. Physical FM-11 beep
semantics and whole DEMO execution still need verification. Do not
claim all direct I/O is covered without running DEMO. EXT-5G is full
DEMO integration (including chained programs and DATA files).

### EXT-5F FM-11 sound correction

User observed no sound for F-BASIC BEEP/startup even with stock ROM.
Inspected supplied fm11_x64_v128(1).zip MainCpu.cpp:1114,1962,3109
and SubCpu.cpp:268,366,494. Replaced FM-7-derived gates and fixed
one-shot with FM-11 two independent gates, PTM latch note mapping,
AFF8/AFF9 read-on/write-off, bit7 FD03, reset and square-wave mix.
Removed obsolete machine virtual pulse timing. Updated SDL self-test,
beeper_device and display_control tests. MIDI timbre not replicated.
No local build/CTest; actual BASIC listening check pending.

### EXT-5F timbre refinement

User confirmed sound now works; timbre differs from source emulator.
Replace hard square with softened band-limited GM square lead approximation
(odd harmonics and short attack/settling). Pitch/gates unchanged. Added
spectral and attack regressions; no local full build or listening test.

### EXT-5G graphics clear / color fill

User accepted refined beeper timbre; EXT-5F complete for DEMO.
User then reported old graphics remain when DEMO changes screens.
Rechecked supplied stock display6809.bin D00F..D025: stores +3 at
DP+7C, loads page length from DP+85, computes (color & DP+7E)
OR DP+91, writes AFE1, loads FF and branches to CFF0 fill routine.
D0AD..D0CA derives DP+7E active planes and DP+91 complement shifted
by three. Source SubCpu.cpp SetMemByte confirms unselected and
unpreserved planes clear to zero. Therefore 25h is a color fill,
not a plane erase mask. Previous zero argument incorrectly returned
without touching VRAM. Corrected fill and preserve mask; synthetic
clears now use color zero, with new nonzero fill, inactive-plane,
400/200-line active-page isolation and status regressions. No local
build/CTest or full DEMO run; exact failing mailbox not traced.

### EXT-5G JIS graphics strings

User confirmed DEMO screen clearing fixed; several text screens,
particularly stacked graphs, fail. Reopened supplied stock ROM:
F83A..F855 iterates JIS words and calls E868; E868..E8A8 provides
zero raster on invalid ROM/external code (rather than aborting the
string). E8D3 masks high-byte bit 7 for ROM lookup; F7A1..F7AD
masks orientation bits rather than rejecting unrelated flags.
Compatible 27h now skips invalid glyph pixels while advancing by
full scaled character width, accepts high-bit ROM JIS aliases and
ignores unused orientation flags. Added mixed valid/zero/aliased
JIS and leading blank scaled-string regressions. Actual PRINT@
mailbox not captured; these changes fix verified stock differences,
not proof that all DEMO text faults are resolved. Tile PAINT pending.
No local build/CTest or DEMO run.

### EXT-5G READ FONT ABI correction

User-provided printat-stock.log captured three stock F979 requests
for PRINT@ (100,100),&H472F,&H376E,&H467C. Headers are
00 00 28 FF 47 2F / 00 00 28 FF 37 6E / 00 00 28 FF 46 7C.
Subsequent snapshots retain the previous glyph raster starting at +6
(e.g. 64 00 73 00 for the first glyph), confirming request type +3,
JIS word +4/+5 and output +6 rather than +3. Corrected 28h and
all its synthetic tests. ANK type zero uses code +5 as inferred
from the common word field; actual ANK request trace not yet obtained.
No local build/CTest or F-BASIC execution.

### EXT-5G READ FONT response offset correction

User reported recognizable but horizontally displaced/corrupted JIS
rasters after c4dfbee. Direct inspection of supplied display6809.bin
(B000 base) confirms F979=CE 9F 83 (LDU #9F83), F97C=BE 9F 84
(LDX $9F84), F97F=B6 9F 84, F982=F6 9F 83, F987=10 2B EE DD
(LBMI E868). E888=FC AF F6 ED C1 (LDD $AFF6; STD ,U++).
Response overwrites request from +3. Previous log snapshots contained
new request bytes +3..5 overwriting first three previous raster bytes;
+6 was NOT the response start. Correct JIS type by sign bit, request
word +4/+5, reply +3. F985 BEQ F991 and F98D CMPB #8/BNE F9A3:
ANK code +4, mode 0/8 returns 8 bytes, other nonnegative modes 16
(duplicated rows). Both return at +3. Corrected tests with independent
known JIS raster and ANK length sentinels. No local build/CTest.

### EXT-5G READ FONT blank glyph

User confirmed correct PRINT@ 年月日 and most stacked graph text,
but garbage in full-width spaces. DEMO uses numeric JIS 0000.
28h still returned gfx_bad on font_select_jis failure, leaving the
request and previous raster in the reply. Match stock E868 blank
raster behavior: overwrite exactly 32 bytes at +3 with zero and
return success. No change to valid JIS/external glyphs or ANK.
Regression prefills reply with garbage and checks 0000, 2020,
2120, 7421, response boundary and subsequent valid glyph. Actual
space request not captured; no local build/CTest or DEMO run.

### EXT-5G cursor order regression rollback

User reports row/column reversal in 3f153fe breaks the previously
working horizontal HIGH scroll, and does not fix AD2 positioning.
Revert that change and its tests. Do not infer the native 12h wire
order from register names or 04h/05h reply prefixes alone. Capture
actual stock requests for the failing AD2 and sales slip positioning
before changing console behavior again. No local CTest run.

### EXT-5G LOCATE: missing console parameters query

Reopened supplied F-BASIC disk, decoded DEMO tokenized lines 2660,
2670, 2770 and 4120, 4370–4390. LOCATE A3 dispatch entry points to
D621 (raw disk 4BF5; code mapping +4F00). D621 calls E80C; E813
sets command 0A at 01B7; E81A reads returned coordinate word 01B8
and E81D stores it at 030B. D69D compares the desired coordinates
against 030B and D6A1 branches to E89B only if different. E89B
emits 12h,column,row. The compatible ROM had no 0Ah handler and
returned 46h instead of current coordinates. Thus LOCATE can skip
an essential position change on stale/equal data; omitted arguments
also use the invalid query result. Stock CC99 stores width at DP+5D,
CCB6 stores row limit at +68, confirming D2D6 uses column,row.
Do not reverse the existing parser.

Executed stock DE58 directly in the supplied original Sim09 CPU
core with seeded state; +3..+14 returned 22 11 07 A5 50 14 00
13 01 56 D3 A5 (A5 sentinels unchanged). Executed actual F-BASIC
D69D/D6A1: target 0,0 with stale 0,0 skips to D6A5, while actual
34,17 takes E89B. This demonstrates the failure mechanism without
requiring full-system execution. Added 0Ah current column,row,
attribute, dimensions, full-screen region and flags reply; leaves
+6 unchanged. Stock window/reserved-last-row functionality remains
outside the existing compatible 01h subset. Regression tests check
40/80 columns, optimized LOCATE, high-column date fields, scroll,
partial control sequence, flags and direct JIS glyph. No local
assembly/CTest or full DEMO execution; user confirmation required.

### EXT-5G READ FONT ROM sentinel

User confirms LOCATE fix, remaining vertical line before day digit 1.
Actual DEMO tokenized line 4390 at raw disk offset 54DB1 sets
A$="# ! #1" without spaces (bytes 23 21 23 31); subroutine
4980..5080 processes pairs as JIS codes. 2321 is unassigned;
2331 is full-width 1. Supplied kanji.bin and kanji-fixed.bin at
selector 0061h contain 16 consecutive 0001h words, exactly a
one-pixel vertical line. Stock E875 LDD AFF6 / E878 CMPD #0001 /
E87C BNE E88B / E87E CLRA CLRB / E880 STD ,U++ returns a blank
32-byte raster on the sentinel. External VRAM route E893 bypasses
this check. Implemented the same first-raster test only on the
ROM READ FONT route. Added 2321/2331 regression with actual sentinel
and synthetic valid digit data. No local build/CTest or DEMO run.

### EXT-5G sentinel correction across font consumers

User reports 66dc44a did not fix the vertical line with either ROM.
Reopened actual DEMO bytes: 4390 LOCATE 74,2:A$="# ! #1" (without
spaces):C=4:GOSUB 4980; 5000 extracts two bytes; 5010 and 5030
execute token F7 KANJI A2$;, not PRINT@. Previous attribution to
PRINT@ was incorrect. Stock E5D5 KANJI OUT reaches E605 JSR E868;
E875 checks first raster 0001h. Both supplied ROM files contain
32 bytes of repeated 0001h at 0C20h. Compatible 34h and stream
KANJI used font_select_jis/font_next_jis without the 28h-only
sentinel test; 27h likewise. Move sentinel handling into the
shared font source: cache first valid ROM raster, then stream
remaining rows; blank mode supplies zero rasters; external mode
unchanged. 34h still draws zero rows (and reverse attributes as
before), rather than skipping the glyph and leaving stale pixels.
Add date-pair console VRAM and SYMBOL regressions, retain 28h tests.
No local assembly/CTest or full guest execution; user retest needed.

### EXT-5G tile PAINT

Stock F9BA/F9DC: x/y +3/+5, fill +7 (bit7 selects tile),
count +8, eight boundary slots +9..+16. F9EB..F9F6 validates
fixed +17 height 1..36 and excludes the solid fill color from
the boundary list. FF05 computes absolute Y modulo height and
selects a three-byte row from +18; FEAC/FF1B use byte-aligned
horizontal phase and mask partial edges. FE13 checks that the
entire span already matches the tile, not individual pixels.
Implemented in existing bounded scanline fill: compare/replace
active plane bytes under edge mask, skip neighbor expansion for
an unchanged span, preserve inactive planes and solid path.
As in the stock span-match approach, pre-existing exactly matching
spans are treated as completed; exact traversal on intricate regions
and clipping beyond the existing full-screen subset remain unverified.
Added regression for three-row tile with zero-color pixels, phase,
partial edges, repeat, invalid heights and inactive planes. No local
assembly/CTest or DEMO execution (git network and lwasm unavailable).

### EXT-5G patterned LINE

DEMO-1 tokenized program at raw 56F03: monthly sales trend graph
lines 4450 and 4480 use LINE ..., ,C,,&HCFFC. Other chart lines
4900 and 5040 use DDDD and AAAA. Stock 15h EE5C reads shape
+13; EF0F..EF1A selects patterned line for 3, patterned outline
for >=4. EE60 initializes phase 8000h; F1ED rotates right and
ANDs with +14/+15, skips zero bits. Compatible cmd_linegfx
previously rejected all shapes >2 (41h), so these lines were not
rendered. Implemented rotating mask in 15h line renderer and
outline subset. Solid LINE and CONNECT retain unpatterned behavior.
Outline traversal currently row-major rather than stock edge order;
phase on patterned rectangles is not yet stock-exact. 36h remains
separate/unimplemented; not needed for the 15h patterned path.
Regression tests for CFFC, reverse diagonal, zero mask and solid
reset. No local assembly/CTest or DEMO execution.

### Graphics performance pass 1: solid axis lines and rectangles

Solid horizontal/vertical LINE and CONNECT segments use a shared
byte-span rectangle engine. LINE B/BF use disjoint spans, with
XOR corners touched once. Compute start address, byte width, edge
masks and full-byte AFE1 control once; advance rows by 80. Full
bytes in replace modes 0/1 use one write for all active planes;
partial bytes and OR/AND/XOR preserve outside pixels and inactive
planes. Patterned lines/rectangles and diagonal Bresenham remain
on the existing path. No emulator-side acceleration. Added raw
VRAM tests for reversed endpoints, degenerate rectangles, modes
0..4, inactive planes and reverse CONNECT XOR joints. No local
assembly, CTest or cycle measurements; verify firmware size and
performance on build. Existing clipping semantics retained.

### Graphics performance pass 2: general and patterned lines

Replace per-point address multiplication and plane setup with a
single initial gfx_address calculation, incremental bit/address
updates (+/-1 on byte crossing, +/-80 on Y step), major-axis
point count and byte-mask accumulation. Retain original inclusive
Bresenham comparisons and MSB-first 16-bit style progression;
CONNECT shared vertex skip remains intact, including repeated
points. Precompute up to three AFE1/read-modify-write operations
from active planes, color and mode once per segment. Flush only
nonzero byte masks; no change to clipping or AFE3 page. Solid
axis/rectangle paths from pass 1 remain in use. Patterned outline
still uses prior row-major renderer and phase. Added independent
reference Bresenham VRAM comparisons across octants, ties, modes,
styles, inactive planes and CONNECT XOR joints. No local assembly,
CTest or cycle benchmark; firmware size and speed unverified.

### Graphics performance pass 3: PAINT and filled CIRCLE

Actual F-BASIC V50L1 disk raw offset 5E13C, DEMO-2 line 3590:
CIRCLE (X,Y),30,0,,,,F:CIRCLE (X,Y),30,7. F-BASIC graphics
module loaded at 8000h from raw F700h: 8A34 tests ASCII F,
8A3C sets 0180h; 8B38 checks it and branches to radial path;
8C19 copies center and endpoint, 8C35 clears shape, 8C38 loads
36h and calls 84CE (stores command in mailbox +2). Stock
EE59 sets flag C7, EFA6 selects EFD7 instead of ordinary
F16B; inclusive dx+1/dy+1, drawing intermediate Y steps
when accumulator exceeds dx+1, equality advances both.
Previously 36h was absent. Added stock-coverage radial path
sharing incremental byte accumulation and plane ops. Solid axes
use existing fast spans. Tests compare stock-loop reference and
black radial fan; full CIRCLE F guest execution still unverified.

PAINT: precompute compact boundary-color plane triples once;
compare mixed bytes via XOR/OR/NOT, cache Y*80 per scanned row;
reuse fast_rectangle for solid spans, including edge masks and
one AFE1 setup for full-byte interior. Tile span now computes
addresses/masks once and traverses each active plane contiguously,
one AFE1 setup per plane/span, retains exact whole-span changed
flag. Existing traversal/stack and whole-span tile stopping
semantics retained (not a new flood-fill algorithm). Added black
fill with two mixed boundary colors; existing tile and solid
regressions remain. No local assembly/CTest or cycle measurement.

### Graphics performance pass 4: SYMBOL and full-width text

Unrotated unit-scale 19h/27h convert each glyph raster into
at most three physical-byte masks (arbitrary X alignment), use
precomputed logical plane operations and incremental +80 address.
Zero bits remain transparent for all modes. Right/bottom clipping
is retained. Unrotated scaled glyphs merge adjacent set source bits
into clipped rectangular runs using the fast span engine. Rotated
symbols retain the general renderer. ANK doubled rows, external
JIS, invalid/sentinel JIS and string advance are unchanged.
34h and Shift-JIS console output already used two bytes per raster;
optimize further with no-wrap word stores, direct ROM raster reads
after cached first row, and avoid erasing a same-cell glyph pair
before completely overwriting it. Wrap, reverse, external and blank
paths retained. 28h READ FONT likewise streams normal ROM rows
without per-raster source dispatch; sentinel directly zero-fills.
Added raw VRAM checks for alignments, clipping, scale, logical modes,
inactive planes and same-cell overwrite/retirement. Existing rotated,
external, reverse and sentinel tests retained. No local assembly,
CTest, ROM size verification or measured cycle counts.

### Graphics performance pass 5: HD6309 native instructions

Native-only Q stores in 25h graphics erase (16 bytes per iteration,
exact 16/32KiB aperture) and solid rectangle interior (4-byte groups,
last edge byte excluded, scalar tail). Native D shifts/NEGD and
ADDR W,D in address, line, PAINT and SYMBOL hot paths avoid paired
8-bit shifts and stack temporaries. 35h external glyph store and
external glyph fetch use TFM for exactly 32 bytes (W=32), leaving
mapping/restore unchanged. 28h blank reply uses eight STQ stores.
6809 branches unchanged; no emulator drawing assistance. Existing
native tests cover external font, page erase, blank reply, lines,
PAINT and symbols; added solid-span Q group/tail edge coverage.
No local assembly/CTest or cycle measurements; speed and ROM
size still require verification on user build.

Native regression exit 172: TFM W=31 transfers only 31 bytes under
hardware-verified zero-termination semantics (StepTfm and
cpu6309_tfm_interrupt). Correct both external font copies to W=32.
Check all 32 stored VRAM bytes independently and print readback
mismatch index. No CPU core change. Local CTest not run.

### EXT-6A/B F-BASIC86 console Kanji

Direct 34h metadata now accepts either 20h or 87h once per cell,
independent of reverse attribute; ordinary subsequent overwrites retire
that glyph. 40-column mode uses one 16-pixel cell per JIS glyph,
including stream advance, right edge, metadata and erase. AFE1 masks
color by active graphics planes and preserves inactive planes on draw
and erase. Tests exercise both placeholders, 40-column right edge,
stream wrap and inactive-plane preservation. These are synthetic
regressions, not a verified full F-BASIC86 DEMO run. Stock flag/page
semantics and other commands remain for subsequent comparison.

### EXT-6A/B follow-up: F-BASIC86 cursor positioning

Actual FBASIC.CMD 84E7h emits ESC = row+20h,column+20h through
8408h; A203h jumps to that routine when position changes.
Implement this sequence alongside existing native 12h column,row,
with bounds checking and persistent parser state. Tests cover
position query, horizontal overwrite, invalid coordinates and
native positioning. CP/M-86 also has escape processing; exact
DEMO runtime mailbox path and guest behavior remain unverified.

### EXT-6C F-BASIC86 PRINT@ mask color

Actual sorted D88 payload at 22769h..227EEh requests 28h with
negative type and JIS word, moves 32 returned bytes into 1Ch
payload, sends a 16x16 rectangle and the original color byte
from DS:0A95h. Mode is 0 for color <=7, 5 otherwise. Stock
F45Bh reads color/mode at 9F8Bh/9F8Ch; ECF1h selects per-plane
operations from F4C1h using the low three color bits. F52Bh
checks mode 5 and F5B4h..F5B8h complements incoming bytes.
The compatible 1Ch previously rejected color >7. Mask the
color instead, retaining mode 5, continuous bitmap packing,
clipping rules and active-plane preservation. Existing 28h
request/reply offsets and raster inversion path need no change
for this case. Regression sends all sixteen PRINT@ colors with
actual READ FONT raster, unaligned X, guard pixels and one
inactive plane; compares each pixel against an independent
bit predicate. Mode 1 (stock default selection), other clipping
semantics and full guest execution remain outside this change.
No local assembler or CTest execution.

### EXT-6D graphics origins and console control subset

Stock 26h D0D9..D10A: +3 zero absolute, nonzero relative,
+4/+5 big-endian word; D0CD indexes four page origins by
(page & 18h)>>2. 21h restores access origin, 22h display origin,
26h changes display origin only if active and displayed pages match.
Compatible console scroll uses the same hardware origin instead of
adding a second software offset in graphics_address. Explicit page or
origin changes discard Kanji ownership metadata without erasing pixels.
Stock D3A0..D3DC checks low flag 6 and high flag 14 for coupled
hardware scrolling. Implement text-only scrolling for flag 6 set,
flag 14 clear, preserving existing coupled behavior otherwise.
Stock alternate control table CC3E differs from CBFE: implement
0B up, 0C next cell, 1A clear, 1E home, 12/1C/1D/1F no-op.
Regional console/window handling, alternate 0E/0F modes and other
flag combinations remain incomplete. Tests exercise absolute/relative
origins, page isolation, drawing offset, scroll and alternate controls.
No local assembly or CTest execution.

### EXT-6E timer SET (3Dh)

Stock ROM dispatch CBF6 = E4AC. E4AC..E4D1 complements DP+2B,
loads X=9F83, Y=902C, loads mask/control with LDD ,X++, shifts
mask bit 0 to select the control byte, then processes four fixed
four-byte slots using LSRA and two LDU/STU pairs. Skipped slots
still advance X/Y by four. Bits 5..7 are ignored. The compatible
implementation stores the same 17-byte layout at 91E4..91F4,
zeroed by reset. No input range validation is added. Tests check
all slots, partial selection, unused bits and control-only updates.
The 3Eh snapshot, NMI time progression, events and 40h clock display
are not yet implemented; this is only the setting ABI. Tests inspect
private RAM until 3Eh exists. No local assembly or CTest execution.

### EXT-6E 3Eh snapshot and periodic timer counters

Stock E4D4 copies 17 bytes from 902C to 9F84; +3 unchanged.
E510..E57C increments the four time bytes backwards from 9030,
using E5D1 limits 50,60,60,24. Compare equality, not >=.
Control bit 3 enables midnight event 40h; bit 0 enables exact
alarm match event 10h. 32-bit down count at 9035..9038 decrements
unconditionally, including zero underflow; zero arrival reloads
9039..903C. Bit 1 enables event 20h; bit 2 clears bit 1 after
that event. Compatible NMI updates the same state, accumulating
pending event bits without yet asserting SUB EVENT. Lock protects
SET and READ from NMI; deferred ticks are drained on next NMI
rather than immediately on unlock as stock. Existing emulator NMI
cadence is unchanged (60000 sub-CPU cycles, not guaranteed 50 Hz
at arbitrary configured speeds). Test uses the existing periodic
NMI, checks midnight/alarm/reload/one-shot behavior and snapshot
layout. No local assembly or CTest execution. 40h and event
publication remain unimplemented.

### 50 Hz display NMI timebase

Periodic NMI now uses 20 ms elapsed host time in the realtime display
worker and 20 ms virtual time in deterministic scheduling. CPU cycle
credit remains independent; uncapped elapsed time feeds NMI even when
CPU credit is capped. HALT delays delivery (ticks queued), reset mask
suppresses ticks, debugger pause freezes the worker timebase. NMI and
keyboard service execute on the display CPU thread at instruction
boundaries. Timing tests cover 1/2/8 MHz deterministic and real-time
multipliers, reset and pause. Hardware HALT edge retention is a modeling
choice, not verified against physical circuitry. No local test run.

### EXT-6E timer events and clock display

Verified stock SubRom.h D032..D056, E221, E510..E5D4 and
CB39..CB78. 40h +3 nonzero enables, zero disables; +4 attribute
masked to 3Fh; +5 column >= width and +6 row >=25 become zero.
Enable sets bit 0; seconds carry sets bit 1 (E221); only flags 3
trigger display. E58C..E5CC writes HH:MM:SS and retains bit 7 of
existing text attributes. E524 uses BLO, so >= limit resets (fix
previous equality-only implementation). Compatible foreground
renders at idle rather than directly in NMI, avoiding reentrancy
in text operations; disable leaves displayed characters intact.
Timer event bits 10/20/40 coalesce; common ACK gate handles both
keyboard and timer events independently of keyboard enable.
Stock event payload X is not defined for timer notifications;
compatible ROM writes zero to FD21/22. Event arbitration prioritizes
pending timer events after ACK. No blocking inside NMI. Tests cover
combined event, pending while unacked, clock display/attribute,
cursor preservation and disable. No local assembly or CTest run.

Clock regression follow-up: stock E57C invokes clock rendering during NMI.
Move compatible rendering into the same interrupt path, so blocking 04h
line input and 29h key waits do not starve clock updates. Test verifies
text changes during a BUSY 04h request without any key input.

### EXT-6E CONTINUE / TEST / CALL MACHINE

64h CONTINUE already handles supported string and graphics block
transfers; standalone 64h returns 46h. Stock CACAh..CB01h instead
uses a suspended call frame and rejects unrelated commands mid-transfer;
compatible existing saved-state model is retained (not all stock transfer
commands are implemented). 3Fh TEST at FF5Ch starts at mailbox 9F8Bh:
90h or negative signed result of SUBA #90h terminates; 91h copies
from source to destination for count bytes (three BE words; zero count
skips); 92h loads new stream address; 93h calls address and restores X;
other selectors return 46h. 7Fh CALL MACHINE at CA65h JSR 9F83h,
then normal completion. Both execute actual guest code/memory operations,
not HLE. Stock private RAM and internal ROM entry addresses are not
compatible; callers must return RTS and preserve required state. Tests
exercise inline call, TEST copy/jump/call/zero count/invalid selector,
and unexpected CONTINUE; existing tests cover valid continuations.
No local build or CTest run.

### EXT-6E keyboard expansion

Stock E421/E46B: PF 1..10, length <=15. 2Ah preserves slot
interrupt bit, 2Bh returns length in +3 and fixed data at +4.
E486: 2Ch takes a BE ten-bit PF interrupt mask (bit0 PF1).
Compatible table is at A000..A09F, cleared on reset. Cooked 29h
and line input expand ordinary PF1..10 definitions, status counts
and peeks include expanded characters. Raw 2Dh remains unchanged.
2Ch stores IRQ attributes but publication of PF-specific SUB EVENT,
shifted PF11..20 mapping, extended-key conversion, default PF strings
and complete stock buffer semantics remain pending. Tests cover
configuration, readback, bounds, count/peek, consumption and raw input.
No local assembly or CTest run.

### EXT-6E keyboard follow-up

Stock ROM C9B5 allocates a zero-cleared PF table (C944 clears the
RAM first); no default strings are present. E460 masks the low nibble
of the raw key, so shifted PF keys 21h..2Ah share PF1..10 definitions.
E310..E323 calculates special-key index as (raw >> 5)*10 + (raw & 0Fh).
Copy exact 30-byte tables at C880 and C89E; CE0D/CE15 selects them by
console flag 8. Raw 2Dh retains the original hardware key codes.
E3EE..E400 checks interrupt attribute and emits event 08h with raw
flags/code as FD21/22, independent of console flag 12. Compatible FIRQ
queues such PFs separately, publishes on the existing common ACK path,
and services timer/PF events during blocking 04h/29h as well as READY.
PF definitions and masks update with FIRQ masked. Tests cover empty
initial slots, Shift-PF, native/alternate special tables, PF events,
ACK ordering, and separation from ordinary input. Compatible FIFO
capacity, event timing/arbitration and handling of other undocumented
raw key values still differ from stock; full stock buffer layout is not
reproduced. No local assembly or CTest run.

EXT-6E console: 06/07/08/09 ANK block transfer and 11 completion event added; see CONSOLE-COMMANDS.md. 0D, 10, 13, 20 remain pending; regional 01/02 and Kanji block formats incomplete.

EXT-6E: 02/0D region selection for full-screen geometry, 10 ANK copy implemented. Actual subregions, Kanji copy, clipping, 13/20 remain pending.

EXT-6E: 01/0A region geometry, 02/0D region erase and ANK partial scroll implemented. Kanji raster movement, detailed console flags/geometry and 13/20 remain pending.

EXT-6E: 08/09 extended to compatible 40-column JIS records; exact stock wire behavior pending. 13 idle response implemented. 06/07 raw byte format retained. 20 character line and detailed 10 attribute/clipping behavior remain pending.

### EXT-6E color replacement and graphics copy

Stock ED91 calls EC71 for two coordinate pairs +3..10, initializes
an identity mapping, accepts count +11 <=8 and old/new color pairs
+12 onwards, masks colors to 3 bits. Compatible replacement reads
selected planes per pixel before writing new color, so mappings do
not cascade. Rectangle normalized/clamped using existing helpers.
Stock E998 reads source page/planes +3, source byte offset +4,
width +6, height +8, destination page/planes +10, destination byte
offset +11. Width max 80, height max 400, stock adjusts for ring
wrap. Initial independent implementation copies common planes only,
rejects wrapping/out-of-range rectangles, buffers each raster row
and reverses row traversal for overlap on same page. Restores AFE1/3
and access origin. Stock independent source/destination plane mask
semantics, wrapping and clipping still need verification. Tests
416..418 cover color replacement and overlap. 1F at BD1F is an
interactive keyboard-driven cursor routine; 20 at EE1D uses
character line coordinates and mode flags; both remain unimplemented.
No local assembly or CTest run.

### EXT-6E remaining command handlers

Actual stock ROM reinspection: B003 jumps BD1F; BD22..BD46 reads
color +3, count +4 (1..10), X/Y +5/+7, BD6D..BD8D accepts CR and
numeric movement step (0=10); BEBC lists 1E/1F/1D/1C and shifted
19/1A/02/06 movement. BD9F..BDB1 returns zero status and coordinate
words from +4. Independent compatible implementation draws/removes
an XOR cross, accepts up to ten points, clamps to active graphics
geometry, supports numeric steps and Ctrl-C error. Stock undo,
termination/event details, shifted movement distinction, marker shape
and keyboard modes are not fully reproduced.
EE1D..EE59 reads +13 bits 2/3 separately from low two shape bits,
validates low bytes of cell coordinates +6/8/10/12, clears their high
bytes and enters shared line routine; F00B..F03B stores +4 character
and optionally +3 attribute, with bit3 invoking Kanji handling.
Independent text Bresenham and outline/filled rectangle preserve
cursor and ring position; attributes retain high two bits, bit3
retires tracked glyph. Exact stock Kanji edge semantics and invalid
coordinate fallback remain partial. Tests 419..424 cover diagonal,
filled box, two-point selection, XOR restoration, count rejection.
No local assembly or CTest run. All identified command numbers now
have handlers, but no claim of complete stock compatibility.

JIS metadata moved from visible graphics VRAM to compatible private A100..A8CF backing RAM after user reported DEMO bottom-edge garbage (e527f38). User subsequently confirmed the DEMO garbage disappeared. No emulator changes; physical hardware portability of this private area is not assumed. See CONSOLE-COMMANDS.md.

### Patterned axis line optimization (post EXT-6E)

Reopened stock SubRom.h: EFA6 checks console/pattern flags and
axis lengths; F061..F0F7 contains specialized horizontal mask/span
operations for the unstyled path, whereas F1ED rotates the style
mask and F00B dispatches each selected point in the styled path.
DEMO-1 raw sorted disk offsets 5947Ah/594C3h contain &HCFFC in
lines 4450/4480 (including horizontal line from X=512 to 568).
Compatible prior gfx_line sent all styled lines through incremental
Bresenham, including axes. New horizontal path computes phase from
original endpoint, generates two alternating byte masks, clips only
edges and reuses line_prepare_ops/line_flush. Vertical path uses
constant bit and +/-80 stride, rotates style once per raster, no
Bresenham. Preserve original MSB-first phase in either direction,
transparent gaps, logical modes and inactive planes. General diagonal
and patterned outline paths unchanged. Tests 428/429 compare all
start alignments, reverse directions and logical modes with an
asymmetric pattern; prior CFFC and Bresenham regressions remain.
No local assembly, CTest or cycle benchmark; guest speedup unverified.

## Experimental subrom-ram-dev: text-cell Kanji ownership

Remove 2000-byte kmap (9200..99CF), retaining that range unallocated
until follow-up RAM-layout work. Zero character with attribute 40/C0
marks lead/trail, bit4 denotes pending direct placeholder; normal
attributes are masked to 3F, field bit7 remains independent on ANK.
Store JIS word and original attribute in three-byte records at
A100..ACB7 (existing emulator backing RAM, not physical RAM).
40 buckets per metadata row: col in 40-column mode, floor(col/2)
in 80-column mode. Nonoverlapping two-cell leads differ by >=2,
so odd-column starts do not collide. Keep maprow for code records
while ownership follows actual text ring. Retire old top before
advancing text origin; page/origin invalidation clears markers only.
Preserve consumed direct placeholders; raw/clipped read returns blank
rather than exposing marker. Native attribute command skips field
mark on glyphs; clock NMI skips glyph cells to avoid corrupting
ownership; character-line overwrite retires glyph irrespective of
bit3. These latter behaviors are experimental compatibility tradeoffs,
not claims of stock equivalence. Tests 430..433 plus existing glyph,
scroll, copy and page regressions. No local assembly or CTest run.

## Experimental RAM-2: private RAM layout

User reported RAM-1 build/CTest, Japanese CP/M-86 and both F-BASIC
DEMO variants successful (including scrolling). Relocate persistent
PF/console state from A000..A0E1 to 9200..92E1, and the single-row
editor from 99D0 to 9300. Raw FIFO and DP/scratch remain unchanged.
The only remaining firmware-private backing RAM allocation is the
3000-byte JIS/attribute table A100..ACB7. No emulator change.

| Range (inclusive) | Bytes | RAM-2 use |
|---|---:|---|
| 9000..91FF | 512 | DP, raw FIFO, graphics/timer state |
| 9200..92E1 | 226 | PF and persistent console state |
| 92E2 | 1 | Keyboard recognition NMI countdown |
| 92E3..92FF | 29 | Free |
| 9300..937F | 128 | Editor (80 bytes used) |
| 9380..97FF | 1152 | Free for RAM-5/workspace |
| 9800..99FF | 512 | Reserved executable drawing workspace (RAM-3) |
| 9A00..9A5F | 96 | Free |
| 9A60..9DFF | 928 | PAINT (232 four-byte seeds), shared scratch |
| 9E00..9E0F | 16 | Stack guard A55A repeated |
| 9E10..9F5F | 336 | Descending hardware S stack |
| 9F60..9F7F | 32 | Reserved |
| 9F80..9FFF | 128 | Mailbox (outside private RAM) |

S initial value remains 9F60; foreground JSR/PSHS and IRQ/FIRQ/NMI
share S. 6809 full interrupt frame 12 bytes, HD6309 native full
frame 14 bytes, short FIRQ frame 3 bytes plus explicit D/X saves.
NMI may interrupt foreground or FIRQ; FIRQ has bounded local calls
and NMI has no recursion. No independent U stack (U is a pointer).
336 bytes is an explicit conservative allocation, not a proven
worst-case bound. Arbitrary TEST/CALL MACHINE code is outside any
firmware stack bound. Guard is initialized at reset, not a runtime
trap; tests 434..437 check PF slot relocation, guard integrity and
untouched code workspace. Stack high-water measurement and actual
guest tests still needed. PAINT capacity deliberately unchanged until
RAM-5; no dynamic code generation yet. No local assembly/CTest run.

## Experimental RAM-3: generated masked-byte drawing kernel

User confirmed RAM-2 builds and all tests pass after 4ce9b40 restored
PF10 at the end of the relocation regression. Replace lineops/lineopend
and interpreted line_flush plane loop with a generated 6809 kernel at
9800. For each selected plane emit LDA #AFE1-control, STA >AFE1 and
copy one assembled ROM template (TFR B,A / ORA ,X or COMA / ANDA ,X
or EORA ,X / STA ,X). B=affected bits, X=physical VRAM aperture byte;
A/CC clobbered; B/X/Y/U preserved. Append RTS, including when no
operation is required. Maximum 37 bytes (3*12+1); reserved workspace
9800..99FF remains within normal private RAM. Cache key is active
plane mask, color, logical mode; reset clears validity. Page/origin
not embedded, so reuse is safe across page changes. Generation and
execution are foreground-only; NMI/FIRQ never touch kernel/state.
No native-only instruction needed, both CPU variants execute it.

Applies to general lines (15/16/36), patterned axes and nonrotated
unit-scale SYMBOL (19/27) paths sharing line_flush. Solid fast spans,
PAINT, rotated symbols and patterned outline path remain unchanged.
Generated code is independent implementation, not copied stock ROM.
Mode 0/1 replace, 2 OR, 3 AND, 4 XOR, inactive planes and zero masks
retain existing semantics. No per-byte plane loop or operation branch;
AFE1 still set per affected plane/byte. RAM-4 will address plane-major
span loops and 8-bit pattern optimization separately.

Tests 440..447 exercise all 8*8*5 plane/color/mode combinations,
exact emitted bytes, cached key, no-op kernel, workspace tail and
S-stack guard. Existing line/radial/SYMBOL regressions retained.
RAM-2 test 437 now checks only untouched tail beyond max kernel.
No local assembler/CTest or measured cycle counts; actual speedup
and ROM size require user verification.

## Experimental RAM-4: plane-major patterned axes

User confirmed RAM-3 builds and all CTest tests pass. Horizontal
axis path builds at most 80 masks at 9380..93CF once, clipping first
and last bytes. Iterate generated RAM-3 fragments once per plane,
select AFE1 once and dispatch to fixed SET/CLEAR/XOR ROM loops.
Equal high/low pattern bytes use constant mask for interior, and
native HD6309 uses ORR/ANDR/EORR W,D and two-byte stores; first/last
remain exact. Alternating patterns use prepared mask bytes.
Vertical path likewise selects a plane/operation once, resets the
style phase for each plane, advances by signed 80-byte stride and
skips unset pattern bits. No per-pixel AFE1 write. Generated masked
kernel remains for general lines and SYMBOL; pattern outline and
solid paths unchanged. RAM-3 code generation/cache ABI unchanged.
Tests 448/449 exercise repeated and alternating styles, reverse
order, edge lengths and long lines, all logical modes except mode 1
(which shares replace and is covered by RAM-3). Existing axis and
inactive-plane regressions remain. No local assembly/CTest or cycle
benchmark; guest speedup not measured.

## RAM-4 follow-up: MASK GET/PUT stream optimization

DEMO-1 stacked graph uses color-selected PUT@/GET@ (1C/1B),
not patterned LINE. The previous axis optimization did not reach
that bottleneck. Replace bit-by-bit wire loops with an MSB-first
16-bit reservoir and direct full-byte path. Residual bits persist
across row and 64h chunk boundaries; pad only at final wire byte.
1C compiles RAM-3 kernel once per transfer, shifts affected mask
once into at most two physical bytes, then invokes kernel for
nonzero masks. Mode 5 complements source before valid-tail mask
and uses replace kernel. Inactive planes and transparent gaps
preserved. 1B reads physical color bytes, evaluates only selected
predicates (precomputed 93D0..93E7), aligns combined mask once.
93E8 is deferred final GET flag. Plain planar 1D/1E untouched;
graphics-only 23 uses same GET path. Tests 450..455 cover all
alignments, narrow rows, 501x2 DEMO shape, all supported mask modes,
continuation and final padding against independent pixel model.
No local assembly, CTest or measured speed ratio.

## Experimental RAM-5: shared foreground workspace

User confirmed dramatic speedup in DEMO stacked graph after RAM-4
MASK GET/PUT changes and accepted RAM-4 as complete. Move persistent
executable workspace from 9800..99FF to 9300..94FF (512 bytes, same
37-byte maximum kernel). Leave cache key in 91A1..91A4, and private
state, JIS storage, S stack/guard and mailbox unchanged. The new
layout supersedes RAM-2/3/4 addresses above.

| Range (inclusive) | Bytes | Current use |
|---|---:|---|
| 9000..91FF | 512 | DP, raw FIFO, graphics/timer scratch |
| 9200..92E1 | 226 | Persistent PF and console state |
| 92E2 | 1 | Keyboard recognition NMI countdown |
| 92E3..92FF | 29 | Free |
| 9300..94FF | 512 | Persistent executable drawing workspace |
| 9500..9DFF | 2304 | Shared foreground workspace |
| 9E00..9E0F | 16 | A55A stack guard |
| 9E10..9F5F | 336 | S stack, initial S=9F60 |
| 9F60..9F7F | 32 | Reserved |
| 9F80..9FFF | 128 | Shared mailbox (not private RAM) |

Foreground workspace lifetimes are mutually exclusive:

| User | Bytes | Lifetime |
|---|---:|---|
| 04/05 editor/extract | 80 (128 reserved) | Until reply encoded |
| Styled horizontal line | 80 | During current line |
| 1B/23 GET predicates + deferred EOF | 25 | Through final 64h |
| 1A change-color table | 8 | During current command |
| 33 graphics copy row | <=80 | During current command |
| 18 solid/tile PAINT seeds | 2304 | During current command |

A non-64h dispatch abandons prior block transfers; the editor waits
in foreground and only services asynchronous events, not other
commands. IRQ/FIRQ/NMI do not use the shared buffers. PAINT calls
fast_rectangle (solid) or paint_tile_span, neither uses span_masks
or GET predicates. The executable cache is deliberately excluded
from the overlay, so no invalidation/rebuild is needed on PAINT.

Seed records remain four bytes (X,Y), no extra packing overhead.
Capacity increases from 232 to 576 (2.48x), with existing bounded
push and failure handling unchanged. Tests 456..464 use a 480-pixel
comb with 240 initial pending seeds and another open row, verify
pixel results, use beyond old limit, empty final stack, kernel,
unused code tail and S guard, then reuse the buffer for GET. Prior
kernel address checks updated. No local assembly/CTest or speed
measurement; this increases capacity, not a new fill algorithm,
and finite stack exhaustion is still possible.

## RAM-6 integration review

Reviewed the seven development commits through 88473be against main
4b2d3c6. Only firmware assembly, compatible_display regression source
and subsystem documentation changed. User reported successful build,
CTest and guest checks for the RAM-5 tip. No additional firmware or
regression changes in this documentation checkpoint; no independent
local test run. The RAM-1..5 notes above are historical snapshots,
including their old addresses and untested-at-commit statements.
Integration preserves all commits by fast-forward; the development
branch is retained. Remaining stock ABI gaps are listed in the current
inventory; physical FM-11 portability is not established. In particular,
JIS backing RAM remains emulator-specific and the bounded PAINT stack
can still exhaust. No measured cycle ratio or assembled payload size is
claimed.


### RT-6C realtime idle hint

The 6809 and 6309 compatible images export FM11I1 plus the address of
an ordinary idle-loop BRA at EFE0..EFE7. The host realtime worker can
sleep at that explicit idle boundary and resume on mailbox/FD05/FD04
ACK/NMI activity. The firmware still polls normally on physical hardware
or a host without hint support. No command ABI or interrupt vector
changes; stock ROMs and deterministic execution are unaffected.
