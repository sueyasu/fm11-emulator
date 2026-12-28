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
until D0 or hardware reset, including across ordinary commands. Masking does not clear pending INTRQ. A disabled drive
cannot execute a new transfer. Side/drive control writes do not reset the
FDC. FD34 bit 7 provisionally resets on assertion and inhibits commands while
held, without ejecting media or modifying the other controller.
FD31–35 and completion latches are shared across the CPU cards.

The 2HD step rate uses the MB8877A 2 MHz hypothesis (3/6/10/15 ms);
the mini FDC remains at 1 MHz. The owner subsequently confirmed MB8877A on the standard card from
FM-11 documentation; its clock and reset wiring need real-machine verification. The RDY input polarity and DSNS
are still uncertain; neither is guessed from a software constant alone.
The initial active-low D2SNS hypothesis caused a regression: both stock
F-BASIC86 and Japanese CP/M-86 read FD36, use bit 7 to select their disk
type and program DMA for 128 bytes when it is clear. The supported disks
require 256 bytes on normal data tracks. With bit 7 high the same read
completes (256/256 bytes, FDC status 00). Preserve the historical idle
high value; the electrical state for other disk types is not established.
INUSE and FD35 bit 7 are retained as latches; the latter's physical motor
connection is unknown.

## Hardware-control mode (default)

The application defaults to `[floppy] hardware_control = true` ("Strict FDD
motor and density control" in the timing settings). This is independent of
floppy timing: fast remains the default and timed adds mechanical delays.
Existing configuration files with an explicit true or false value retain
that choice. The compatibility option (`hardware_control = false`) still
permits older guest drivers that omit motor or density initialization.
Update ported OS boot images and FORMAT/SYS utilities together before using
strict mode; old images can fail to boot or format. The low-level FDC API
retains its unconfigured compatibility behavior for standalone fixtures;
the application applies the configuration at machine creation.

- FD1D bit 7: high starts the mini spindle. A stopped motor rejects data
  commands with NOT READY, suppresses INDEX and stops rotation. Timed mode
  models a provisional 300 ms startup, with seek and spinup overlapping;
  Type I stepping proceeds during startup, but BUSY/INTRQ completion and
  a VERIFY ID search wait for the modeled READY point, as does a sector
  command before searching for an ID. Stopping the motor ends that wait
  and completion then reports the live NOT READY input.
  Fast mode starts immediately. Stopping the motor aborts outstanding data
  transfers; it does not commit a partial write. READY edge force interrupts
  reflect motor state. There is no corresponding motor requirement for
  the standard FDC.
- The mini FDC is fixed MFM (DDEN grounded, 1 MHz, 250 kbit/s, 32 us/byte).
  Standard FD34 bit 6 selects FM (0, 250 kbit/s, 32 us/byte) or MFM (1,
  500 kbit/s, 16 us/byte). With hardware control enabled an ID with the
  wrong density cannot match a READ/WRITE SECTOR search; in timed mode it times
  out after five revolutions. READ ADDRESS uses the selected density and
  includes the MFM A1 sync bytes in its generated CRC.
- D88 density bit 0x40 is retained per sector, including across reformatting
  other tracks. For RAW images the density is inferred from the existing
  sector geometry: compact native 2HD C0/H0 is FM, other tracks MFM.
  Padded RAW images with no 128-byte-sector information retain the existing
  256-byte-sector interpretation.
- Media geometry is per track: D88 images may mix sector counts and
  sizes (128/256/512/1024 bytes; N>=4 is rejected), sparse or
  unformatted tracks, ID C/H fields that differ from the physical
  position, and mixed density. The standard FM-11 2HD format (FM
  26x128 boot track, MFM 8x1024 elsewhere) mounts and boots.
  Capacity checks include the respective FM/MFM byte times and
  estimated per-sector overhead. Type II searches the physical
  track under the head for a matching recorded C (Track Register)
  and R (Sector Register), with optional H comparison. Timed
  searches select the next eligible slot by rotational phase;
  Fast selects the first eligible slot in file order. READ
  ADDRESS/READ TRACK report each slot's recorded fields and data.
  Multi-sector commands search for successive R values and end
  with Record Not Found when the next ID cannot match. RAW images
  keep their known fixed layouts.
- WRITE TRACK parses the streamed FE/data fields generically and
  reformats a track to any geometry that fits the track at the
  selected density (D77/D88 media; RAW media keep their fixed layout).
  Unlike Type II, WRITE TRACK does not require old IDs to match DDEN:
  it can change a D77/D88 track from FM to MFM or vice versa.
  The provisional
  formatter byte budget is 5450 for standard FM and 10900 for standard MFM
  (6400 for mini MFM); these retain the historical formatter approximation,
  not a flux-level model of CRC insertion or index termination.

The compatible 6809 boot ROM standard-FD read service at $500C must
honor parameter byte X+9 (0 = FM, 1 = MFM) when setting FD34 bit 6.
Previously it set only the side, so the FM IPL loaded but subsequent MFM
reads failed in strict mode (observed with stock OS-9 and F-BASIC).
The mini-FD read and restore services do not use this density parameter.

The motor startup interval, common motor behavior across the mini drive
selects, standard FDC clock and detailed WRITE TRACK timing still need
real-hardware verification. Mixed-density and nonstandard formats
are accepted as recorded; see the geometry note above.

## FDD-1 guest compatibility and remaining hardware verification

The ported NitrOS-9 Level 1/2, CP/M-86, CP/M-80, CP/M 3 and MS-DOS 2.11
drivers, IPLs and formatters have been corrected. Owner testing confirmed
operation of all five ports in strict mode and booting of Fujitsu OS-9,
F-BASIC, F-BASIC86 and Japanese CP/M-86. The 8088+Z80 and V20 CP/M IPLs
must retain FM through C0/H0 sector 26 before switching to MFM on H1.
A successful WRITE TRACK in any supported density may end with a nonzero
DMA residual; the FDD-2C ported formatters validate FDC status and the
transferred stream length through its last sector CRC token.
Ordinary sector I/O still requires the full DMA transfer.

These results support enabling strict motor/density control by default;
they are not real-machine validation of the provisional hardware details
listed above. The DRQ line is modeled from existing DMA/PIO data readiness,
not yet from a full pin-level controller.

## FDD-2D: deterministic command fault injection

Start the emulator with `--monitor` (GUI or headless). At the monitor
prompt, arm one rule for a controller, physical drive (0–3), operation,
error and number of matching commands. Ordinary emulation has no active
rule. The configuration is not saved. A reset, replacement/ejection of
the targeted disk, or explicit clear removes the rule and counters.

```text
fdd fault 2hd 0 read crc 1
fdd fault status
fdd fault clear
```

Operations and allowed status values:

| Error name | FDC status | read | write | format |
| --- | --- | --- | --- | --- |
| crc | 08h | yes | yes | no |
| rnf | 10h | yes | yes | no |
| lost | 04h | yes | yes | yes |
| protect | 40h | no | yes | yes |
| writefault | 20h | no | yes | yes |

Select `2d` (Mini FDC) or `2hd` (standard FDC), drive 0–3, and a
positive count (1–1000000). Counts are decimal or 0x-prefixed hex.
A new valid rule replaces the old rule. Status reports remaining and
injected commands, plus the last matching C/H/R register values. It
does not acknowledge the guest's interrupt. Clearing/disarming a rule
does not change a command status that has already been delivered.

The adapter injects a command-level completion error on a ready medium,
before any data bytes are transferred, in either timing/strictness mode.
It raises the ordinary FDC INTRQ, leaves DRQ deasserted and DMA count
unchanged (no DEND/terminal count), and does not modify the media.
READ/WRITE SECTOR includes the multiple-sector opcodes: the rule counts
commands, not individual sectors. RESTORE/SEEK/FORCE INTERRUPT and
commands for other drives never consume a rule. This models a failed
command (including ID CRC error), not physical CRC-bit corruption, a
partially written sector, or a data CRC detected after DMA completion.
Normal timed DRQ-overrun and genuine missing-media behavior remain
available independently.

### Guest regression procedure

Use a disposable data disk, not the only copy of a bootable image.
Test each port in strict Fast mode first, then Timed if practical.
Arm a rule after boot and before the guest operation. The monitor can
be used while the guest is running; `stop` and `cont` can make the
boundary deterministic. Use uncached disk reads and force pending guest
writes to complete before checking the counters.

1. Arm `fdd fault 2hd 0 read crc 1` and read a known file on that drive.
   The first matching command fails; the driver should retry and the
   file should be read correctly. Check `injected=1 remaining=0`.
2. Arm `fdd fault 2hd 0 read rnf 100` and repeat a physical read.
   Expect a bounded failure, not an endless wait or corrupt data.
   The count may include filesystem/OS-level retries in addition to
   the driver retries. Cancel any DOS critical-error retry prompt,
   then clear the rule and verify the same read succeeds.
3. Arm `fdd fault 2hd 0 write protect 100` and attempt a write.
   Expect failure without changing the affected sector; a driver
   should not retry write protect within the same physical request.
   Clear the rule and verify a normal write, then verify by readback.
4. Arm `fdd fault 2hd 0 format writefault 1` and FORMAT a disposable
   disk. Expect WRITE TRACK failure, not false success. Verify status,
   clear, then format and read/write the disk normally.

Repeat with `2d` and the drive number corresponding to the mounted
image. OS drive letters/device names are not the same as controller
drive numbers. Use `lost` to exercise the other retryable status bit.
Normal disk cache hits do not consume a rule.

### Physical write-protect regression (CP/M cache preflight)

Set bit 4 of the D88 header byte at offset 0x1A on a disposable image
before mounting it (for example, change 00 to 10 hex). The guest can
sample the write-protect input in Type I status, including after an
idle FORCE INTERRUPT D0. WRITE SECTOR and WRITE TRACK must fail
without DRQ, DMA movement or image changes. Normal reads still work.

The `write protect` command fault above is intentionally *not* the
same as write-protected media: it only fails matching physical write
commands, and is invisible to the preflight status read. A delayed
cache write-back failure (including this injected fault) may still
halt the guest to protect dirty data. To test rejection of a new
logical write before it dirties the cache, use the D88 flag instead.


`fdd2_fault_injection` tests the emulator-side contract on both CPU
adapters, both timing modes and strict/compatibility modes, including
2D, standard FM and standard MFM. It exercises one-shot and repeated
failures, DMA residuals, IRQ acknowledgement, no host writes on failure,
normal read/write recovery and monitor lifecycle. Guest-level retry
policy and full OS error-reporting still require the guest tests above.

## FDC-1: independent MB8877A controller state

Reference: Fujitsu MB8876A/MB8877A data sheet, October 1986, edition 2.0,
pp. 4-28, 4-30–4-33
(https://map.grauw.nl/resources/disk/fujitsu_mb8876a.pdf).
The chip specification takes precedence over reference emulator behavior.

- Both FDCs use the same transfer implementation, but each owns its own
  buffer, selected transfer drive, length, cursor, direction and result.
  Every DMA/PIO data access specifies the FDC channel (0=mini, 1=standard).
  Neither an error, media exchange, D0 abort, nor FD34 software reset on
  one FDC may discard or consume bytes from the other FDC.
- The data register retains transferred/read or written bytes. Command
  and status latches at the same bus address are distinct. The mini
  visible status is no longer stored on the 6809 CPU card.
- The data sheet forbids loading CR/TR/SCR during BUSY, except for
  FORCE INTERRUPT in CR. For prohibited writes we choose deterministic
  ignore behavior, not a synthetic command failure or cancellation of the
  current command. Internal register updates and the DMA/PIO data port
  are separate from guest TR/SCR writes.
- The controller IRQ is channel-local, and an accepted command clears
  the previous IRQ except for the Type IV immediate-interrupt latch.
  Status-read acknowledgement and the FM-11 IRQ enable bits remain
  separate (see FDC-5).
- FD34 reset discards the standard controller's buffer, command, pending
  seek/transfer/format/force events and completion result only. Whole
  machine reset discards both buffers but preserves media and dirty data.
  Electrical reset polarity/register defaults not established by the
  supplied FM-11 circuit remain the existing provisional values.

`fdc1_controller_state` exercises concurrent controller transfers,
6809 PIO, simultaneous timed 8088 DMA, BUSY register access, D0, data
latches, independent INTRQ acknowledgement and standard soft reset.
`timed_floppy_write_track` now distinguishes an illegal command issued
while SEEK is BUSY (ignored) from an idle WRITE TRACK with head mismatch
(rejected). No changes to disk formats or guest drivers in this stage.

Detailed Type I flags/physical head movement, Type II transfer timing,
Type III track representation/INDEX, and Type IV conditional interrupt
semantics are the following stages, not completed by FDC-1.

## FDC-2 — Type I positioning and status

Both adapters and both FDCs now use one RESTORE/SEEK/STEP state machine.
The internal track counter and mechanical cylinder are separate: SEEK
steps by the difference between the data and track registers, STEP retains
the controller direction, and U controls updating the track register.
Each drive retains its physical cylinder across selection and media changes.
TRACK00 is a drive input. Fast completes the same steps synchronously;
timed exposes the selected step interval (provisional standard 2 MHz,
confirmed mini 1 MHz), and the counter advances per step. Strict Fast and
Timed require a physical cylinder match for sector lookup.

V loads the head, allows settling (15 ms at 2 MHz, 30 ms at 1 MHz), and
searches for an ID with a matching cylinder and selected density; a failed
search reports seek error after the model's five revolutions. D88 A0 ID CRC
markers are retained, including when another track is formatted; if no
valid matching ID is found and a bad ID is encountered, CRC error is also
reported. RAW assumes valid ID fields. D88 is still restricted to supported
canonical CHRN geometries. Type II error classification followed in FDC-3;
Type III is a later stage.

Type I reads expose BUSY, INDEX, TRACK00, CRC/seek error, head-loaded,
write protect and NOT READY. A data-less seek can complete without an
inserted disk; NOT READY still reflects the drive. On the mini FDC in
timed hardware-control mode, stepping overlaps the provisional spindle
startup while completion and VERIFY wait for READY, so a RESTORE issued
immediately after motor-on does not complete with transient NOT READY.
Reading status acknowledges normal INTRQ without reasserting it on
later scheduler ticks. The HLT input
wiring is not confirmed: head-loaded reflects the modeled HLD/assumed HLT,
with idle unload after 15 index edges (synthetic polled edges in Fast).
Mechanical end stops, rotational ID placement and spin-up remain models,
not measurements on the physical standard FDC.

## FDC-3 — Type II transfer and error classification

READ/WRITE SECTOR now honor every command flag bit on both adapters,
both controllers and both timing modes. `m` continues multi-record
transfers; `S`/`C` compare the ID H field against the command (the
physical side still comes from the FD1C/FD34 latch, as wired on the
FM-11; the SSO output connection is not confirmed); `E` delays the ID
search by the head-load settling time (15 ms at the provisional
standard 2 MHz, 30 ms at the mini 1 MHz, overlapping spindle
startup, timed mode only); `a0` writes a deleted data address mark.

The medium model retains each sector's data address mark and D88
status byte. D88 images with deleted marks (+7 bit 4, or the +8=10h
variant), data CRC errors (B0), missing ID marks (E0) and missing
data marks (F0) now mount instead of being rejected. Completion
status follows the data sheet: record type (bit 5) for a deleted
mark read, data CRC (bit 3) after transferring a B0 sector, Record
Not Found plus CRC (18h) when the search encounters a bad ID field,
Record Not Found for a side-compare mismatch, head/density mismatch
or missing data mark, NOT READY (80h) without a search when no
usable drive/media is selected, write protect (40h) before the
search, and Write Fault (20h) when the host image cannot be
persisted. A completed WRITE SECTOR records the command's mark and
clears recorded CRC/mark-missing status, persisting the D88 header
bytes with the data; WRITE TRACK records F8 marks and preserves
other tracks' mark/status bytes. A deleted mark does not stop a
multi-record command; a data CRC does. Parameters captured at
command issue drive the timed transfer, so guest register writes
during the rotational search cannot retarget it, and TR/SCR writes
during BUSY are ignored on the 8088 card as well as the 6809 card.

DMA transfer count and FDC command termination are separate, as on
the chip. A multi-record command does not end at DMA terminal count
(no such wiring is confirmed on the mini FDC card): it continues
through successive sector IDs with the sector register advancing,
accumulating Lost Data for unserviced DRQs, until a terminating
error, FORCE INTERRUPT from the guest, or the search for the ID
past the last sector on the side-track times out with Record Not
Found and SCR one past the final sector. The same applies inside a
single data field: a short DMA read loses the remaining bytes, and
a write that has received its first byte fills subsequent missed
DRQ positions with zero bytes. An unserved initial WRITE DRQ
terminates the whole command with Lost Data without opening the
write gate or changing the sector, including its D88 attributes.
The initial deadline is 11 FM or 22 MFM byte times (WD179x
compatible timing); exact on-disk gaps remain approximated.
Missed read bytes are discarded at their actual positions. Fast DMA
multi-record transfers service the first sector synchronously and
subsequent sectors through the event scheduler, allowing the guest
to issue FORCE INTERRUPT or reprogram DMA at terminal count.
Disabling the selected drive reports NOT READY even in compatibility
mode; motor stop aborts pending mini-FDC PIO with BUSY/DRQ cleared. On the 8088 card,
fast mode has the same programmed-I/O path as the 6809 card when
the 8237 channel is masked. D77 containers share the D88 layout and
go through the same loader, including sector ID, size, density,
CRC-error attributes, deleted marks and write-protect flag. Type III track commands are covered by FDC-4 below; Type IV
conditional interrupts are covered by FDC-5 below.

`fdc3_type2` covers the mark/CRC medium model, timed classification,
side compare, deleted-mark round trips, E delay, absent-media
NOT READY and multi-record/DMA-count separation across both
adapters, both controllers and both timing modes, plus 8088 fast
PIO, short/wrong-direction DMA, first WRITE DRQ timeout, missed
byte positions and preservation of the next sector at a DMA boundary. `floppy_multi_sector` covers
DMA/PIO multi-record transfers and DMA edge cases on both cards.

### BOOT-FDC: compatible boot ROM deadlines

The compatible 6809/6309 and 8088/V20 ROM IPL paths use PTM
channel 3 (external 19.2 kHz, interrupts disabled) for floppy
RESTORE and single-sector READ completion, rather than a CPU-loop
count. Five intervals of 57,600 ticks give a nominal
15-second deadline per command. This accommodates motor spin-up
and rotational search even at reduced FDD speed; the deadline
does not grow or shrink with the CPU speed setting. On timeout
the ROM issues FORCE INTERRUPT (D0h) and the read path disables
or masks the DMA channel. The boot ROM restores its temporary
PTM configuration before handing control to the IPL or entering
the no-boot wait. The public floppy boot services at 5006h–500Fh
(6809/6309) and FF00:0006h–000Fh (8088/V20) use the same
five-interval deadline, including SEEK before a READ. After IPL
handoff they borrow the default T3 latch (continuous external
clock, IRQ disabled) and reload FFFFh on success or failure. They
never write the PTM control registers or the other timer latches.
These are early boot services: T3 must still be available to the
ROM, not configured for OS use. WAIT-1 below extends the deadline
policy to HDD, bubble and the 8088 string API.

The compatible boot tests exercise strict timed floppy boot with
artificially high CPU clocks, controller stalls during RESTORE
and READ, and DMA/FDC cleanup. The public floppy tests also run
at 50 MHz (6809) and 100 MHz (8088/V20), force a stalled
controller to time out after five PTM expiries, and verify that
T1/T2 settings are unchanged and the borrowed T3 latch is
released. The 8088/V20 tests include SEEK stalls and retain the
OS-owned T3 preservation check for immediately completing HDD calls.

## FDC-4 — Type III commands (MB8877A)

Reference: Fujitsu MB8876A/MB8877A data sheet, command table, status
summary and IBM 3740/System 34 formatting examples (pp. 4-32–4-36),
https://map.grauw.nl/resources/disk/fujitsu_mb8876a.pdf.

READ ADDRESS transfers CHRN and the two ID CRC bytes, including a bad
ID CRC (08h); a missing ID mark is skipped, while deleted data marks,
missing data marks and data CRC errors do not affect the ID read.
The sector register receives the ID cylinder byte, not the ID sector
number. Strict mode uses the physical cylinder and MFM sync bytes in
CRC calculation; consecutive Fast ID reads advance the modeled spindle.
Compatibility Fast mode retains legacy logical-cylinder/CRC behavior.
The E bit delays timed commands by 30 ms (mini) or 15 ms (standard).

READ TRACK is implemented on both CPU cards, with DMA or programmed
I/O. Timed mode waits for INDEX and streams one revolution. The
strict-mode nominal lengths are 6250 bytes for mini MFM (300 rpm,
250 kbit/s), 10416 for standard MFM (360 rpm, 500 kbit/s), and 5208
for standard FM (360 rpm, 250 kbit/s). The data includes generated gaps,
ID and data marks, CRCs, and D88 error/deleted-mark metadata; READ
TRACK does not report sector-level CRC or RNF status. Short transfers
report Lost Data. The sector register is unchanged.

Strict WRITE TRACK waits for the modeled INDEX in Timed mode and
consumes one revolution of physical byte slots. F7 consumes two
slots but only one host/DMA byte; DMA terminal count and the FDC
completion interrupt are independent. Fast strict mode uses the
same slot budget without real-time delay. Both adapters support
PIO as well as DMA. NOT READY and Write Protect are checked
before transfer; insufficient bytes report Lost Data (04h), and
an unrepresentable format or failed persistence reports Write Fault
(20h), not RNF. Legacy non-strict mode retains the previous
6400/10900 host byte budget. Standard density remains controlled
by FD34, mini MFM by the fixed DDEN wiring.

This is a sector-image model, not a flux or raw-bitstream emulator:
READ TRACK synthesizes gaps and CRC bytes; exact original
rotational ID placement, gap lengths, missing clock bits, weak bits,
exact rotational placement of duplicate IDs and partial physical
write-gate effects cannot be preserved by RAW/D88. WRITE TRACK
commits the streamed layout atomically if it fits the track;
in strict/timed operation the logical TR must match
the physical cylinder. F7 in a sector payload cannot be represented;
MFM F5/F6 payload bytes become A1/C2. The initial WRITE TRACK DRQ is
modeled at the start of the write interval. The real standard FDC
rotation/clock and exact write gate/first DRQ timings still need
hardware confirmation.

The expanded fdc_read_address test covers strict READ/WRITE TRACK,
FM/MFM, both CPU adapters and controllers, Fast/Timed, DMA/PIO, CRC
bytes, F7 slot accounting, short DMA and absent media. fdc3_type2
also tests READ ADDRESS with D88 ID/data errors. Existing
floppy_write_track and timed_floppy_write_track tests retain their
compatibility-mode coverage.

## FDC-5 — Type IV FORCE INTERRUPT

The MB8876A/MB8877A data sheet (pp. 4-31–4-33) defines the four
interrupt condition bits and the status-register acknowledgement exception.
The detailed Type IV status transition and D8/D0 acknowledgement rules
are additionally described in the WD179x family documentation.

- D0 terminates current work without a completion interrupt. DMA/PIO
  requests and scheduled seek/sector/track work are discarded without
  fabricating terminal count or committing incomplete writes.
- During BUSY, retain the previous command's status class and existing
  error flags, clearing BUSY and the live data request. On an idle FDC,
  select Type I status, with live READY, TRACK00, INDEX, head load and
  write protect inputs and cleared previous command errors.
- D8 (I3) asserts INTRQ immediately and remains asserted across
  status reads and ordinary commands until D0 or controller reset.
- D4 (I2), D2 (I1), D1 (I0) monitor the next INDEX, READY falling
  edge and READY rising edge respectively, in any combination.
  A status read acknowledges a conditional IRQ but does not disarm
  its conditions. Each subsequent qualifying edge can assert it again.
  A new command replaces conditional monitoring.
- Use the current drive selection and live READY input, including
  insertion/ejection, drive disable, motor switch and spin-up.
  The two controllers and their interrupt masks are independent.
- INDEX IRQ uses emulated elapsed disk time in both Fast and Timed
  modes, not the number of guest I/O reads. Fast ordinary commands
  still have no mechanical latency.

Tests cover both CPU adapters and controllers, Fast/Timed mode, repeated
index interrupts, immediate IRQ acknowledgement, cancellation, drive
selection and media exchange. Internal microinstruction timing after
FORCE INTERRUPT and the exact electrical READY/INDEX waveform are not
modeled; the sector-image format cannot represent a partially written
physical sector.

## FDC-6 — integrated specification regression

The final regression complements, rather than replaces, the per-command
tests from FDC-1 through FDC-5. It uses the actual guest I/O ports for
both CPU adapters. The FDC command set comprises 11 commands; all 256
command bytes (including flag combinations) are exercised in
`fdc6_integration` on both controllers, in Fast/Timed and strict/legacy
modes (4096 cases). Type I checks stepping, the track update and verify
flags and the four step rates. Type II/III checks dispatch, side compare,
the first DRQ/BUSY phase, command/track/sector register writes during
BUSY, FORCE INTERRUPT cancellation and recovery. Full transfers,
individual error conditions and timing are checked by the earlier
tests. Type IV checks all condition combinations including READY
edges, INDEX, immediate IRQ, acknowledgement and D0 cleanup.

Fast-mode conditional INDEX interrupts now expose the corresponding
live INDEX pulse in Type I status, using the same modeled rotational
phase as Timed mode. Ordinary legacy Fast Type I polling is unchanged.

| Area | Regression tests (representative) |
| --- | --- |
| Registers, command decode, boundaries | fdc1_controller_state, fdc_command_decode, fdc_b3_boundaries, device_guest_bounds, fdc6_integration |
| Type I positioning and timing | fdc2_type1, timed_floppy_seek |
| Type II read/write, multi-record, errors and marks | fdc3_type2, floppy_multi_sector, fdd2_fault_injection, timed_floppy_byte_drq |
| Type III address/track read/write, CRC, density, format | fdc_read_address, floppy_write_track, timed_floppy_write_track |
| Type IV IRQ conditions and abort | fast_floppy_force_interrupt, timed_floppy_force_interrupt, fdc6_integration |
| MC6844 / 8237, DMA count, IRQ, PIO and independent FDCs | main6809_dma_*, main8088_dma_*, main8088_fdd_dma, machine_floppy_shared, fdc6_integration |
| Drive selection, readiness, motor and density | fdd1_hardware_control, fdd1_interface, floppy_four_drives, timed_floppy_rotation |
| RAW / D88 / D77 file persistence, exchange and write protection | live_floppy_mounts, main6809_floppy_d88, cold_reset_media |
| Boot and timeout recovery | compatible_boot6809, compatible_boot8088, compatible_rom_boot6809/8088 |

The concurrent tests run 16 cases: abort an incomplete PIO write on
one FDC while the other completes a PIO or DMA read, in both directions,
on both CPU adapters, in Fast/Timed mode. Check payload, DMA count/TC,
IRQ acknowledgement, unchanged aborted media and successful reuse of
the cancelled controller. The live mount tests exercise D88 and D77
through the actual host-file loader and writers on both types of FDC:
sector error/deleted-mark metadata, deleted-mark writes, formatting a
different track, remount, header write protection and unchanged protected
media. RAW round trips and media replacement are also covered.

### Final acceptance

- Run the full CTest suite in the ordinary and ASan/UBSan builds.
- In strict Fast and strict Timed, boot the supported 2D/2HD media
  for Fujitsu OS-9, F-BASIC, F-BASIC86, Japanese CP/M-86 and CP/M-80,
  NitrOS-9 L1/L2, ported CP/M-80, CP/M 3, CP/M-86 and MS-DOS 2.11
  (both applicable CPU configurations). Exercise read, write, copy
  and the OS's supported format operation on disposable images.
- Check strict Timed boot at unthrottled speed and at normal emulation
  speed; test media exchange and representative CRC, RNF and
  write-protect recovery without changing guest workarounds.

This completes the controller command coverage within the supported
sector-image model. It is not proof of electrical or flux-level
equivalence: restrictions listed in FDC-2 through FDC-5 remain, including
canonical CHRN geometry (40/77 cylinders), generated track gaps/CRC,
and no partial physical write-gate representation. The provisional
standard FDC clock, READY/INDEX details and FM-11 interface input
polarities (including DSNS/D2SNS) still require hardware evidence.


## WAIT-1 — remaining compatible ROM deadlines

Both boot ROMs use the existing PTM T3 deadline for HDD result
waiting and bubble READ (up to five 57,600-tick intervals, nominally
15 s per command). The 8088 public STRING OUT API uses a separate
9,600-tick (500 ms) deadline for each READY and HALT phase.
Successful device status is checked before the timer expiry; an
already completed operation returns without arming T3.

During boot, the ROM owns the timer configuration and restores
the documented handoff state as before. After handoff, a blocking
public ROM service requires T3 to be reserved for the ROM, in its
default 16-bit continuous external-clock 19.2 kHz mode, no divider
or IRQ. As for the previous FDC API, it borrows only the latch,
reloads FFFFh on success or timeout, and does not write the control
registers or T1/T2. The latch write is protected against IRQ/FIRQ
(or maskable x86 interrupts) because the PTM MSB buffer is shared.
The immediate HDD/bubble/string paths do not borrow T3. The PTM
cannot expose the current control/latch registers for saving and
restoring an arbitrary OS-owned configuration. Do not invoke a
blocking ROM wait with T3 owned or reconfigured by the OS.

On expiry, bubble READ masks/disables its DMA channel and resets
the bubble controller. HDD boot/read failure disables or masks DMA
channel 2; a timed-out command is not presumed complete. STRING OUT
releases the HALT request if the HALT phase expires. Public register
and error return conventions are retained.

`compatible_wait6809` / `compatible_wait8088` exercise the actual
ROM and both CPU variants, including high CPU speeds, timed HDD
boot and read/restore API, suppression of bubble completion, and
delayed/stalled STRING OUT READY and HALT acknowledgement. Simulated
stalls advance PTM time without advancing the stalled disk or
inject the delayed subsystem acknowledgement. Verify the deadline,
CF/C status, DMA cleanup, data and unchanged T1/T2 configuration.
The existing fast HDD API check with an unrelated T3 setting remains.
The bubble model completes synchronously; its stalled indication is
injected by the test, rather than claiming physical bubble timing.
