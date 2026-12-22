# FM-11 Emulator — Developer and technical guide

An emulator for the Fujitsu FM-11 series (EX and BS configurations).
The portable C++17 core supports MC6809/HD6309, Intel 8088/NEC V20
(including 8080 mode), optional Z80,
and an independent MC6809/HD6309 display subsystem.

## Features

- SDL2 frontend with OpenGL 3.3 rendering and software fallback, CRT
  menus, configuration editor, live floppy mounting and reset.
- Full-system headless operation using the same hardware and scheduler.
- 128 KiB to 1 MiB shared main RAM, in 128 KiB steps.
- Four 2D and four 2HD floppy drives, four MDC hard disks, DMA,
  fast or timed disk operation, and host image write-through.
- RS-232C via PTY or physical serial port, keyboard/PF input,
  ANK and two JIS Kanji font banks, graphics and beeper.
- Independent compatible main boot ROMs and display firmware;
  original ROM images can also be supplied by the user.
- Terminal debugger with registers, disassembly, memory dumps,
  breakpoints, watchpoints and logging.
- Independent real-time CPU pacing, 50 Hz display NMI, PTM, and
  event-driven idle optimizations.

User integration checks have covered Fujitsu OS-9 Level 2, FM-11
NitrOS-9 Level 1/2, CP/M-80, CP/M 3, CP/M-86 (including Japanese
CP/M-86), MS-DOS 2.11 and F-BASIC/F-BASIC86.
This is not a claim of complete hardware or stock firmware equivalence.
See the [subsystem inventory](../roms/compatible/SUBSYSTEM-STATUS.md)
for remaining command limitations.

## Build and test

See [Japanese build instructions](BUILD.md).

## Host GUI windows

Settings and file selection are non-modal transient windows when native
parent support is available. The file chooser follows its caller (main
window or Settings); closing Settings cancels its own open chooser.
Optional development packages on Debian/Ubuntu: `libx11-dev` for X11
(including XWayland), `libwayland-dev` for native Wayland (SDL 2.0.22+
and an exposed xdg_toplevel). No dependency is required for headless
operation. Unsupported backends retain independent windows.

## Host GUI fonts and localization

The SDL menus, settings window and file chooser use the system's
Fontconfig sans-serif font (English Latin glyphs), retaining the
previous nominal font sizes. If Fontconfig or a suitable font is
unavailable, Dear ImGui's built-in font is used. No host font files
are bundled. Guest ANK/Kanji ROMs are independent.

Optional build dependencies on Debian/Ubuntu: `gettext` and
`libfontconfig1-dev`. CMake options `FM11_GUI_GETTEXT` and
`FM11_GUI_FONTCONFIG` default to ON when the settings GUI is built.
Missing dependencies do not prevent an English GUI build.
The gettext domain is fm11emu, with catalogs in build/locale or
the installed share/locale tree.
Japanese messages are selected automatically by LC_MESSAGES (gettext
also honors LANGUAGE). English msgids are the fallback. A suitable
Japanese system font must cover the catalog; otherwise the GUI starts
in English rather than displaying missing glyphs.
Headless operation does not initialize the GUI localization or fonts.

Use **Settings > Font** to select English and Japanese font
families/styles independently, with sizes from 12 to 32 pixels.
The Japanese glyphs are merged into the English face; ASCII uses the
English font. Apply updates all GUI contexts without resetting the guest.
Save applies and persists the selection, updating only the font keys
in the explicit --config file or the user XDG configuration (never
/etc/fm11emu.conf implicitly). Close discards unapplied edits.
No guest ANK/Kanji ROM or host font files are modified.
The initial Japanese catalog covers the emulator-owned menus, settings,
font dialog, help and file chooser titles. ImGuiFileDialog internal
controls, diagnostic messages and guest output remain untranslated.
The UI language is selected at startup; restart after changing locale
or installing a missing Japanese font. A font change that would lose
coverage of the active catalog is rejected.

To test:

```sh
LANG=ja_JP.UTF-8 LC_ALL=ja_JP.UTF-8 LANGUAGE=ja ./build/fm11-sdl
LC_ALL=C LANGUAGE= ./build/fm11-sdl
```

Install a Japanese locale and a system Japanese font if needed.
Edit `po/ja.po` to refine the translations; rebuild to regenerate
`build/locale/ja/LC_MESSAGES/fm11emu.mo`.

```ini
[frontend]
font_family = auto
font_style = auto
font_size = 19
ja_font_family = auto
ja_font_style = auto
ja_font_size = 19
```

Missing saved fonts fall back to automatic selection; missing Japanese
coverage leaves the Latin GUI usable. Invalid font sizes use 19px.

## ROM images

### Compatible firmware

The independent ROM sources are in [roms/compatible](../roms/compatible).
When their assemblers are available, the normal build generates:

| File in build/roms/compatible | Size | Purpose |
|---|---:|---|
| boot6809.bin | 4 KiB | 6809/6309 main boot ROM |
| boot8088.bin | 4 KiB | 8088/V20 main boot ROM |
| display6809.bin | 20 KiB | MC6809 display firmware |
| display6309.bin | 20 KiB | Native HD6309 display firmware |

Individual targets: `fm11-compatible-boot6809`,
`fm11-compatible-boot8088`, `fm11-compatible-display`.

The compatible boot ROMs search enabled devices in HDD, 2HD, 2D order.
They are not complete replacements for all original firmware services.
The 6809 ROM provides the legacy floppy entry points needed by supported
software. Successful floppy IPL handoff and read services leave HD6844
channels 0/1 enabled with zero counts, FD54=03h, FD55=00h and FD56=08h.
The 8088 firmware uses a 64 KiB 8237 count for floppy reads and masks
the selected channel on return. See [8088 boot firmware](../roms/compatible/BOOT8088.md)
and [display firmware](../roms/compatible/DISPLAY.md).

Generate compatible ANK and Kanji font images separately using
[the font-generation instructions](../roms/compatible/FONTS.md).
Retain the input fonts' copyright and license notices when distributing
generated images. No proprietary Fujitsu ROM is embedded in these sources.

### Original firmware

Use ROM images obtained from your own machine or other authorized source.
Specify the paths of the raw binary images explicitly in the configuration.
For local development, `external/roms/` is an optional directory excluded
from Git; it is not a runtime default. Omitted ROM settings use `builtin`.

| File | Size |
|---|---:|
| boot6809.bin | 4096 bytes |
| boot8088.bin | 4096 bytes |
| display6809.bin | 20480 bytes |
| ank.bin | 4096 bytes |
| kanji.bin | 131072 bytes |
| kanji2.bin (optional) | 131072 bytes |

Select the native display6309 firmware only with an HD6309 display CPU.
Original 6809 ROMs may run on the HD6309 in compatibility mode.

## Configuration and startup

Copy the example corresponding to your hardware:
[FM-11 EX](../config/fm11emu.conf.example) or
[FM-11 BS](../config/fm11bs.conf.example). Edit the ROM and disk paths
and the CPU selections.

```sh
cp config/fm11emu.conf.example fm11emu.conf
# Edit fm11emu.conf before starting:
./build/fm11-sdl --config fm11emu.conf
```

Without an explicit file, the emulator looks for the user configuration
(`$XDG_CONFIG_HOME/fm11emu/fm11emu.conf` when XDG_CONFIG_HOME is an
absolute path, otherwise `~/.config/fm11emu/fm11emu.conf`), then
`/etc/fm11emu.conf`, then built-in defaults.
An invalid explicitly selected file is an error.

Main settings:

| Section | Important settings |
|---|---|
| DIPSW | main_cpu = 6809 or 8088; boot_drive = 0..3; boot device enables 2D_FDD, 2HD_FDD, HDD |
| memory | ram_kib = 128..1024 in steps of 128 |
| main_6809 | installed, cpu = 6809 or 6309, clock_hz, rom |
| main_8088 | installed, cpu = 8088 or v20, clock_hz, rom |
| optional_cpu | type = none or z80, clock_hz |
| main_cpu | speed |
| display_cpu | cpu = 6809 or 6309, clock_hz, rom, ank_rom, kanji_rom, kanji2_rom, speed, speed_limit, idle |
| display | height = 200 or 400; aspect = crt or native; scale = 0.5..8 |
| serial | serial0 = pty, none or device path; flow_control; timing |
| floppy | timing = fast or timed; hardware_control = true (default) or false |
| floppy_2d / floppy_2hd | drive0 through drive3 |
| hdd | drive0 through drive3 (image aliases drive0); timing = fast or timed |

The DIP-selected main card and optional Z80 selection are independent;
FD05 selects the optional CPU relative to the selected main card.
The display CPU is always a separate subsystem.

Temporary ROM overrides: `--main-rom FILE` targets the selected main
CPU; `--6809-rom` and `--8088-rom` target specific cards.
`--rom` selects the display ROM; `--ank-rom`, `--kanji-rom` and
`--kanji2-rom` select fonts. These options do not by themselves
change installed card types. Run `./build/fm11-sdl --help` for CLI options.

## CPU speed and idle settings

The current defaults are:

```ini
[main_cpu]
speed = 0

[display_cpu]
speed = auto
speed_limit = auto
idle = auto
```

Numeric speed values are multipliers 0..20. Zero means unlimited;
1 targets the configured physical clock. Display speed auto inherits
the main multiplier. Display speed_limit auto and 0 both mean no
additional ceiling; an explicit 1..20 limits finite and unlimited
requests. There is no ROM-specific automatic ceiling.
These are pacing targets, not guaranteed measured guest clock rates.

| idle | Compatible display ROM | Original/unknown display ROM |
|---|---|---|
| off | No emulator-specific idle suspension | No emulator-specific idle suspension |
| auto (default) | Explicit firmware ACK-polling hint | No speculative suspension |

AFE0 READY waiting is part of the common emulation path and remains active
in both modes, including `off`. The compatible firmware's idle hint
now applies only to outstanding asynchronous FD04 ACK polling, because ACK
is not a sub-CPU interrupt. To isolate READY waiting from optional host-side
idle optimizations, run `./build/fm11-sdl --display-idle off` with the usual
ROM and disk configuration. Compare command-idle and asynchronous console
behavior separately; do not infer ACK-wait load from command-idle load.


Architectural HALT/SYNC/CWAI remain functional in every mode.
The former heuristic mode has been removed. Existing idle = heuristic
settings are read as auto and are saved as auto.

```sh
# Default unlimited CPU execution, compatible ROM idle optimization:
./build/fm11-sdl --config fm11emu.conf

# Physical-clock CPU pacing:
./build/fm11-sdl --config fm11emu.conf --speed 1 --display-speed auto --display-speed-limit auto

# Inspect speed targets:
./build/fm11-sdl --config fm11emu.conf --cpu-speed
```

PTM, display NMI and host-time events are not multiplied by CPU speed.
Disk timing has its own settings. Deterministic diagnostic execution
uses configured physical clocks.

With READY waiting and idle optimization off, NitrOS-9 Level 2 command-idle
CPU load was about 2.9% (compatible ROM) and 2.8% (original ROM), including
about 0.4% for the sub CPU in both cases. These are user measurements,
not performance guarantees. See [historical scheduler measurements](realtime-scheduler.md).

## Disk images

Configure image paths in the INI file or mount floppy images using
the File menu. Up to four drives per floppy controller and four MDC HDDs
are supported. Boot-enable DIP switches are separate from mounting.
Set [DIPSW] boot_drive to the physical unit (0..3) on every enabled
boot medium. The compatible ROM searches HDD, 2HD, then 2D without
renumbering units. The guest OS must support the selected unit.

```ini
[floppy_2d]
drive0 = /path/to/system.d88

[floppy_2hd]
drive0 = /path/to/data.d88

[hdd]
drive0 = /path/to/hdd.raw
# drive1 = /path/to/second-hdd.img
```

2D supports raw 320 KiB and D88. Native 2HD supports
77 x 2 x 26 x 256 raw, packed mixed 128/256-byte-sector raw and D88 images;
the legacy 77 x 2 x 8 x 1024 raw format is also supported.
MDC HDD uses raw 256-byte records and supported drive geometries.
The default disk timing is fast; timed mode models controller
deadlines and mechanical delays. Fast mode also provides FDC completion
notifications. In the real-time runtime, timed disks use host elapsed
time independently of CPU pacing; deterministic execution uses guest
cycles or explicit virtual time. The image format is detected
from the file, not merely its extension.

A temporary floppy override selects one drive per invocation:

```sh
./build/fm11-sdl --config fm11emu.conf --floppy-2d /path/to/system.d88
./build/fm11-sdl --config fm11emu.conf --floppy-2hd /path/to/data.d88 --floppy-drive 1
```

Successful writes are persisted to the host image, including supported
WRITE TRACK formatting. Keep backups, and do not mount the same writable
image in multiple drives or emulator instances.
See [FDD](stage2-disk.md), [FDD interface](fdd-interface.md) and
[HDD](stage2-mdc.md).

## GUI, headless operation and debugger

Use the CRT File / View / Settings / Help menus. Ctrl+Shift+F10 opens settings,
Ctrl+Shift+F2 pauses/resumes, and Ctrl+Shift+F12 quits. The Settings editor's Apply
stages configuration for the next Reset and closes the editor.
Unapplied edits are discarded on closing; live floppy mounting
takes effect immediately. The Reset command applies staged settings.
The renderer defaults to auto (OpenGL 3.3 with software fallback);
`--renderer gl` requires OpenGL and `--renderer software`
selects the software renderer. `--scanlines` enables dark CRT rows.
The `[display] aspect = crt` default uses a 10:7 viewport; `native`
uses 8:5 presentation (pixel-perfect at integer scales). Both OpenGL and SDL renderers
support these modes. Select the aspect in Display settings;
Apply and Reset activate it and Save persists it.
View selects x1, x2, x3 or a custom scale (0.5..8, limited by the monitor).
Changes apply immediately and save only `[display] scale` to the config.
The default is x1. The main window is not freely resizable; its size
is the scaled guest image plus the menu and one-pixel outline.
`--aspect W:H` overrides the viewport ratio for the current run without
changing saved settings. Positive decimal components are accepted, with
ratios from 1:4 to 4:1. `--aspect-4-3` is an alias for `--aspect 4:3`.
The override requires GUI mode and works with either renderer.

Full-system headless mode uses the same runtime without initializing SDL:

```sh
./build/fm11-sdl --no-gui --config fm11emu.conf
./build/fm11-sdl --no-gui --monitor --config fm11emu.conf
```

The guest serial terminal is separate from debugger stdin.
With `serial0 = pty`, the emulator reports the PTY endpoint.
Ctrl+C or SIGTERM exits headless mode cleanly; `--run-for-ms N`
provides a finite headless test run.

Use `--monitor` in GUI or headless mode. For boot debugging, repeat
`--breakpoint ADDR` to register hexadecimal instruction addresses on the
initially selected CPU before any guest worker starts. This implies
`--monitor`. For example:

```sh
./build/fm11-sdl --config fm11emu.conf --breakpoint EE4A --breakpoint EE5A
```

The addresses are ordinary monitor breakpoints (list with `bl`, clear
with `bc`, resume with `cont`). They are startup options, not persistent
configuration.

Example commands:
`help`, `info cpus`, `cpu sub`, `stop`, `regs`, `dis`,
`x C900 32`, `setm EE5E 12 12`, `setmp 32E5E 26 F4`, `step`, `b C901`, `cont`,
`log start debug.log`, `log stop`.
See the [monitor manual](stage3-monitor.md), including external
MAME unidasm setup and CPU-specific watchpoints.

For developer-only host-thread load measurements on Linux:

```sh
python3 tools/thread-load.py "$(pgrep -n -x fm11-sdl)" --interval 5 --count 3
```

Disable diagnostics while comparing load. Keep OS, ROM, renderer,
disk mode, serial setup and speed settings identical between runs.

## Technical documentation

- [Real-time scheduling, idle optimization and RT-6D results](realtime-scheduler.md)
- [CPU timing](stage1-timing.md) and [8088 timing audit](stage1-8088-timing-audit.md)
- [8088 hardware-reference tests](8088-singlestep.md), [V20 tests](v20-singlestep.md)
- [Shared main RAM](shared-main-ram.md), [DIP switches](stage2-dipsw.md)
- [8251A](stage2-usart8251.md), [serial backend](stage2-serial-backend.md)
- [FDD](stage2-disk.md), [FDD interface](fdd-interface.md), [MDC](stage2-mdc.md), [beeper](stage2-beeper.md), [Kanji ROM](stage2-kanji.md)
- [Compatible display firmware](../roms/compatible/DISPLAY.md), [command inventory](../roms/compatible/SUBSYSTEM-STATUS.md), [console ABI](../roms/compatible/CONSOLE-COMMANDS.md)
- [Compatible font generation](../roms/compatible/FONTS.md)

Older development-stage notes in these documents are historical; the
current sections and source/configuration take precedence.

## Related projects

- [FM-11 NitrOS-9](https://github.com/sueyasu/fm11-nitros9)
- [FM-11 CP/M-80](https://github.com/sueyasu/fm11-cpm80)
- [FM-11 CP/M-86](https://github.com/sueyasu/fm11-cpm86)
- [FM-11 CP/M 3](https://github.com/sueyasu/fm11-cpm3)
- [FM-11 MS-DOS 2.11](https://github.com/sueyasu/fm11-msdos2)

## License

See [LICENSE](../LICENSE) for the repository license. External ROM images
and font inputs have their own rights and distribution conditions.

Memory patch commands `setm HEXADDR BYTE ...` and `setmp PHYSADDR BYTE ...`
stop execution and leave it paused. Addresses and byte values are hexadecimal.
`setm` uses the selected CPU's current mapping (including MMR and ROM protection);
`setmp` addresses main physical RAM directly. Both report actual readback.
Memory-mapped I/O writes through setm are not supported.
