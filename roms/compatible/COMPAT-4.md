# COMPAT-4: graphics compatibility

## Drawing mode 1

Verified directly against the supplied 20 KiB standard display ROM
(mapped at B000..FFFF). D00F..D01F saves 25h color into DP+7C
and uses it in the graphics fill. ECF1..ECFA: C1 01 26 02 96 7C
( CMPB #1 / BNE +2 / LDA <$7C ), then indexes the operation
pairs at ED6D..ED80. Mode 0 and mode 1 pairs are identical
(ED81, ED86); mode 1 substitutes the saved erase color. F427 point
drawing invokes ECEC; F45B mask PUT invokes ECF1. The planar PUT
table F6AA contains F62C, CB0E, F65E, F648, F66A, F62C:
mode 1 points to the error path CB0E, so retain rejection for 1Eh.
Normalize color mode 1 once in gfx_set_mode, preserving all existing
fast drawing kernels. Allow 1Ch mode 1 through that path. Test
horizontal/vertical/diagonal, point, mask PUT and planar rejection.
No local assembler or CTest run. 23h text composite and remaining
transfer behavior still require stock ROM analysis.

## Existing regression oracle correction

The RAM-3 failure (return 441, shell status 185) used requested
color for mode 1. Update the independent expected pixel model to
use explicitly saved erase color 3. Also update mode 1 expectations
in the incremental line, solid rectangle and symbol raster tests.
The latter tests use saved erase color 0, 5 and 0 respectively.
Keep all existing mode coverage; no ROM changes in this correction.
Local CTest not run.

## 23h composite GET

Re-read supplied display6809_std(3).bin (20480 bytes, B000 mapping).
F255/F258 share the 1Bh entry, F28A tests 9100 and calls F6B3.
F6B3 derives text position from graphics coordinate, handles 40/80
columns and 20/25 rows, compares text attribute low three bits to the
saved color list at 9101, inverts on attribute bit 3, expands nibbles
using F77A table, and ORs the result into the selected graphics bits.
Implement the ANK path using the compatible embedded font and ring
origin; preserve the existing graphics mask stream, unaligned packing
and continuation state. For 200-line output merge the two source font
rasters as READ FONT does. Managed JIS graphics are already present
in graphics VRAM; text-color selection of managed glyphs and exact
20-row padding/inverse behavior remain unverified. Test selected ANK
raster and invalid color. No local assembler or CTest execution.

## ROM size budget

Use the existing compact 6809 word-store loops also in the 6309
build for reset RAM, reset graphics, text-cell blanking and invalid
font replies. Keep native 6309 arithmetic, drawing kernels, graphics
fill and TFM paths. The fixed EFE0 metadata and ANK area remain
unchanged. Composite dispatch returns directly for graphics-only
requests. Local assembler unavailable; exact remaining bytes not
measured. User build must confirm both variants fit.

The first reduction still overflowed the native build. Remove the
optional 6309 word-at-a-time patterned horizontal loops and Q bulk
rectangle loop; use the already tested fast byte kernels in both
builds. Share the compact glyph raster wrap loops as well. Native
mode, native address arithmetic, RAM-generated drawing kernel and
TFM remain. This trades some 6309 throughput for ROM space; no local
assembly or measured headroom is available.

## Stock ANK raster selection and composite regression

Direct inspection of display6809_std(3).bin: F70A..F71A
(DC F8 C4 0F 0D 80 27 01 54 C4 07) selects Y modulo 16,
shifts right for 400-line mode, and masks to three bits. F74F
calls EC3B (C6 08 3D C3 C0 00 1F 01 39), selecting the
8-byte ANK font. F6E5..F703 uses 10/20-line cells and skips
padding after 8/16 scanlines in 20-row mode. Consequently 23h
must use the merged 8-row compatible font in both modes and
duplicate rows at 400 lines, rather than read separate 16-row
rasters. F733..F750 checks the color list and reads the glyph
without a character-zero rejection. Retain reverse blank behavior.
Test both scanline modes, unaligned packing, 40-column expansion,
and GET continuation. No local assembly or CTest execution.

## Final boundary regression and closure

Re-inspected the supplied 20 KiB ROM at F255..F2B9 and
F6B3..F779. F6EB..F703 checks the 8/16 active scanlines in
10/20-scanline cells; F756..F758 complements the selected
font raster for reverse attributes; F776..F779 ORs it into B.
The current implementation covers these operations. Add regression
coverage for 20-row padding, inverse spaces, mixed graphics/text
predicates and subsequent graphics-only GET, the bottom legal pixel
in 200/400-line modes with all planes, and invalid Y/continuation.
No new firmware bytes in this batch. Existing continuous-mask and
row-padded planar transfer tests remain in place. COMPAT-4's planned
implementation is complete pending user regression/guest checks.
Exact stock behavior for every malformed request, text selection of
compatible managed JIS rasters, and other untested flag combinations
is not established; do not claim bit-exact equivalence. Local CTest
not run.

## Remaining graphics work (COMPAT-4, not COMPAT-5)

User confirmed c62e328 all CTests, F-BASIC/F-BASIC86 DEMOs,
FM-JWP now working and Fujitsu OS-9 PF display restored. The user
clarified that all graphics work belongs to COMPAT-4; COMPAT-5 is
keyboard/events/residual differences.

33h: direct inspection of supplied display6809_std(3).bin at
E998..EADB, especially EA5D..EA8E: source selectors BC,7A,39;
when a single source bit is selected, combine its read selector
with destination low three bits. Multiple selected source planes
retain their own selectors. E9BE..EA20 divides offsets by 80 and
reduces dimensions to screen boundaries; reject start outside
16000/32000 bytes. EA26..EA37 calls D0CF for source/destination
page origins, and EAA2..EABD applies them during transfer.
Implement these differences with the existing row buffer and
reverse overlap traversal. Screen clipping is not a claim of
complete stock alias/wrap behavior across different origins.
Tests cover broadcast, multi-source identity, clipping and invalid
start. ROM size and CTest not measured locally. 1Fh, line and PAINT
comparison remain in COMPAT-4.

## 1Fh graphics cursor movement

Stock BD1F dispatches the graphics cursor; BE1F..BE68 applies
step movement and wraps to the opposite endpoint rather than
clamping or preserving overshoot. The digit zero selects ten.
Use cursor-specific wrapping without altering general graphics
coordinate clipping. Test all four edges with step ten in both
200/400-line modes and check XOR marker cleanup. Initial position,
marker intersection, key/event handling and stock cancellation
behavior are not established by this change. Local ROM assembly
and CTest not run; line and PAINT comparison remain.

## 1Fh live cursor raster

User confirmed all CTests on fcd3cea. Re-read stock BE6F..BEBB:
compute X endpoints +/-8, call FFCA, then compute Y endpoints
+/-4 and call FFCA again. FFCA jumps to EFA6 (line raster);
BD46 sets drawing mode 4. Both strokes include the intersection,
so XOR restores the center. Remove the compatible center skip.
Test the live raster during the blocking request in all three
planes, then accept and verify coordinates and full cleanup.
No local assembler or CTest run. Remaining stock key handling,
blink/visibility and termination semantics require comparison.

## 1Fh movement keys and practical closure

User confirmed all CTests on ffc9ee6. Stock ROM BEBC..BED3
maps 1E/1F/1D/1C to ordinary movement and 19/1A/02/06 to
fixed-step movement. BE1E, BE2D, BE3C and BE4D load 0014h
and push it before the shared movement arithmetic; the ordinary
entries use the digit-selected displacement at DP+E1 instead.
Use a separate effective displacement in blk_addr, preserving
copy_delta across shifted movement. Cover all four shifted arrows,
five returned positions and subsequent ordinary movement with a
nondefault step. Also cover the existing compatible Ctrl-C escape
and restoration of a nonzero background; this escape is not a
claim of stock cancellation equivalence.

For practical compatibility, close 1Fh after user regression
checks. Do not pursue exact blink phase, unknown-key side effects,
stock temporary state or all cancellation semantics without an
observed guest issue. Line/rectangle and PAINT comparison remain
in COMPAT-4. Local ROM assembly and CTest not run.

## Shifted-arrow regression correction

User reported exit 116 in both compatible_display variants after
9ccfc94. The newly added coordinate assertion returns 628 (116
modulo 256). The test incorrectly queued 0126..0129, which are
shifted PF codes, not special arrows. cooked_dequeue requires bit
4 for special keys and cooked_special indexes groups 10/30/50
using raw >> 5. Use 0136..0139 in the cursor test and SDL mapping;
PageUp/PageDown already use 0136/0137. Add frontend mapping tests
and actual/expected coordinate diagnostics. Keep cursor ROM logic
unchanged. Local CTest not run.

## 15h/16h/36h practical graphics review

User confirmed all CTests on 345d9f5; close 1Fh. Stock EE99..EF0E
normalizes the rectangle and calls EFA6 for the left edge down,
bottom edge right, right edge up and top edge left, excluding
previous corners. F1ED advances the shared pattern phase. Replace
the patterned outline row-major walker with this perimeter order;
keep the optimized solid and axis kernels intact. Preserve safe
single-row/column behavior rather than emulate malformed edge cases.
Add asymmetric patterned XOR coverage, reversed endpoints,
degenerate dimensions and restoration on repeat. Existing tests
already cover 16h shared vertices and 36h inclusive radial drawing;
no additional changes to those paths without a demonstrated issue.
Exact raster ties and invalid-coordinate behavior are not claimed
identical. Local assembler and CTest not run. PAINT remains.

## 18h practical closure: PAINT and tile PAINT

User confirmed all CTests on e37d524. Existing solid fill uses
fill color as an additional boundary, active-plane color predicates,
and byte-span acceleration. Existing tile path already compares
complete spans against the tile (FE13/FEAC) and selects absolute
Y modulo height (FF05). Do not change traversal of an already
matching tile span merely to make it a different flood-fill
algorithm. No new demonstrated firmware mismatch in this review.
Add regression coverage for maximum 36-row tiles, absolute Y above
255, the bottom/right screen boundary, a nonzero active page,
200/400-line modes, and solid fill with zero explicit boundary
colors. Preserve the existing optimized implementation. Exact
stock traversal/overflow and malformed-input behavior remain out
of scope unless a guest application exhibits a problem. Local
CTest not run. After user checks, practical COMPAT-4 is complete.

## Post-PAINT regression diagnosis

User reported 6809-only exit 14 after b9f68a6; native passed.
Return 14 itself prints a cursor diagnostic, absent in the report;
526 (modulo 256 = 14) is the likely failing SJIS count assertion.
Synchronize that test with actual firmware FIFO arrival instead of
a fixed instruction delay, and report status, count, queue state,
mode and raw byte on failure. No firmware change, no weakening of
the expected two-byte count. Root cause not confirmed without
rerun. Local CTest not run.
