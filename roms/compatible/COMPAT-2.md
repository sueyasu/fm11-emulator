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
