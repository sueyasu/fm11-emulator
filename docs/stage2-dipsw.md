# DIP switch configuration

The FM-11 AD2+ manual worksheet defines three banks: BootLoader (8
switches), Communication (8), and System Select (4). Only meaningful,
configurable settings are exposed in `[DIPSW]`; reserved positions
(BootLoader SW3, Communication SW1, System Select SW3) are omitted.
The System Select SW4 printer switch is specified as **always o** in the
manual, so it is not exposed as a variable setting.

| Bank | Switches | Configuration |
| --- | --- | --- |
| BootLoader | SW1-2 | `boot_drive = 0..3` |
| BootLoader | SW4 | `rom_boot = true|false` |
| BootLoader | SW5 | `bubble = true|false` |
| BootLoader | SW6,7,8 | existing `2D_FDD`, `2HD_FDD`, `HDD` |
| Communication | SW2 | `serial_cd = ignore|cd_dsr` |
| Communication | SW3 | `serial_mode = async|sync` |
| Communication | SW4-8 | `serial_baud_sw4_8 = 0..31` (decimal) |
| System Select | SW1 | `display_lines = 200|400` |
| System Select | SW2 | existing `main_cpu = 6809|8088` |

Example:
```ini
[DIPSW]
boot_drive = 0
bubble = false
rom_boot = false
2D_FDD = true
2HD_FDD = false
HDD = false
serial_cd = ignore
serial_mode = async
serial_baud_sw4_8 = 2   # 00010 (SW4..SW8, oooxo): 4800 baud at x16
display_lines = 400
main_cpu = 6809
```

The numerical baud switch value corresponds to the **five switch
positions**, with SW4 the most significant bit and SW8 the least
significant bit. `x=1`, `o=0`; for example `4 = 00100 = ooxoo`.
All 32 values are accepted, including patterns for which the manual
does not specify a baud rate. This is a switch configuration, not a
baud-rate number.

**Stage 2-C (in progress):** Communication SW2 now gates USART RxRDY and
receive IRQ when `serial_cd=cd_dsr`, using both CD and DSR inputs.
`ignore` preserves existing behavior. The policy persists through 8251
reset and works with immediate/clocked PTY transport. Physical serial ports
read TIOCMGET, and reject `cd_dsr` when modem inputs are unavailable.
SW3 synchronous mode is rejected for physical POSIX termios ports; the
existing virtual USART sync register setup remains available. SW4-8
continue to provide defined baud rates to clocked PTY and physical
serial ports. Synchronous line timing/clock selection remains to do.

`boot_drive` sets FD23 bits 0-1 to the active-low drive number (3, 2, 1, 0
for units 0, 1, 2, 3). Both compatible boot ROMs select the requested
physical HDD, 2HD or 2D drive, preserving the HDD -> 2HD -> 2D -> ROM priority.
The same unit number applies to each enabled disk medium; ROM boot
is independent of the selected unit. An unsuccessful
HDD attempt falls back to the selected floppy unit, not another HDD.
The 6809 disk IPL receives the medium bits ORed with the unit in FFEAh;
the 8088 disk IPL receives BL=medium, BH=unit and the unit in 0F85h.
No drive remapping is performed; an OS IPL must itself support the selected drive.
`rom_boot` clears FD23 bit 3 (active low); see [ROM boot](rom-boot.md). The compatible boot ROMs try it after enabled disk media.
The remaining unrelated DIP keys do not yet affect FD23, 200/400-line
hardware mode, or printer.
Previously supported keys keep their current behavior, including
`[display].height` as the SDL viewport setting. Legacy `[main]` and
`[boot]` aliases remain supported. Removed reserved/fixed-switch keys
from the preceding Stage 2-A draft are rejected as unknown settings.

```sh
cmake --build build
ctest --test-dir build -R 'machine_config|machine_dipsw_config' --output-on-failure
```

## Stage 2-C: serial clock and 8251 divider

The reference FM-11 switch table specifies 8251 **x64** and **x16**
divisor columns, not separate asynchronous and synchronous baud rates.
The DIP switches select the external clock, and the guest's 8251 mode
word selects its divisor. SERIAL-0 corrects the previous fourfold
underestimate of the clock.

| SW4..8 (decimal) | External clock (Hz) | x64 (baud) | x16 (baud) |
| ---: | ---: | ---: | ---: |
| 8 | 4800 | 75 | 300 |
| 9 | 9600 | 150 | 600 |
| 0 | 19200 | 300 | 1200 |
| 1 | 38400 | 600 | 2400 |
| 2 | 76800 | 1200 | 4800 |
| 3 | 153600 | 2400 | 9600 |
| 4 | 307200 | 4800 | 19200 |
| 5 | 614400 | 9600 | — |

The external clock is also consistent with the original emulator's
calculation in NamedPipe.cpp:
`19200 * 2^(SW4..8 & 7) / 4^((SW4..8 >> 3) & 3)`.
The dash is an undocumented combination: the model derives 38400 baud
at x16, but this is not a claim of actual FM-11 operation at that speed.
The Settings DIP menu shows each supported switch value with its x16
rate (for example, `3 (9600bps)` or `4 (19200bps)`), sorted by rate.
The derived x16 combination is marked as such. Other raw settings
remain selectable, marked unsupported for async line timing.
Apply and Reset still use the selected raw SW4..8 value.

The corrected clock applies to virtual `serial.timing=clocked`
and the physical port's termios speed and guest transmit pacing. An internal USART reset and new
mode word can change line speed without changing the DIP switches.
For existing x16 physical or clocked configurations, use SW4..8=2
instead of 4 for 4800 baud, or 3 instead of 5 for 9600 baud.
Immediate PTY transport remains byte-complete, independent of line rate.

The eight asynchronous switch settings above remain the supported set.
The reference table's x1-only settings (24–29), external ST2 clock (31),
and synchronous bitstream generation are outside SERIAL-0.
For the eight supported settings, the virtual USART can still derive
an x1 rate from the external clock. Physical ports reject rates that
cannot be represented by the existing termios implementation; synchronous
line modes are not supported.
