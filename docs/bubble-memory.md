# 128 KiB magnetic bubble memory (logical emulation)

The FM-11 system board supports raw 131072-byte cassette images. An
image is 2048 consecutive 64-byte pages, without a header or defect map.
Four independent slots are available. Images are not implicitly created
or formatted. Do not mount a writable image in multiple slots or
emulator processes at the same time. To prepare a blank cassette:

```sh
truncate -s 131072 blank.bub
```

Use a new filename: the command truncates an existing file if specified.
A zero-filled cassette is not an OS or formatted filesystem. Software
must initialize its contents as appropriate.

Use File > Bubble memory to select/eject each slot (effective on Reset).
Alternatively use the Bubble memory tab in Settings, Apply, then Reset.
Files with no host write permission are mounted read-only. Completed
guest writes update the host file immediately. Reset retains the
mounted images. Incorrectly sized or non-regular files are rejected.

INI:

```ini
[bubble]
drive0 = blank.bub
drive1 =
drive2 =
drive3 =

[DIPSW]
2D_FDD = false
2HD_FDD = false
HDD = false
bubble = true
rom_boot = false
boot_drive = 0
```

The DIP switch selects boot eligibility independently of mounting. Boot
priority is HDD, 2HD, 2D, bubble, ROM. The compatible 6809 boot ROM loads
16 pages (1024 bytes) at 0400h; the 8088 boot ROM loads 8 pages (512
bytes) at physical 07C00h. No OS image is distributed with the emulator.

## Evidence and I/O contract

The DMA-based implementation is derived from the observed I/O operations
of the supplied FM-11 boot ROMs and F-BASIC86/Japanese CP/M-86 drivers,
not from their implementation code. Both CPU cards access FDD0h–FDD7h;
the 6809 uses HD6844 channel 3 (FD4Ch–FD4Fh, FD53h, FD97h), the
8088 uses 8237 channel 3 (ports 16h, 17h, 1Ah–1Ch, 23h).

| Register | Meaning in this model |
|---|---|
| FDD0 | Reserved/data latch (PIO not implemented) |
| FDD1 | Command; 0Fh reset, 41h/C1h read, 42h/C2h write |
| FDD2 | Status: bit 0 busy, bit 1 error, bit 7 completion |
| FDD3 | Error detail (low nibble; model-defined for simulated failures) |
| FDD4–5 | First page, high byte then low byte |
| FDD6–7 | Number of pages, high byte then low byte |

The supplied 8088 ROM uses a contiguous address (slot * 0800h + page).
The supplied 6809 ROM uses slot * 4000h + page; the controller accepts
both encodings. A transfer must stay inside one cassette. Regions
between the four high-bit-selected cassette windows are invalid except
for the contiguous addressing alias. With all slots empty, reads
return FFh (undriven bus). With a controller present, requests to an
empty slot complete with error. A write is not issued to the host
unless the entire DMA transfer succeeds. Invalid range, write
protection, short DMA, host I/O failures and unsupported commands are
reported as errors.

The implementation performs DMA synchronously, not on a magnetic-loop or
rotation schedule. Defect-loop mapping, ECC, special maintenance/format
commands, controller interrupt routing, and PIO/FIFO operation are not
yet modeled; error detail numbers are provisional. Successful transfers
and terminal counts are verified with synthetic images. The two stock
boot ROMs are not distributed or included in automated CTest fixtures.

## Regression tests

- machine_bubble: shared media across the CPU cards, 6844 and 8237 DMA
  reads/writes, terminal count, last page, out-of-range, absent cassette,
  write protection, failed mounts, reset, and INI round trip.
- compatible_bubble_boot6809 / compatible_bubble_boot6309 / compatible_bubble_boot8088 / compatible_bubble_bootv20: build the
  compatible boot ROM and execute a synthetic IPL from cassette 3.
  With locally supplied standard ROMs the same test can be run as
  `machine_bubble 6809 boot6809_std.bin display6809_std.bin` and
  `machine_bubble 8088 boot8088_std.bin`.
