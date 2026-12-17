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

Enable Bubble memory in Settings > Hardware, Apply, then Reset.
Use File > Bubble memory to select/eject each slot (effective on Reset).
By default the device is disabled: saved image paths are retained but
not mounted, and its menu is disabled.
Files with no host write permission are mounted read-only. Completed
guest writes update the host file immediately. Reset retains the
mounted images. Incorrectly sized or non-regular files are rejected.

INI:

```ini
[hardware]
bubble = true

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

## Bootable guest diagnostics (BUB-2A)

The independent MIT-licensed programs in `roms/bubble/` exercise the
controller from guest machine code rather than through host I/O calls.
When Python 3.10+ and the relevant assembler (lwasm or NASM) are installed,
the standard CMake build generates:

- `build/roms/bubble/bubble-test6809.bub` (6809/6309)
- `build/roms/bubble/bubble-test8088.bub` (8088/V20)

They may also be built explicitly with the targets
`fm11-bubble-test6809` and `fm11-bubble-test8088`. Both images are
131072 bytes and contain no proprietary ROM or OS data.

Mount a **writable copy** in any slot and enable bubble boot only,
with the boot-drive DIP setting matching that slot. Reset the machine.
The test automatically selects that cassette, loads its continuation
from pages beyond the initial IPL and reports:

```
FM-11 BUBBLE TEST 6809
READ 2048 PAGES OK
WRITE/RESTORE OK - PASS
```

The x86 version reports 8088 instead. Each program checks DMA status
and terminal count, reads the complete cassette in 16-page blocks,
compares the first 32 pages with the loaded code, checks the remaining
pages against their individual page-number patterns, inverts and
writes the last 16 pages, reads them back, and restores and verifies
their original contents. PASS means the test completed; FAIL indicates
an I/O or comparison error. The diagnostic is not a filesystem and
must never be run on a valuable data cassette. On failure or reset
during the write test the scratch block may remain modified; recreate
the image before retrying. Use a copy to preserve the generated file.

CTest adds `bubble_diagnostic6809`, `bubble_diagnostic6309`,
`bubble_diagnostic8088`, and `bubble_diagnosticv20`. Each test uses
a temporary writable copy (slots 0, 1, 2, and 3 respectively), checks
the guest's messages and result marker, observes the actual changed
scratch block, and verifies that every byte is restored. The default
tests acknowledge the display mailbox without running a display ROM.
With privately supplied standard boot and display ROMs, for example:

```sh
build/machine_bubble_diagnostic 6809 boot6809_std.bin \
    build/roms/bubble/bubble-test6809.bub 0 display6809_std.bin
build/machine_bubble_diagnostic 8088 boot8088_std.bin \
    build/roms/bubble/bubble-test8088.bub 0 display6809_std.bin
```

The optional display-ROM argument runs the real display CPU rather
than the mailbox acknowledgment stub. The supplied ROMs are not
required for CTest and are not distributed with the diagnostics.
