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
