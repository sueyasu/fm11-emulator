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

## Experimental hardware-control mode

The default compatibility mode still permits guest drivers that omit motor
and density initialization. Set `[floppy] hardware_control = true` (or check
"Strict FDD motor and density control" in the timing settings) to exercise
the new control handling in either fast or timed mode. This is independent
of the floppy timing setting; enabling timed mode adds the mechanical delays.

- FD1D bit 7: high starts the mini spindle. A stopped motor rejects data
  commands with NOT READY, suppresses INDEX and stops rotation. Timed mode
  models a provisional 300 ms startup, with seek and spinup overlapping;
  a sector command issued during startup waits before searching for an ID.
  Fast mode starts immediately. Stopping the motor aborts outstanding data
  transfers; it does not commit a partial write. READY edge force interrupts
  reflect motor state. There is no corresponding motor requirement for
  the standard FDC.
- The mini FDC is fixed MFM (DDEN grounded, 1 MHz, 250 kbit/s, 32 us/byte).
  Standard FD34 bit 6 selects FM (0, 250 kbit/s, 32 us/byte) or MFM (1,
  500 kbit/s, 16 us/byte). With hardware control enabled an ID with the
  wrong density cannot be read or written; in timed mode the search times
  out after five revolutions. READ ADDRESS uses the selected density and
  includes the MFM A1 sync bytes in its generated CRC.
- D88 density bit 0x40 is retained per sector, including across reformatting
  other tracks. For RAW images the density is inferred from the existing
  sector geometry: compact native 2HD C0/H0 is FM, other tracks MFM.
  Padded RAW images with no 128-byte-sector information retain the existing
  256-byte-sector interpretation.
- WRITE TRACK enforces the known serializable layouts (native 2HD boot
  track FM, data tracks MFM) and checks the selected density. The provisional
  formatter byte budget is 5450 for standard FM and 10900 for standard MFM
  (6400 for mini MFM); these retain the historical formatter approximation,
  not a flux-level model of CRC insertion or index termination.

The compatible 6809 boot ROM standard-FD read service at $500C must
honor parameter byte X+9 (0 = FM, 1 = MFM) when setting FD34 bit 6.
Previously it set only the side, so the FM IPL loaded but subsequent MFM
reads failed in strict mode (observed with stock OS-9 and F-BASIC).
The mini-FD read and restore services do not use this density parameter.

The motor startup interval, common motor behavior across the mini drive
selects, standard FDC silicon and detailed WRITE TRACK timing still need
real-hardware verification. Arbitrary mixed-density/nonstandard formats
remain outside the supported geometry.

**Remaining FDD-1 work:** check all ported OS drivers and formatters with
hardware control enabled, correct guest motor/density programming as
required, and enable the mode by default after regression validation.
The DRQ line is modeled from existing DMA/PIO data readiness, not yet from
a full pin-level controller.
