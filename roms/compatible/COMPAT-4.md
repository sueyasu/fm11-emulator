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
