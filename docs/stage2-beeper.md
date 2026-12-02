# FM-11 beeper (EXT-5F correction)

The earlier FM-7-derived FD03 bit 0/6 and fixed 1200Hz/205ms
implementation was incorrect for the supplied FM-11 v128 emulator.
MainCpu.cpp:3109 gates voice 0 with FD03 bit 7. SubCpu.cpp:268/366
gates voice 1 on AFF8/AFF9 read/write. Both use PtmCount, updated
at the channel 1 16-bit latch low-byte write (MainCpu.cpp:1962).
BeepSound (1114) folds counts below 288 by doubling, reducing
velocity by five each time, and truncates -17.31*log(count)+202.28
to a MIDI note. Linux synthesizes a square wave at the corresponding
equal-tempered frequency; timbre is not Windows MIDI instrument 80.
The pitch is sampled at gate-on, not continuously retuned. No
automatic timeout. Both voices mix independently. Debug peek does
not activate the sub voice. Reset silences the appropriate voice.
No valid pitch before the first PTM latch write.

Run fm11-sdl --beep-test to exercise main and sub gates via SDL.
Regression beeper_device checks pitch, independent voices, timing,
port semantics, non-side-effecting peek and reset. F-BASIC BEEP
and startup beep still need user listening verification.

## Softer GM square lead approximation

User confirmed F-BASIC sound works but differs substantially in timbre.
Replace hard square with fundamental and reduced odd harmonics (3, 5, 7),
omit harmonics near Nyquist, use 3 ms attack and 35 ms settling to 82%.
No external MIDI dependency, no change to guest pitch, gates or timing.
This is an approximate GM program 80 timbre, not a reproduction of a
specific Windows soundfont. Added harmonic ratio and attack checks.
Listening comparison remains necessary.
