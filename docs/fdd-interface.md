# FM-11 FDD interface — FDD-1

This is a hardware-oriented register/IRQ correction, based on the FM-11 I/O
register definitions supplied by the owner, examination of the Fujitsu stock
6809/8088 boot ROMs, OS-9 Disk and Clock modules, Japanese CP/M-86 and F-BASIC,
and the MB8876A/MB8877A data sheet. No stock firmware is redistributed.

| Port | Behavior |
| --- | --- |
| FD1C/FD1F | SIDE (bit 0), INTRQ (bit 6), DRQ (bit 7) on read; only FD1C bit 0 written |
| FD1D | drive bits 0–1, disable bit 6, mini motor latch bit 7 |
| FD1E | reserved, reads zero provisionally |
| FD34 | SIDE bit 0, INUSE bit 4, MFM bit 6, provisional active-high SOFT RESET bit 7 |
| FD35 | drive bits 0–1, disable bit 6; **retain bit 7** (OS-9 Disk/Clock use its readback) |
| FD36 | provisional positive RDY0–3, DSNS=1 pending evidence, D2SNS=1 for supported 2HD disks (stock 8088 BIOS selects 256-byte sectors) |
| FD37 | INTRQ bit 6, DRQ bit 7 |
| FD02 W | mini IRQ enable bit 5 |
| FD2C W | standard IRQ enable bit 3 |
| FD2C R | active-low extended causes (F-BASIC inverts the register before dispatch) |

Normal command completion IRQ is cleared by reading FD18/FD30, not by
polling the IRQ/DRQ register; immediate FORCE INTERRUPT (D8) is retained
until a new command. Masking does not clear pending INTRQ. A disabled drive
cannot execute a new transfer. Side/drive control writes do not reset the
FDC. FD34 bit 7 provisionally resets on assertion and inhibits commands while
held, without ejecting media or modifying the other controller.
FD31–35 and completion latches are shared across the CPU cards.

The 2HD step rate uses the MB8877A 2 MHz hypothesis (3/6/10/15 ms);
the mini FDC remains at 1 MHz. The standard card's exact chip and reset
wiring need real-machine verification. The RDY input polarity and DSNS
are still uncertain; neither is guessed from a software constant alone.
The initial active-low D2SNS hypothesis caused a regression: both stock
F-BASIC86 and Japanese CP/M-86 read FD36, use bit 7 to select their disk
type and program DMA for 128 bytes when it is clear. The supported disks
require 256 bytes on normal data tracks. With bit 7 high the same read
completes (256/256 bytes, FDC status 00). Preserve the historical idle
high value; the electrical state for other disk types is not established.
INUSE and FD35 bit 7 are retained as latches; the latter's physical motor
connection is unknown.

**Remaining FDD-1 work:** enforce mini spindle readiness and timing, use
FD34 MFM/FM to validate density and control sector/track transfer timing
(including D88 density metadata and formatting), and verify the affected
guest ports. Existing byte pacing still derives density from disk geometry;
this first correction deliberately does not silently change the behavior of
existing guest drivers that do not yet set the density/motor bits correctly.
The DRQ line is modeled from existing DMA/PIO data readiness, not yet from
a full pin-level controller.
