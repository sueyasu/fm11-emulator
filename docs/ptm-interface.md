# FM-11 PTM (MB8873H)

The board schematic supplied by the maintainer connects PTMCLK to all
three external clock inputs. A 4.9152 MHz oscillator and two cascaded
74LS393 divide-by-16 counters produce **19,200 Hz**.
The E input comes from the FM-11 bus/refresh logic. Its effective
frequency is not established; use **1,940,000 Hz provisionally**, based
on the F-BASIC pitch investigation. It is independent of guest CPU
acceleration. All three gate pins are grounded.

| Address | Read | Write |
| --- | --- | --- |
| FD38 | unused | CR1 if CR2 bit 0 is set, otherwise CR3 |
| FD39 | PTM status | CR2 |
| FD3A/B | T1 counter | T1 latch |
| FD3C/D | T2 counter | T2 latch |
| FD3E/F | T3 counter | T3 latch |

The normal 16-bit period is latch + 1; in dual 8-bit mode the
period is (MSB + 1) times (LSB + 1). CR3 bit 0 divides T3 input by
eight. CR1 bit 0 holds all counters in reset. Latch MSB writes and
counter LSB reads use separate common buffers. Status bits 0–2 report
individual timeout flags, bit 7 is their enabled IRQ summary. To clear
a flag, read FD39 then the corresponding counter MSB; reading FD39
alone does not clear it. A new timeout invalidates the first read.
Single-shot output does not stop counter/IRQ recycling.

FD02W bit 4 enables the board IRQ and FD03R bit 0 reports it.
The existing masked FD03 visibility and non-destructive read are
retained pending confirmation of the board-level read circuitry.

O1 is the common audio source: (FD03W bit 7 BEEP OR subsystem BUZON)
AND O1. The implementation derives an unquantized frequency and duty
from the loaded T1 latch, selected clock and output-enable bit.
Audio rendering approximates the speaker's AC response, not absolute
PTM waveform phase. Single-shot audio and pulse-width/frequency
comparison modes are not modeled; the FM-11 has no external gate edges.

## Software compatibility

A 50 Hz external-clock timer requires latch 383 (017Fh), continuous
16-bit mode with immediate load and IRQ enabled (40h).
The original Fujitsu OS-9 uses T3 latch 191 (00BFh) for 100 Hz;
FUZIX uses the internal clock. The compatible boot ROM's 500 ms
timeout uses 9599 (257Fh) on T3.

Old emulator-specific NitrOS-9 and DOS images use a 9700 Hz assumption
and need to be rebuilt with corrected clock drivers. NitrOS-9 also
needs the status/counter acknowledgement sequence. Do not mix the new
clock drivers with the old PTM implementation.

The actual E rate and FD03 masking behavior require real-hardware
verification. Test both standard and compatible ROMs after assembling.
