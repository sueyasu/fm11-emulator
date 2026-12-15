# COMPAT-5: keyboard, events and residual compatibility

User confirmed all CTests on c7b8835. Close COMPAT-4 for practical
compatibility; no new claim of exact stock graphics equivalence.

## Cooked input and keyboard events

Direct stock ROM inspection (B000 base): E3D6..E3ED tests console
flag 12 and invokes E2B7, the same cooked decoder used by 29h.
E2B7..E2F9 handles pending converted bytes and ordinary ANK to
Shift-JIS conversion. Compatible asynchronous events previously
called cooked_dequeue, whose wire conversion depended on end_cmd
being 29h. Add an explicit wire consumer entry, preserving the
ordinary editor/graphics cursor path. Use one byte at 92F0 (private
RAM), not shared drawing scratch. Test 81/C0 and F9/DF event pairs,
raw auxiliary mode, and ordering across ACK with following ASCII.

29h explicit flush previously discarded FIFO and PF expansion but
not a pending converted trail. Clear it as a practical flush fix;
stock E34D clears raw count/pointers and PF state, so exact stock
pending-trail behavior is not claimed. Test pending trail plus raw
input and verify empty poll/count. No hardware or timing changes.
Local assembler and CTest not run; ROM space needs verification.

Remaining: review keyboard allocation and raw/cooked/PF interactions,
event arbitration and completion/continuation handshake, and residual
observed ABI issues. Retain the established FIFO capacities and avoid
exact undocumented timing or light-pen work absent guest need.

## COMPAT-5B: raw allocation, PF expansion and event delivery

User confirmed all CTests on 6c7f47e. The compatible command path
already rejects cooked reads while 2Eh allocation is nonzero, but
ordinary flag-12 events bypassed that check and could consume the
raw FIFO. Gate the ordinary asynchronous consumer as well; retain
separate interrupt-PF delivery and all ACK/other event handling.
This resolves conflicting compatible consumers, not a claim that
all undocumented stock allocation combinations are identical.

2Ch changes only interrupt attributes; preserve an in-progress
PF expansion. 2Ah cancels an expansion only if its remaining
pointer is inside the modified slot (avoids reading overwritten
bytes); unrelated slot definitions preserve it. This is a practical
non-loss policy, not a verified exact stock redefinition contract.
Tests cover partial expansion, unrelated and same-slot definitions,
mask changes, raw allocation with flag 12, independent PF IRQ,
raw order and return to cooked delivery on release. No changes to
FIFO capacities or interrupt routing hardware. Local assembler and
CTest not run; verify ROM size. Completion/continuation review remains.

## ROM budget correction

User reported native 6309 payload exceeding EFE0 after 4665f90.
Compact PF slot identity comparison using aligned 16-byte slots at
9200..929F. Select cooked wire decoding explicitly at the 29h and
event call sites rather than testing end_cmd. Share a compact
four-byte unrolled word-store erase loop across CPU variants;
retains write-only VRAM access and exact page extent, but trades
some native erase throughput for space. Existing erase, PF and
keyboard regressions retained. Fixed metadata/font/vector positions
unchanged. Local assembly and CTest unavailable; actual headroom
not measured.

## COMPAT-5C: command-end and continuation protocol

User confirmed all CTests on 43c70de. Stock CA5D stores original
command in DP+15; CA88..CA9E sends that command and result in X
with event 01. CACB..CAF0 sets reply bit 7, sends 64/00 and waits
for continuation without replacing DP+15. Compatible dispatch
previously replaced end_cmd on every 64h. Preserve the original
command through valid continuation and set 64h explicitly only
on orphan rejection. String output now mirrors strmore into
reply +1, as the other continued handlers do. Existing pending
completion/ACK mechanism retained. Test intermediate and final
string events, delayed ACK, continued character GET, orphan and
abandoned requests. Internal suspension model, precise READY
ordering, and malformed command timings remain independent.
No local assembler or CTest run; native ROM budget unverified.

## FM-JWP 20-row display regression (before COMPAT-5D)

User confirmed all CTests on cd87384, then supplied stock/compatible
FM-JWP screenshots. The compatible glyph raster and body marks are
vertically compressed relative to the 20-row text grid. Confirmed
stock E853..E866 computes 8/10 raster rows, doubled for 400-line
mode, times 80 bytes, used by E6ED..E70D. Compatible graphics_address
and scroll_kanji used fixed 1280 bytes regardless of geometry. Share
the existing regional erase stride calculation with JIS draw/erase
and coupled scroll, including 1600 bytes in 400-line/20-row mode.
Test actual reverse PF raster at row 19 and ordinary JIS draw/erase
at row 17. Preserve 16-raster glyph content, text ownership and PF
layout; no emulator rendering changes. 200-line glyph raster/page
semantics and FM-JWP's missing block backgrounds/lines not fully
verified; user guest comparison required after fixing the confirmed
stride defect. Local assembler and CTest not run.

## FM-JWP PF label blank cells

User supplied FM-JWP11 V1.0 L1.0.d88 (1093520 bytes). Parsed
4030 sectors (1028352 payload bytes) in physical D88 order, without
redistributing the disk. At concatenated offset 21612..2164D the
10 three-word PF labels contain 2120h between the two glyphs in
PF1/2/4/5/6/7/8/10, exactly the missing backgrounds in jwp3.
PF3/9 have three nonblank glyphs. Stock selector E8D4..E8ED
accepts the symbol group with column zero; compatible jis_selector
rejects low byte <21h, so 34h silently skips these cells. Treat
2120h explicitly as a blank raster at the shared font selection
entry, including reverse drawing and normal erase. Do not relax
all JIS bounds or rely on unspecified ROM slot contents. Test
16x16 reverse and normal direct glyph draw at 40x20 geometry.
Static disk evidence and screenshot establish a strong diagnosis;
no guest execution trace or local assembly/CTest. Confirm in JWP.

## COMPAT-5D: final practical compatibility review

User confirmed all CTests on 0134cdd and confirmed FM-JWP PF
boxes are now complete. Prior 8d5fd6a verification established
correct 20-row positioning. Compare the 56 distinct dispatch
command numbers in display6809.asm with all 56 inventory rows:
no missing or extra entries. 13h remains intentionally idle-only.
Refresh the current SUBSYSTEM-STATUS.md inventory and replace
obsolete outstanding-work descriptions with actual limitations.
All COMPAT stages are closed for practical compatibility, not
bit-exact stock behavior. No firmware or test source changes;
no fresh local assembly, CTest, guest runs or size measurement.
Reopen only for reproducible guest incompatibility or verified
material ABI differences. Do not claim physical FM-11 support.
