# COMPAT-1: console geometry and PF display

Reference: supplied v1.28 SubRom.h, 20 KiB mapped at B000h.
CC7E..CCF2 sets geometry and region: +8 is copied to DP+5F,
and a nonzero value reduces the upper region limit by one.
E184 returns immediately when DP+5F is zero. Otherwise E19B
draws ten PF fields, seven cells in 80-column mode or three in
40-column mode, followed by a separator. E4A7 jumps to E184
after updating the PF interrupt mask; E421 definition update
also reaches that common redraw. The startup normal/interrupt
attributes are 0Dh/0Bh (C868..C869). CDD3..CDFA holds horizontal
and vertical CRTC geometry tables used by CCF3..CD38.

The compatible ROM uses these tables on 01h and 22h, marks the
new region's starting field boundary and draws printable ANK
PF definitions with reverse attributes and blank separators.
02h/0Dh and full-screen clears restore an enabled PF row.
A 24-line application region with +8=0 does not enable PF.
Cursor and ordinary attributes are preserved during PF redraw.
Control-character/DBCS conversion within PF definitions, exact
stock field-marker and erase semantics (including 0Dh colors),
and all invalid/empty region edge cases still require comparison.
No claim of complete stock equivalence or guest validation.

## Follow-up source comparison

The 20,480-byte SubRom.h image was re-read directly. CF08..CF24
walks row boundaries and sets text attribute bit 7. E216..E21C
marks the first PF cell similarly. E1B6..E1FC distinguishes raw
PF bytes from converted characters using DP+9C; raw definitions
must not be filtered as console control sequences. Implement row
markers, preserving the compatible ROM's JIS ownership bits,
and raw PF bytes. Redraw PF after 0Dh graphics fill, rather than
before it. Reject unsupported erase selectors before changing
the attribute.

Remaining differences: exact converted PF (including DBCS)
depends on 37h/EB71/EBD7 and is deferred to COMPAT-2/3.
The stock CCBA..CCD3 can produce an empty region; the compatible
ROM retains its established zero-height/full-remainder extension
until all callers and scrolling semantics are audited. Exact
CF79/CF81 graphics and field erase interactions remain unverified.
No local lwasm or CTest run.
