# Parallel printer (RAW capture)

The built-in main-board printer port writes an unmodified byte stream to a
host file. Printer escapes, CR/LF, NUL and arbitrary binary bytes are preserved.

Enable Printer in Settings → Hardware, Apply, then Reset (disabled by default).
Use File → Printer to change the live destination without a guest reset:
- **Create new RAW file** creates a new file exclusively. An existing path
  is rejected; no file is truncated.
- **Open RAW file for append** appends to an existing file or creates it
  if absent.
- **Disconnect printer** closes the current capture.

The menu shows the actual running output path, connection/error state and
byte count (file length at attachment plus successfully written bytes).
The guest's data latch, STROBE level and pending interrupt survive a live
exchange; a subsequent falling edge writes to the new file. If opening
fails, the previous capture remains active. The selected path also updates
the Settings editor and next-reset configuration; use Save user configuration
to persist it across application restarts. The creation mode is a one-time
operation, not a persistent setting.

The output path is selected exclusively through File → Printer in the GUI.
Save user configuration to reuse the live destination on startup.
Alternatively configure:

```ini
[hardware]
printer = true

[printer]
output = /home/user/printer.raw
```

An empty path disconnects the printer. Existing files are appended, including
across resets and restarts. To start a new capture, select a new file; the
emulator never truncates an existing file. Use a dedicated output file, not
a disk image, ROM or other input file. Only regular files are accepted; a final
symbolic link is rejected. File writes are immediate (host filesystem cache
still applies). A write failure logs an error, stops accepting bytes and
reports the port as unavailable until reattached.

## Guest I/O

The initial functional model follows the observable built-in port behavior
of the earlier FM-11 emulator:

| Address | Access | Function |
| --- | --- | --- |
| FD01 | Write | Printer data latch (read remains keyboard data) |
| FD00 | Write | Bit 6: falling edge captures one byte; CMT bits 0–1 remain independent |
| FD02 | Read | Bits 1–2 set when the RAW sink is ready, cleared when unavailable; bit 7 remains CMT input |
| FD02 | Write | Bit 0: printer interrupt enable |
| FD03 | Read | Bit 1: masked printer completion interrupt |
| FD23 | Write | Bit 0: clear printer interrupt latch (read remains boot DIP) |

A successful write latches completion even when interrupts are masked.
The 8088/V20 adapter routes the interrupt to PIC IRQ7. The printer is common
to all CPU cards. System reset clears the data, strobe and interrupt latches
without truncating or disconnecting the output.

This is an immediate-accept model; precise electrical BUSY/ACK levels,
pulse lengths, mechanical timing, paper/error lines and optional expansion
printer ports have not been verified against real FM-11 hardware. The sink
does not interpret any printer command set. Rendering (including PDF) is future work.
