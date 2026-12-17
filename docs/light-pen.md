# Light pen: display hardware, firmware and SDL input (LP-1B/LP-1C/LP-1D)

The display-subsystem hardware, independent compatible firmware and SDL
mouse input are implemented.

## Interface

| Sub-CPU register | Read behavior |
|---|---|
| AFE4h bit 7 | Light-pen FIRQ source. Reading AFE4h acknowledges all pending sources, including keyboard bit 0. |
| AFE6h bit 0 | Pen contact, active high. |
| AFE6h bit 1 | Low bit of the captured character-cell address. |
| AFEEh / AFEFh, CRTC R16/R17 | Captured 14-bit CRTC memory address (high/low); read-only. |

AFE6h writes still retain the existing video control flags; reads combine
the independently sampled pen bits with the existing video status.
Acknowledging a FIRQ or reading the CRTC latch does not release contact
or erase coordinates. Reset clears the pen state and pending FIRQ.

The host entry point is `Machine::setDisplayLightPen(pressed, column, row)`.
Coordinates are zero-based visible character cells, not pixel coordinates.
The visible grid is R1 * 2 columns by R6 rows. The latched CRTC start
address is updated on R13 writes, as for the existing text renderer.
The pen captures:

    MA = (active_start + row * R1 + column / 2) & 3FFFh
    extra_bit = column & 1

The standard ROM combines these bits into the 11-bit text-cell address
and converts it to console coordinates. A press or a change of captured
cell while pressed sets the FIRQ bit; identical stationary input does
not repeatedly raise FIRQ. Release or an out-of-grid input clears contact
but retains the address. These input timing policies are an approximation
for host-pointer use: exact beam timing, brightness-dependent detection,
electrical switch behavior and retrigger timing are not verified against
physical FM-11 hardware.

The raw device API is kept for diagnostics; SDL uses
`Machine::setDisplayPointerLightPen()` for an optical target.
F-BASIC V5.0 L1 initializes RAM at FC0C/FC0D to 8/9 and subtracts
those character-cell counts for 40/80-column modes, wrapping X
and decrementing Y on underflow. Both ROMs yielded the same
uncompensated coordinates in the interactive test. The pointer
path therefore models a delayed capture of 8/9 cells, advancing
the row and wrapping within the visible raster before forming the
normal CRTC latch. Other widths retain the uncalibrated mapping.
This is an inferred compatibility model, not a measured physical
delay or a guest-specific memory patch. The raw API still accepts
the actual visible latch target, with no delay added.

Host input updates the device under the display bus lock, waking the
display worker only when contact or the captured address changes. The normal sub-CPU FIRQ path handles delivery, including
when the main CPU type is changed.

## Verification

The standard subsystem ROM's command 13h reads AFE6h bit 0 and returns
FFh in mailbox +3 on contact, with zero-based column/row in +4/+5.
It combines CRTC R16/R17 with AFE6h bit 1. With no contact it returns
zero and retains +4/+5. Its FIRQ handler tests AFE4h bit 7; console flag
11 enables main-side SUB EVENT 04h with column and row as the payload.

The self-contained `display_lightpen` test checks register behavior,
40/80-column addressing, wrap and scrolling origin, keyboard coexistence,
read-only latches, reset, and FIRQ delivery in both CPU configurations
with deterministic and threaded scheduling. No proprietary ROM is
distributed or required. For an additional optional check of the
standard ROM (tested with the supplied 20 KiB image):

    ./build/display_lightpen /path/to/display6809_std.bin

This also exercises command 13h in 80x25 and 40x20 modes and the
main-side pen event.

## Compatible subsystem ROM (LP-1C)

Both compatible ROM builds support command 13h and console flag 11
with the same mailbox and SUB EVENT 04h interfaces. The FIRQ handler
handles keyboard and light-pen bits from a single read-clear status
sample. It captures a screen-relative cell using the 11-bit wrapped
address, CRTC origin and displayed width, restoring the CRTC index on
return. The compatible code uses the emulator's CRTC index and origin
register readback; physical hardware portability has not been tested.

A pending pen event is delivered through the existing event/ACK service,
including during a blocking keyboard read. While an event is outstanding,
the latest pending capture replaces any earlier pending capture; the
published event is not overwritten before acknowledgement. Disabling
flag 11 drops pending pen events without disabling command 13h. This
coalescing policy is an emulator-firmware choice, not a claim about
physical hardware timing.

The two new CTest cases (`display_lightpen6809` and
`display_lightpen6309`) verify both builds against the emulated hardware,
including scrolled text address wrap, keyboard/pen FIRQ coexistence,
event acknowledgement, pending-event coalescing, disabled events,
blocking keyboard reads and CRTC selector preservation.

## SDL mouse input (LP-1D)

In Settings → Hardware, enable Light pen and Apply → Reset
(or set `[hardware] light_pen = true` in the INI). Default is disabled.
A disabled pen does not receive mouse events. The guest ROM command
interface remains present and reports no contact. CMT and printer
have independent enable switches, both defaulting to enabled for
existing configuration compatibility; when disabled, their saved
paths are retained but not opened, and their File menu entries are
disabled until enabled and reset.

In the running emulator, press the left mouse button inside the guest
screen to make contact. Drag with the button held to change position;
release it to end contact. Hovering and other mouse buttons do not
generate pen events. Leaving the screen (including its outline), losing
focus, resizing, pausing, resetting or opening menus/settings/file
dialogs releases contact. After cancellation a new press is required;
dragging in from outside never activates the pen. No
main-CPU-specific input path is needed. Both standard and compatible
display ROMs use the same emulated hardware.

The SDL window coordinates are translated to drawable pixels using
the actual renderer output size. The menu inset and 1-pixel outline
are excluded using the same geometry as the OpenGL and software
renderers. The active CRTC grid, not the host window size or an
assumed 80-column mode, determines the resulting cell. The 200- and
400-line graphics modes share a 640x400 logical text raster.

The headless `frontend_lightpen` test exercises multiple scales and
aspects, HiDPI mapping, 40/80-column and 20/25-row grids, edges,
gesture cancellation and actual device delivery. Interactive SDL
operation should additionally be checked locally with both renderers
and a guest program that uses the pen. The model still represents
character-cell precision rather than pixel-level optical detection.

Mouse input is SDL-event-driven, not continuously sampled. Stationary
cell movement does not wake the sub-CPU repeatedly. A guest BASIC
`GOTO` loop (including an INKEY$ polling loop) itself keeps the main CPU
busy, independent of whether pen input is enabled. Use per-thread
load to distinguish main-CPU execution from sub-CPU or SDL input load.

For the F-BASIC V5.0 L1 interactive test in 80x25 text / 640x400
graphics mode, keep the existing working PEN event handler and change
its PSET coordinates to `X*8+4` and `Y*16+8` (cell centre). Do not
add the previous horizontal calibration offset. Check all four edges,
including the last row, with each ROM. Pause/Break is mapped to the
guest BREAK event so the running BASIC test can be interrupted.
