# Floppy disk controllers

The Mini-FDC (2D) and standard FDC (2HD) support up to four drives
each. Both main CPU families use the shared floppy device with their
own DMA and controller-register adapters.

## Timing and configuration

```ini
[floppy]
timing = fast
hardware_control = true
```

`hardware_control` (default `true`) enables strict, hardware-correct
motor and FM/MFM density control; `false` is a compatibility option
for older guest drivers that omit motor or density initialization.
D88/D77 write-protect flags are honored before any data transfer.
See [FDD interface](fdd-interface.md) for the register contract,
strictness rules, write-protect behavior and the monitor `fdd fault`
error-injection command.

- Fast (default): synchronous command execution and sector-atomic DMA;
  6809 programmed I/O completes when the final data byte is transferred.
- Timed: mechanical head movement, spindle phase, sector arrival,
  byte-paced DRQ, and rotational WRITE TRACK.
- The real-time runtime advances timed disks from host monotonic
  elapsed time independently of CPU pacing. Deterministic execution
  uses guest cycles or explicitly advanced virtual time.
- Neither mode provides complete WD17xx magnetic or cycle accuracy.

## Type I: RESTORE, SEEK and STEP

Timed mode maintains a physical head position per drive, distinct from
the logical track register. STEP direction is remembered and the
update-track bit determines whether the logical register is changed.
Movement uses approximate 6/12/20/30 ms step rates plus 15 ms settling.
BUSY remains set until movement finishes; writing the logical track
register alone cannot reposition the head. Fast mode uses simplified
immediate track updates.

## Type II and READ ADDRESS

Timed spindle rates are nominally 300 rpm (2D) and 360 rpm (2HD);
INDEX is a 2 ms pulse. Sector IDs are approximately uniformly spaced.
Missing IDs or mismatched cylinders produce RNF after five revolutions.
Nominal byte spacing is 32 microseconds for 2D and 2HD FM boot sectors,
16 microseconds for normal 2HD MFM sectors. Unserviced byte DRQs can
cause Lost Data. Fast DMA transfers synchronously without rotational
delays.

Multi-sector READ/WRITE (90h/B0h) retains DMA address/count and advances
the sector register through the current side-track, stopping at DMA
terminal count or the final sector without wrapping to another side.
The 6809 PIO path can likewise continue across adjacent sectors.
A new command or Force Interrupt cancels pending work.

READ ADDRESS (C0h) supplies six bytes: C/H/R/N/CRC high/CRC low.
Normalized RAW/D88 images use a synthesized CRC16 over FE+CHRN.
The 2HD adapter synchronizes FD32 with the encountered sector ID.

## WRITE TRACK

Timed WRITE TRACK (F0h) supplies the format stream through DMA over one
revolution (200 ms for 2D, about 166.7 ms for 2HD). The nominal stream
lengths are 6400 and 10900 bytes respectively. BUSY remains asserted
until the end; invalid head position, an ongoing SEEK, missed bytes
or invalid streams report errors without committing a partial track.
Fast mode formats synchronously. Successful media writes are persisted
to the host image.

## Completion notifications and Force Interrupt

FD1F (2D) and FD37 (2HD) expose command completion in bit 6. On the
6809 card, completion is also delivered through the Mini-FDC IRQ
source (FD02 output bit 5, FD03 input bit 3) or the extended 2HD IRQ
source (FD2C output bit 3/input bit 6, FD03 input bit 5).
Reading FD1F/FD37 acknowledges the corresponding 6809 IRQ source.
The DMA interrupt controlled by FD55 is independent of FDC completion.
Synchronous fast commands and errors assert completion immediately;
6809 PIO waits until the final byte rather than asserting completion
at dispatch. Timed commands assert completion when the modeled
operation finishes. The 8088 adapter exposes the FD1F/FD37 latches
for firmware polling.

Force Interrupt D0h aborts without an interrupt, D8h aborts and
asserts INTRQ immediately. D4h, D2h and D1h arm one-shot INDEX,
ready-down and ready-up conditions respectively. A new command cancels
the pending condition. In fast mode either the command/status
register (FD18/FD30) or the completion register (FD1F/FD37) advances
the same polling-based approximation; INDEX is approximated by
256 polls. Timed mode uses the virtual disk clock.

## Limitations and diagnostics

Physical gaps, on-media CRC errors, full READ TRACK, motor spin-up,
seek verification and media-error timing are not fully modeled.

Use `fm11-sdl --trace-fdc` in timed mode to inspect Type-II command,
sector arrival, DMA and transfer-completion events. Diagnostics are
off by default.

## Regression tests

- `fdc_command_decode`, `timed_floppy_seek`, `timed_floppy_rotation`
- `fdc_read_address`, `floppy_multi_sector`, `fdc_b3_boundaries`
- `timed_floppy_byte_drq`, `timed_floppy_write_track`
- `main6809_floppy_irq`, `main6809_irq`
- `fast_floppy_force_interrupt`, `timed_floppy_force_interrupt`
- `timed_floppy_rom_status`, `compatible_boot6809`, `compatible_boot8088`

```sh
cmake --build build
ctest --test-dir build --output-on-failure
```

Guest boot and disk-operation checks in both timing modes complement
the automated tests; they do not establish complete hardware equivalence.
