# Parallel printer (PRN-1)

The built-in main-board printer port writes an unmodified byte stream to a
host file. Printer escapes, CR/LF, NUL and arbitrary binary bytes are preserved.

In Settings → Printer, enter a path (including a new filename) and Apply,
then Reset. Alternatively configure:

```ini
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
does not interpret any printer command set. Printer-job management and
rendering (including PDF) are future work.
