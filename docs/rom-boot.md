# ROM boot (ROM-1A / ROM-1B)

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

Select an original 6809 motherboard boot ROM. The bundled compatible
boot ROM does not yet implement ROM boot. Eject all 2D disks before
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
The compatible bootstrap is later work.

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
rom = /path/to/standard-boot8088.bin
option_rom = /path/to/option.bin

[DIPSW]
main_cpu = 8088
rom_boot = true
2D_FDD = false
2HD_FDD = false
HDD = false
```

An empty option_rom restores RAM (J1 open). Installation is independent
of the ROM boot DIP; image changes take effect on Apply/Reset. The
bundled compatible 8088 bootstrap still does not boot from ROM.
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
