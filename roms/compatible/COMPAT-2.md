# COMPAT-2: console flags and managed Japanese output

Source: supplied v1.28 Fm11/SubRom.h, 20,480 bytes at B000h.
D25E tests DP+50 bit 5 (flag 13) after reaching the right margin.
D2B0/D2B8 test DP+51 bit 5 (flag 5) for CR/LF coupling.
Implement these effects for ordinary ANK and control output.

Stock DF22 (09h) interprets attribute bit 6 as a JIS record
and calls E5E8; E7AE checks cell ownership before graphics erase.
DOS now uses 09h and explicit cursor advancement, not 34h plus
placeholder spaces. Compatible 09h already registers ownership.
Add BS/space/BS regression. Retain the CP/M direct-draw path.

Other flag effects, 34h placeholder semantics and exact stock
overwrite conditions remain to be analyzed. No local build,
CTest or guest validation.

## Direct comparison with display6809_std(1).bin

The user supplied a 20,480-byte standard ROM mapped at B000h.
The following additional behavior is supported by direct inspection:
- D1D4..D1E8: flag 1 enables control interpretation. When clear,
  bytes below 20h are output as characters. DEL 7Fh is ignored.
  Set bit 1 at compatible reset to retain normal terminal behavior.
- D324..D355: TAB emits spaces; flag 2 enables the ten-byte
  stop bitmap. ESC 1/3 sets/clears the same flag (D67C..D6B5).
- D302: 13h is count/character repeat in the native table, not
  in the alternate table. D318 checks the current field marker
  for BS; D9E7 crosses a row boundary within the console region.
  D98C/D99F vertical movement wraps within the configured region.
- D014 and D2A5: controls 15h/16h fill graphics with the saved
  erase color, with 16h also clearing the console.
- CF08..CF27 iterates boundary descriptors at 9062..9069 rather
  than every row. Correct the earlier interpretation; preserve
  private JIS ownership markers.
- EAF4..EB42: primary selector +3 is 0 (off), 1 (native JIS
  prefix enabled), FF (Shift-JIS and native prefix enabled).
  Other primary selectors retain state. E725 accepts 01h followed
  by a two-byte JIS code in enabled modes. 37h redraws PF.

Still pending: full +4/+5 conversion semantics and PF converted
records; raw code mapping, full field editing and exact marker
persistence, complete scroll modes and unimplemented flag effects.
15h/16h share the optimized fill; 16h uses the current compatible
console clear rather than claiming exact CF2C region erase semantics.
The user verified the preceding 09h MS-DOS change on stock,
compatible and original Windows emulator, and Japanese CP/M.
No new local build, CTest or stock differential execution.

## FM-11 single-cell Shift-JIS extensions

Direct inspection of the supplied 20 KiB standard ROM at EB71..EB87:
F9C0..F9DF map to ANK 80..9F; F9E0..F9FC map to ANK E0..FC.
Recognize F9 as a stream lead and route these 61 pairs directly to
ordinary single-cell text storage (without interpreting them as another
lead or as CP/M's direct-JIS 87h placeholder). Existing font generator
provides all target glyphs. Regression covers all 61 pairs in 80-column
mode, mixed ordinary text/JIS, explicit overwrite with 87h, and two
endpoints in 40-column mode. Other F0..FC lead classification,
37h auxiliary settings and converted PF display are still pending.
No local assembler or CTest execution.

## Remaining forward Shift-JIS conversion rules

Re-read the supplied display6809_std(2).bin (20 KiB, B000h base).
EBD7..EBE7 classifies 80..9F and E0..FC as lead bytes; A0..DF
and FD..FF are single bytes. EB71..EBBC maps F9C0..F9FC to ANK,
80xx and F0xx..FCxx (other than the F9 extension) to JIS 2121,
and otherwise applies ordinary JIS row/column arithmetic with
2242..227F remapped to 7542..757F. For valid trails 81C0..81FC
thus address external glyphs 7542..757E. A reusable pair decoder
returns carry clear for ANK and set for JIS. Preserve the existing
malformed-trail recovery (40..FC excluding 7F); do not claim exact
stock handling of malformed input. Both display widths tested by
new assertions; no local assembly or CTest execution.

Reverse conversion EB42..EB70 maps JIS 2121 to two ASCII spaces and
7542..757F back to 2242..227F before ordinary JIS-to-SJIS arithmetic.
EBBD..EBD6 converts ANK lead-range codes to pairs using 81 or F9
as selected by DP+9C bit 6; E2E5..E2F9 gates this on bit 0 in SJIS
mode for cooked key output. These reverse/input paths, auxiliary
37h parameters and converted PF display are separate pending work.

## Reverse conversion and Shift-JIS GETC

Rechecked supplied ROM bytes EB42..EBE7 and DC87..DDA5. EB42 maps
2121 to 2020, aliases 7542..757F to row 22, and converts other JIS
pairs arithmetically. EBBD selects lead 81/F9 by DP+9C bit 6;
DCC7 calls EBC6 directly, so screen extraction always uses F9 for
escaped ANK, independent of that keyboard selection. Added reusable
sj_encode_jis and sj_encode_ank, and 05h Shift-JIS physical-row
extraction using managed JIS metadata, trailing ANK-space trimming,
and 64h continuation (123 bytes per chunk, 163-byte maximum reply).
04h editor and 29h cooked input are not changed in this batch;
auxiliary 37h parameters and keyboard conversion remain pending.
No local build or CTest execution.

## 37h auxiliary selectors and 29h keyboard encoding

Re-read the actual supplied display6809_std(2).bin at EAF9..EB41,
EBBD..EBD6, and E2B7..E323. +5=0 clears bit0 (enables ordinary
key conversion in SJIS mode); +5=1 sets bit0 (bypasses conversion),
independently of +3. +3=FF enables SJIS and accepts +4=0 (81 lead)
or FF (F9 lead); other +4 values retain the setting. +3=0/1 disable
SJIS and clear pending converted key bytes. Invalid +3 retains mode.
Ordinary 29h reads return the converted first byte and retain the
second ahead of later FIFO/PF bytes; PF definitions and translated
special keys bypass conversion, as does raw 2Dh. Status peek is
nonconsuming. Count preserves the compatible expanded-byte policy
(includes pending trail and both bytes of a convertible key); stock
E228 count reads its raw queue count, so exact count ABI remains a
known difference. Ordinary queue flush retains a pending converted
trail, as stock E34D does not clear DP+9D. The 04h editor remains
unconverted; PF display conversion remains pending. Tests cover
both leads, raw bypass, retained settings, pending reset, peek/count,
and PF byte preservation. No local build or CTest execution.

## Converted PF display

Re-read supplied 20 KiB standard ROM E184..E227 and EB71..EBE7.
E1BA tests DP+9C bit7 to select converted vs literal PF records;
E1BE calls the lead classifier and E1CD calls the shared pair
converter. E1F0..E1F9 suppresses a wide glyph at the field edge.
Compatible PF rendering now uses sj_is_lead/sj_decode_pair in
Shift-JIS mode, with managed JIS raster/metadata and direct ANK
output, never the ordinary console control parser. Field widths
remain 7+1/3+1 cells. Invalid or truncated pairs are blanked;
40-column mode uses one logical cell per wide glyph, as elsewhere
in the compatible ROM. Preserve parser state, cursor, ordinary
attribute and AFE1 selection. Do not set the field marker on a
managed JIS lead cell because that would corrupt ownership.
Exact stock 40-column raster/marker semantics remain unverified.
Tests cover mixed records, edge clipping, raw-mode restoration,
parser isolation, 40-column and incomplete pairs. 04h Japanese
editing and remaining console flags are still pending. No local
assembler or CTest execution.

## 04h Shift-JIS physical-row editor

Extend the existing single-row 04h subset without changing the native
ANK editor. Store one two-byte record per glyph (00xx ANK or JIS),
count cursor positions in glyphs and redraw the occupied cell span.
Ordinary keyboard bytes remain ANK, PF definition bytes use the shared
Shift-JIS decoder. Left/right and BS operate on complete glyphs;
replacement may change occupied width and is rejected at the row edge.
Return encoded glyphs using the existing 05h/64h reply chunk path.
Test mixed PF input, deletion, movement, replacement, and both widths.
This is an extension of the compatible single-row editor, not a claim
of exact stock DCxx multi-row/field editing semantics. Native JIS-prefix
editing, multiline prompt/input, and remaining console flags are pending.
No local assembler or CTest execution.

## ROM budget recovery after 04h editor

The native6309 build reported a negative fill at EFE0h. Keep the
fixed ANK signature/font and vectors unchanged. Share the ANK and
Shift-JIS glyph editor and reply chunk path; native mode retains
literal ANK input/replies. Remove redundant native-only editor code.
Shorten 314 local long branches/calls where at most 20 instructions
and no data, origin or conditional assembly directives intervene
(conservative six-byte instruction bound); excludes the drawing
kernel template area. This saves 524 instruction bytes in the
unconditional source in addition to editor deduplication. No local
assembler available; actual assembled size and regression results
must be confirmed on both builds. Branch cycle counts can change
slightly; fixed ROM layout and copied drawing templates are retained.

## Native JIS-prefix editing and extraction

Extend 04h to accept the already-supported console 01h + JIS pair
protocol whenever primary mode is 1 or FF. The shared glyph editor
handles the record atomically. In mode 1 return 01h + JIS in 04h/05h
and literal ANK; mode FF retains Shift-JIS output. This is a symmetric
extension of the compatible console protocol; exact stock native
line-reply encoding has not been independently confirmed in this
batch. Test native input, movement, deletion and 05h readback.
The 80-cell upper bound fits the existing workspace and byte count
(maximum 243 bytes in native mode, smaller for the actual 40/80
geometry). No local assembly or CTest execution. Multiline field
editing and remaining flags are still pending.

## Saved region selector for native 16h

Re-read the supplied display6809_std(2).bin at D2A5..D2AF
(BD D0 14 96 6C BD CF 2C 0F 52 39), CEEF..CF63.
16h calls graphics fill, loads DP+6C and calls the region erase
routine; CF2C stores the selected region in DP+6C. Reuse compatible
02h/0Dh region text clearing for native 16h without changing mailbox
arguments. Preserve mode 0 whole-screen behavior and use the saved
selector for 1..3; restore field markers and PF display. Compatible
implementation clears owned text glyphs before graphics fill so the
selected fill color survives metadata retirement; exact stock raster
order and descriptor semantics are not yet claimed. Tests cover
region-only 16h, outside text preservation and cursor home. No local
assembler or CTest execution. Multiline editing and remaining flags
are pending.

## Logical descriptor boundaries during BS and scroll

The existing D318-compatible BS check used the physical attribute
marker only, which ordinary writes and managed JIS ownership can
replace. Recognize the already-established CF08 descriptor positions
from logical row/column before the existing explicit marker test.
Refresh descriptor markers after full and partial scroll using the
existing helper (never set bit 7 on managed JIS cells). Do not preserve
bit 7 on every ordinary character write: existing console attribute
ABI and F-BASIC/FM Calc tests expect the written attribute. Explicit
inline 11h marker lifetime, stale markers after region changes,
multiline editing and exact stock scroll semantics remain pending.
Regression checks overwritten region start, crossing an interior
row, and restored markers after partial scroll. No local build or
CTest execution.

## Retire obsolete descriptor markers

Use the existing CF08-style descriptor walker in clear/set modes.
Before a same-geometry region change or either scroll path, clear
old descriptor bits, skipping managed JIS attributes. Reinstall
current logical boundaries afterwards. Inline markers outside the
old descriptor positions are untouched; coincident explicit and
descriptor markers still share a physical bit and cannot yet be
distinguished. No change to character/attribute write semantics.
Tests cover region change, inline marker retention and BS across
an obsolete boundary. No local assembly or CTest execution.

## Inline boundary limit for 04h

Determine the exclusive edit limit by scanning from the editable origin
through the current physical row for the next ordinary bit-7 field
marker (exclude bit-6 managed JIS ownership). Use that limit for
append and replacement, including changes in glyph width. Preserve
existing single-row capacity and permit the cursor at the boundary
without writing there. Test a mixed PF definition rejected at an inline
marker, followed by ANK input filling the field, and verify that the
following text/marker survives. This does not yet make explicit markers
persistent through arbitrary writes or implement multiline editing;
exact stock field editing behavior remains to be compared. No local
assembler or CTest execution.

## Bounded multiline 04h editing

Extend the editable span across physical rows, at most 79 cells,
without scrolling while editing. Stop at the next inline marker,
console region boundary or no-wrap margin, reserving a cursor cell.
Measure the tentative glyph layout before accepting changes, including
one padding cell when a wide glyph would straddle an 80-column margin.
Clear/redraw the prior span and compute cursor position using the same
layout rules. Finish at the physical row containing the end of input.
Return the logical glyph stream, excluding layout-only padding.
Tests exercise wrapping, deletion across a row, and the next-row
field boundary. This is a bounded compatible extension, not verified
stock multirow semantics; 05h remains physical-row extraction and
scrolling during edit and multi-block prompts remain unsupported.
No local assembly or CTest execution.

## Field-aware 05h extraction

Share the physical-row extraction path among ANK, JIS and Shift-JIS
modes. Locate the containing inline field by scanning left from the
cursor, and stop at the next ordinary bit-7 marker or row end. Keep
managed JIS markers distinct from field boundaries. Emit the actual
field origin in the coordinate prefix, trim trailing blank cells,
retain cursor position and use the common continuation reply path.
ANK mode retains literal text bytes, including its previous treatment
of managed glyph cells as blanks. Tests cover two adjacent fields
and cursor preservation. This is a bounded compatible field extraction
extension; exact stock DCxx multirow readback is not established.
Multiline 05h and scrolling during 04h remain pending. No local
assembler or CTest execution.

## Readback of completed multiline edits

Remember the physical origin and occupied span of the latest completed
multirow 04h edit. When 05h is called from an occupied cell in that
span, read the actual screen cells across rows using the shared
encoder; otherwise preserve the established single-row field path.
Stop at an inline marker or the recorded end. Physical padding before
a wide glyph is returned as a space (unlike the logical 04h reply).
Invalidate the span on a new edit, scroll, region change or region/full
erase. This is deliberately limited to the most recent multiline edit;
not a general stock logical-line map. Tests check readback from both
rows and cursor preservation. No local assembly or CTest execution.

## Scroll during bounded 04h editing

If the scan reaches the console bottom rather than an inline marker,
allow one-row upward scroll before accepting an overflowing glyph.
Require the edit origin to remain inside the region; adjust the origin
and span limit before redraw. Keep the 79-cell cap, no-wrap behavior,
and inline marker protection. Use the existing console scroll policy
(including its flag 6/14 handling) rather than inventing a different
policy for 04h. Regression exercises a partial region, preserved
outside text, deletion after scroll, and the updated reply origin.
No local assembly or CTest execution.

## COMPAT-2 completion scope

The implemented command/encoding, PF, region erase, bounded editing
and console scroll paths constitute the practical COMPAT-2 scope.
Exact stock behavior of all flag combinations, arbitrary logical-line
tracking, marker overlap, and unbounded editing are not verified;
record these as compatibility limitations rather than open-ended
incremental feature work. Close the stage after regression and guest
validation, unless an actual incompatibility is found. No claim of
full stock ROM equivalence.
