# COMPAT-3: console block operations

COMPAT-2 regression and guest validation reported PASS by the user.

## Initial batch

10h: remove global rejection of partial character/attribute copies
whenever any managed glyph exists. Preflight both affected rectangles
for partial copies, rejecting actual managed glyph intersections before
writing. Preserve the existing full-glyph copy and edge checks.
Partial operations involving managed glyphs remain unsupported;
exact stock behavior for those combinations is not established.

20h: reject nonzero high bytes of word coordinates instead of silently
aliasing into the visible text grid. This is compatible bounds checking,
not a verified stock error-code match. Regression covers both changes.

06h/07h and 08h/09h already share normalized rectangle traversal and
64h continuation; 0Bh already copies ten tab bitmap bytes. No change
in this batch absent verified differences. Further comparison and
continuation edge tests remain. No local assembler or CTest execution.

## Block transfer boundaries

08h clipped managed glyphs previously exported attribute zero. Return
an ordinary blank with the saved glyph attribute instead, without
leaking private ownership bits or emitting a partial JIS record.
For a non-managed cell with bit 6 set, clear the reserved wire bit
rather than aborting the entire transfer. This policy is a compatible
fallback, not independently verified stock behavior. Tests cover both
clipped halves, all three internal splits of a four-byte JIS PUT
record across 64h, rejection of a wide glyph in a one-cell rectangle,
and continuation invalidation after error. No local assembler/CTest.

## Final boundary checks

10h now preflights destination edges as well as source edges for
full-character/attribute copies, allowing a clipped destination glyph
only when it is wholly contained in the source rectangle (overlap).
Reject disjoint destination clipping before modification. Test both
halves and preserve the existing overlapping JIS move test.
0Bh: test the last bitmap byte and right-margin TAB wrap. Existing
20h line and filled rectangle tests plus coordinate rejection cover
its practical implemented scope; no further speculative changes.

## Closure

The practical COMPAT-3 implementation is complete subject to build,
regression and guest confirmation. Partial copies intersecting JIS,
stock exact error behavior, clipped glyph wire representation and
all stock flag combinations remain compatibility limitations, not
verified equivalence. No local assembler/CTest or fresh stock ROM
comparison in this batch. Reopen only for observed incompatibility.
