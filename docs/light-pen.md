# Light pen: display hardware layer (LP-1B)

This stage models the display-subsystem hardware, not a console-command
shortcut. No ROM modification or SDL mouse binding is included yet.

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

Host input updates the device under the display bus lock, waking the
display worker. The normal sub-CPU FIRQ path handles delivery, including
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
main-side pen event. LP-1C will implement the compatible subsystem-ROM
command and event; LP-1D will connect SDL mouse input.
