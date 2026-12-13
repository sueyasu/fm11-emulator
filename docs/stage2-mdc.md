# MDC/HDD control

## Command/status behavior

Reference: the original FM-11 emulator `Fm11/MainCpu.cpp`,
`Fm11MDC`, `Fm11MDCSetData`, `Fm11MDCGetData`.

- Parameter requests have status PREQ|DRQ and no IRQ; the 10-byte
  result phase asserts the MDC interrupt until fully consumed.
- SEEK (20h) checks CHR or binary sector addresses against the HDD
  geometry and reports reference SEEK error 90/40/10 for absent
  drives or invalid CHR/LBA, rather than unconditional success.
- Return the AD code (parameter byte 0 low nibble) in result byte 0.
- Return zero in result status byte 3 for NOP, DIAG and SENSE.
- Existing synchronous READ/WRITE DMA and immediate image persistence
  are unchanged. CTest `mdc_command_state` covers the regressions.

## Timed MDC

Provide independent `[hdd] timing = fast|timed`, default fast;
seek, rotation and transfer phases; advancing DMA and completion IRQ
on the virtual clock. Keep the CPU-specific 6844 and 8237 adapters.

## Completion and error regressions

CTest `mdc_b4_errors` exercises invalid CHR and binary-address boundaries,
6809/8088 DMA shortage on READ/WRITE, per-record host-write failure,
command replacement and reset during an active transfer, and the 6809
HDD IRQ gate (FD C2 bit 7) with result-byte acknowledgement.

MDC command replacement, controller reset and timing-mode changes
explicitly discard pending virtual-time operations. Writes persist
only after a complete DMA record and a successful host callback.
Fast mode retains its existing synchronous transfer semantics.

Guest HDD boot, READ/WRITE and FORMAT in both modes complement the
controller-level regressions.

The timed virtual clock defers command result and IRQ until SEEK or
record DMA completion. A read/write command begins with a seek-time estimate
(2 ms settle plus 0.2 ms/cylinder if moving), half-revolution wait
(8.333 ms at nominal 3600 RPM) and 1 ms for the first record. Subsequent
256-byte records advance at 1 ms intervals. Each record is serviced through
the installed CPU-specific HD6844/8237 DMA callback. These are provisional
latencies, not a cycle-accurate MDC model. Writes commit one complete
record after DMA plus successful host persistence; reset/cancellation leaves
future records untouched. The fast mode and preexisting whole-command DMA
remain unchanged. The `mdc_timed_dma` test exercises both CPU cards,
intermediate DMA progress, IRQ/result timing, and reset during WRITE.

## Multiple media

The controller now stores four independent HDD slots (0..3). The guest
unit is ((FDC2 & 3) << 1) | (parameter 0 & 1); units 4..7 are absent.
Geometry, image, host writer, binary/CHR mode and cylinder position are
per slot. The shared command/result/IRQ and DMA interface remains serial.
Timed operations latch both the slot and DMA channel when scheduled.
Media replacement/ejection cancels outstanding work and clears the old
writer; other mounted images and address modes survive. The existing
no-index API defaults to slot 0. The GUI and configuration mount slots 0..3 using [hdd] drive0..drive3.
The legacy image key aliases drive0. Both compatible ROMs select the DIP unit for HDD boot.
The per-slot SET CMASK mode is an implementation assumption pending
hardware documentation. CTest mdc_multi_drive covers both timing modes.
