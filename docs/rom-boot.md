# ROM boot (ROM-1A)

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
Native 8088 ROM boot (ROM8) and the compatible bootstrap are later work.

Tests use a synthetic image, not a copy of proprietary firmware.
```sh
cmake --build build
ctest --test-dir build -R 'rom_boot|machine_dipsw_config' --output-on-failure
```
