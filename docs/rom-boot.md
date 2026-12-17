# ROM boot (ROM-1A / ROM-1B / ROM-1C)

## 6809 ROM card (ROM9)

The 6809 FM-11 standard bootstrap (observed in V1L1111182 and
V2L2120684) checks FD23 bit 3 (active low), writes 01 to FD1F,
reads 512 consecutive bytes from FD1F into 0400h, checks the ROM9
signature at offsets 3..6, and transfers execution to 0400h on success.

The optional ROM boot card occupies the mini-FDC I/O slot FD18..FD1F.
It is separate from the motherboard boot ROM and is read-only. Specify
a user-supplied raw binary image:

```ini
[DIPSW]
main_cpu = 6809
rom_boot = true
2D_FDD = false
2HD_FDD = false
HDD = false

[rom_card]
image = /path/to/card.bin
```

Select either the bundled compatible or an original 6809 boot ROM. Eject all 2D disks before
installing the ROM card; simultaneous 2D mounting is rejected.
2HD and HDD remain independent. An empty image path removes the card
when hardware settings are applied. The ROM DIP switch and installation
are independent; the default is off/absent.

ROM-1A models the observed sequential read protocol: writing 01 to
FD1F starts at image offset zero, each read advances one byte, and
a machine reset resets the position. Other read registers return FF
and other writes do nothing. At EOF reads return FF without wrapping.
The accepted 512-byte to 64-KiB image range covers the reported ST
BASIC configuration (7 MBM2764 chips, 56 KiB) and 8088 option ROM
configuration (2 MB83256 chips, 64 KiB), while permitting small test
and monitor images. The limit does not imply a verified address map. Address-counter width,
other command values, banking, electrical open-bus behavior, and actual
ROM BASIC layout remain unverified. No original BASIC data is included.
The compatible 6809 bootstrap checks ROM9 after disk boot attempts,
sets FFEA to 08 (no drive number), and enters the 512-byte IPL at 0400h.
The stream position stays at offset 512 for subsequent guest reads.

Tests use a synthetic image, not a copy of proprietary firmware.
```sh
cmake --build build
ctest --test-dir build -R 'rom_boot|option_rom|machine_dipsw_config' --output-on-failure
```

## 8088/V20 option ROM (ROM8)

The standard 8088 boot ROM v3.3 checks the active-low ROM boot DIP
(FD23 bit 3). After higher-priority enabled media fail, it compares
the four bytes at F000:0003 with ROM8 and, on success, jumps directly
to F000:0000. AX contains the firmware's memory-detection result.
Unlike ROM9, ROM8 is executed directly, not copied by the bootstrap.

The 8088 card's J1 jumper selects either system RAM (default) or an
option ROM at physical F0000h..FEFFFh, as documented in the corrected
FM-11 card memory map:
https://haserin09.la.coocan.jp/shohyo.html
The 8088 card's boot firmware overlay at FF000h..FFFFFh takes priority
and remains accessible. A raw image of 512 bytes to 64 KiB is accepted,
starting at offset zero (F0000h). Only the first 60 KiB are visible;
the final 4 KiB of a 64-KiB image are hidden by the reset ROM.
Missing bytes in the selected window return FF; writes to the window
do not modify ROM or underlying RAM. This also prevents the standard
firmware RAM probe from counting the option ROM as writable RAM.
The option ROM is local to the 8088/V20 card, independent of the
6809 ROM/FDD slot. No 2D disk exclusion applies to this option ROM.

```ini
[main_8088]
installed = true
cpu = 8088
rom = builtin
option_rom = /path/to/option.bin

[DIPSW]
main_cpu = 8088
rom_boot = true
2D_FDD = false
2HD_FDD = false
HDD = false
```

An empty option_rom restores RAM (J1 open). Installation is independent
of the ROM boot DIP; image changes take effect on Apply/Reset. The bundled compatible 8088 bootstrap supports the same ROM8 signature
and direct entry, after enabled disk media.
The 64-KiB chip capacity and 60-KiB visible aperture are distinct;
unverified details (physical empty-socket bus value, ROM chip order,
and whether the hidden final 4 KiB can ever be accessed by another
mechanism) are not asserted as measured hardware behavior.

The CTest main8088_option_rom tests synthetic ROM8 boot on both CPU
variants, overlay boundaries, reset, missing/invalid signature, and
unchanged shared RAM. An optional path argument uses a user-supplied
standard boot ROM v3.3 (tested separately from the redistributable fixture,
with simulated display readiness, warm and cold reset, and the RAM-bank
bitmap verified):
```
./build/main8088_option_rom /path/to/standard-boot8088.bin
```

## Compatible boot ROMs (ROM-1C)

Both bundled boot ROMs try enabled media in order HDD, 2HD, 2D, ROM.
ROM boot uses normal guest I/O or memory cycles, not emulator HLE.
An absent image or invalid signature falls through to the existing
no-media CWAI/HLT wait. The ROM DIP is independent of installation.
The compatible ROM8 entry preserves the RAM bitmap in AX, ES=F000,
DS=SS=0 and uses the compatible reset stack at 0F80h. Both ROM paths
use the existing display-handoff and PTM-restore routines. No original
BASIC or other application ROM data is included.

The compatible_rom_boot6809 and compatible_rom_boot8088 tests execute
synthetic images using the assembled compatible firmware and verify the
handoff, failed-signature wait, DIP gating and priority against disks.

## Independent machine-language monitors

Build with lwasm (6809/6309) and NASM (8088/V20):

```sh
cmake --build build
ctest --test-dir build -R rom_machine_monitor --output-on-failure
```

The 4-KiB images are generated at `build/roms/monitor/monitor6809.bin`
and `build/roms/monitor/monitor8088.bin` respectively. Installed packages
place them in `/usr/share/fm11emu/roms/monitor/` (relative to the install
prefix). These are guest ROM images, not replacements for the reset ROM
or the emulator debugger. The source is in `roms/monitor/` under MIT.

Select the matching ROM card or option ROM image in the settings (or
the configuration file examples above), enable ROM boot and disable disk
boot for initial testing. Apply and reset. For ROM9, eject 2D disks first.
Both monitors use native keyboard I/O and sub-CPU CHARACTER OUT, with
no emulator-specific calls.

Commands (hexadecimal, one to four digits per operand, case insensitive):

| Command | Function |
| --- | --- |
| `D 2000` | Open the 256-byte screen editor starting at 2000 |
| `D` | Resume the last editor page, cursor and input mode (initially 2000, HEX) |
| `E 2000 A5` | Write one byte |
| `G 2000` | Jump to address (reset to return) |
| `S 0100` | Select segment for D/E/G/LOAD/SAVE (8088/V20 only; initially 0000) |
| `SAVE 2000 20FF [@NAME]` | Record a memory range (inclusive), optionally with a label |
| `LOAD` | Load the next monitor recording at its recorded offset |
| `LOAD 3000` | Load the next recording at a different offset |
| `LOAD [3000] @NAME` | Search forward for a labeled recording, optionally relocate |
| `?` or `H` | Help |

The 63-character input line supports Backspace and Enter. Longer lines
are rejected. Malformed
commands print `?`; invalid operands are rejected before a write.
The monitor clears the IPL screen when it starts. The screen editor
uses an 80-column, 25-row text console and shows 16 rows of 16 bytes
with hexadecimal and printable ASCII (20h–7Eh; other bytes appear as
a dot). On ROM8 the selected segment is included on every line.

| Key | Screen editor action |
| --- | --- |
| Arrow keys | Move one byte horizontally or 16 bytes vertically; cross page boundaries |
| Page Up / Page Down | Move backward / forward by 256 bytes, preserving the cursor index |
| Home | Select the first byte on the current page |
| Tab | Toggle HEX / ASCII editing |
| Two hex digits | Write one byte and advance in HEX mode |
| Printable character | Write its ASCII value and advance in ASCII mode |
| Esc | Return to the monitor prompt |

An explicit D address starts in HEX mode. The first hex digit is shown
but not written until the second digit is entered. Navigation, Tab or Esc
cancels a partial byte. Both representations are updated after a write
from the actual read-back value. Page changes reread memory; ordinary
cursor moves do not. Addresses wrap at the 16-bit boundary; ROM8 retains
the selected segment. Example: enter `E 2000 A5`, then `D 2000` to
verify the first byte, or edit directly and press Esc to return.
For execution, enter `E 2000 20`, `E 2001 FE` (6809), or
`E 2000 EB`, `E 2001 FE` (8088), then `G 2000` to run a self-loop.
Reset to return.

The ROM9 monitor reads the remainder of the ROM stream after the initial
512-byte IPL, using RAM 0400-13FF for code and 1400-15FF for workspace.
The ROM8 monitor executes directly from F000:0000 in ROM and uses
0000:1000-11FF for workspace. Both use a downward-growing stack initially
at 3F00, with interrupts disabled and keyboard input polled. ROM9
uses 16-bit logical CPU addresses; ROM8 wraps offsets within the selected
segment (and uses the normal 20-bit bus). ROM8 GO sets DS and ES to the
selected segment, SS remains zero. Direct edits/dumps do not protect the monitor or intercept I/O side
effects. Avoid writing its workspace, stack, vectors or device registers
unintentionally; edits to ROM are subject to hardware write protection.
Register editing and breakpoints are separate from the host debugger.

### Monitor cassette LOAD/SAVE (MON-3)

1. Select **File → Cassette (CMT) → Open or create tape...**.
   To append to an existing image, first select **Wind to end**.
   SAVE at any other position overwrites the tape there.
2. Enter `SAVE 2000 20FF` in the monitor. Both endpoints are included.
   The guest turns the motor off automatically when the operation finishes.
3. Select **Rewind** from the cassette menu.
4. Enter `LOAD` to restore the range at its saved offset, or
   `LOAD 3000` to relocate it. On 8088/V20, use `S segment` first
   to choose the destination segment. A recording stores the 16-bit
   offset, not the segment.
5. `CMT OK` reports the inclusive range. `CMT ERROR` reports a timeout,
   incorrect framing/format/checksum, unsafe range or unsuccessful write.
   Esc can cancel between blocks (and during initial sync).

Both commands work through FD00, FD02 and MC6840 timer 3, not host file
access or an emulator-specific trap. T77 and WAV are waveform containers
for the same serialized bytes, so guest commands are independent of
the selected container. SAVE cannot determine whether the host has
mounted a writable recording image; check the transport status before issuing it.
LOAD starts at the current tape position. Multiple SAVE commands make
sequential recordings; after rewinding, consecutive LOAD commands read
them in order. Optional labels (1–8 ASCII letters, digits, underscore or
hyphen, case insensitive) can be specified with `SAVE 2000 20FF @TEST`.
`LOAD @TEST` or `LOAD 3000 @TEST` searches forward from the current
position, skips verified nonmatching recordings without writing memory,
and loads the first match. Every named recording with a verified header
is reported as `Found NAME`, including skipped records and when loading
without a label filter. Reporting is deferred until the record has been
read (or a later error stops the tape). For skipped records the motor
keeps running while the trailer and next long leader pass; for the final
record the motor stops before reporting. This avoids assuming instant
mechanical stop/restart between header and data. The tape format and
leader lengths are unchanged. Unnamed M3 recordings have no label to
report. Rewind to search from the beginning; EOF or a corrupt recording
reports CMT ERROR. An unnamed LOAD reads the next
recording including labeled recordings. No BASIC file compatibility is implied.

Addresses are hexadecimal, the range must contain 1–65535 bytes and must not
wrap the 16-bit offset. ROM9 rejects access at FC00h and above for CMT
and rejects loads overlapping 0400–15FF or 3E00–3EFF. ROM8 rejects
loads crossing the 20-bit bus boundary or overlapping the workspace
and reserved stack (1000–11FF, 3E00–3EFF physical); possible aliases
in each 128-KiB RAM window are conservatively rejected. Use a populated,
writable RAM range and normal monitor memory mapping. The monitor checks
each block before writing it and reads back each byte; a failing block
checksum leaves that block unwritten, but previously verified blocks
remain loaded. Loading is not an all-or-nothing transaction.

The tape byte framing is a start bit 0, eight data bits LSB-first,
and two stop bits 1. Each bit is one FSK cycle: short (424 PTM ticks
per half-cycle) for 0 and long (848 ticks) for 1. Timing approximates
the FM-family 2400/1200 Hz modulation. The monitor-specific wire format
is shared between CPU versions:

| Field | Encoding |
| --- | --- |
| Initial leader | 512 logical 1 bits (unframed) |
| Signature | 01 3C 4D 33 (M3, unnamed) or 01 3C 4D 34 (M4, labeled) |
| Header | Start offset, length (two big-endian 16-bit values); M4 adds eight uppercase ASCII label bytes padded with spaces; then 8-bit additive sum over the entire header |
| Each data block | 32 logical 1 bits, then up to 128 framed bytes and their 8-bit additive sum |
| Trailer | 16 logical 1 bits |

Data block lengths are inferred from the remaining byte count. The last
block may contain fewer than 128 bytes. Initial synchronization waits
are bounded to about two seconds; subsequent edge waits and byte-start
searches are also bounded. The format is intended for monitor-to-monitor
exchange, not for loading F-BASIC's named files.

The integration tests boot the assembled monitors on all four CPU variants,
simulate display-mailbox acknowledgment, inject keyboard data through the
normal main-board keyboard latches, check full-page output, hexadecimal and ASCII edits, cursor movement,
partial-byte cancellation, page navigation and memory changes, and
exercise GO and reset. CMT tests cover T77/WAV round trips, relocation,
sequential records, labeled forward search, positional overwrite, nominal M3/M4 FSK stimuli, damaged blocks, empty media
and protected ranges. When the compatible display ROM is built, additional
tests run the actual sub CPU with deterministic scheduling and keyboard
delivery and check the actual text VRAM, with a short labeled SAVE/LOAD
round trip and continuous motor trace across a skipped record in each of
T77 and WAV. The exhaustive CMT matrix (including
negative and timeout cases) runs in the mailbox tests for every main CPU
variant, avoiding redundant execution of the display ROM during long tape
operations. Interactive rendering with standard ROMs and original hardware
still requires manual verification.
