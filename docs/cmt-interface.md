# Cassette interface: CMT-1 investigation

Status: CMT-1 through CMT-4 implemented. CMT-3 adds live UI/media
controls and CMT/PTM3 clock synchronization, CMT-4 adds WAV interchange.
The original F-BASIC V4.0 byte-level transmit/receive routines pass the
optional local probe. MON-3 adds native guest machine-monitor LOAD/SAVE
with a common checksummed format for both CPU families; see
[monitor cassette LOAD/SAVE](rom-boot.md#monitor-cassette-loadsave-mon-3).
Real-hardware exchange remains unverified.

## Evidence from FM-11 software

The supplied F-BASIC V4.0 disk image (SHA-256
`e98cc6ba8dc6403820b0b91600e7d5c262ead0b68ab9b733ba75d9fc505f8c77`)
contains actual cassette routines. This is not an inference from FM-7
alone. To reproduce the static inspection, extract each D88 track in
ascending sector-ID order, using each sector's stored data length (the
first track has 128-byte sectors; subsequent tracks have 256-byte
sectors). The sector array in the image is interleaved, so blindly
concatenating stored records gives incorrect code. For the contiguous
cassette routine region, CPU address EFxx–F9xx corresponds to sorted
payload offset address minus 4F00h. This is an analysis mapping for this
specific image, not a general D88 loading rule. No BASIC data or code
is included in this repository.

| Port | Direction | CMT meaning | Other function to preserve |
| --- | --- | --- | --- |
| FD00 | read | none | keyboard high byte |
| FD00 | write | bit 0 output signal, bit 1 motor (1 = on) | printer control and other latch bits |
| FD01 | read | none | keyboard low byte and acknowledgment |
| FD01 | write | none | printer data (future work) |
| FD02 | read | bit 7 input signal (1 = high) | remaining status bits, including printer |
| FD02 | write | none | existing IRQ mask / keyboard routing |
| FD38/39 | write | MC6840 timer 3 control via CR2 bit 0 | other timers |
| FD39 | read | timer 3 expiration at bit 2 | other timer status |
| FD3E/3F | read/write | timer 3 counter/latch | existing PTM semantics |

Observed code in the V4.0 image, with execution addresses:
* EFD9: motor control. Writes 02h or 00h to FD00.
* EFE6: block write. Emits sync bytes 01h, 3Ch, type, length,
  payload and additive checksum. The checksum accumulates type,
  length and payload modulo 256 rather than the sync bytes.
* F083–F096: selects timer 3, internal clock, sets its latch from
  FF3A. F95A initializes FF3A to 01A8h (424) and FF3C to 3DE0h.
* F097: byte serialization; eight bits LSB first, start bit 0,
  two stop bits 1. F0B0/F0C3 select long/short waveform intervals;
  F0BA waits on FD39 bit 2 and F0C9/F0CC drive FD00 with motor on.
* F0D1: block input, sync search, type/length/data and checksum.
  F14A polls FD02 bit 7 until it changes, then samples/reloads timer
  3 using FD3E/3F. F169/F17F reconstruct a byte and classify short
  versus long pulses by timer count. Initial count 4000h; comparison
  at FF3C = 3DE0h gives a threshold difference of 0220h (544 ticks).

Nominal FM-family modulation is one cycle of 2400 Hz for logical 0 and
one cycle of 1200 Hz for logical 1 (variable-duration bits, not a fixed
1200-baud UART). At the currently modeled FM-11 PTM internal clock
1.94 MHz, the 424-tick short interval is about 218.56 us; the doubled
interval is about 437.11 us. The 544-tick threshold is about 280.41 us.
These are calculated timer intervals, not measurements of the original
analog circuit. Instruction overhead and the phase of timer reads
matter. Do not force recorded intervals to ideal FSK values.

The reference FM-11 Windows emulator archive fm11_x64_v128 also
contains cassette waveform input/output in Fm11/MainCpu.cpp,
GetIoByte/SetIoByte, plus WAV handling. Its FD00 motor/output and FD02
input interpretation agrees with the BASIC routines. It also shares
these addresses with printer control. That code is reference evidence
only; do not copy it into this MIT implementation. FM-7 sources are
comparative evidence, not proof of all FM-11 electrical details.

No dedicated cassette IRQ, DMA or UART is needed for the observed
F-BASIC software. The existing MC6840 is sufficient for its polling
algorithm if the tape and timer progress consistently. A ROM monitor
can use the same low-level interface for its own LOAD/SAVE commands.

## T77 media format

Use the conventional XM7 T77 pulse representation instead of a private
byte stream. It preserves nonstandard blocks and pulse timing, unlike
a decoded BASIC file. Cross-checks used XM7/SDL's tape device, the
author's companion conversion tools, and MAME's FM-7 importer.

* First 16 bytes: ASCII `XM7 TAPE IMAGE 0`.
* Each subsequent record: a big-endian 16-bit word. Bit 15 represents
  signal level (1 high); bits 14:0 represent duration in approximately
  9 microsecond units. Use 9 us as the native T77 unit, consistent with
  XM7 utility code; MAME's importer uses 110250 samples/s, a small
  approximation, not the unit chosen here.
* 0000h is a zero-duration position marker in XM7; the conversion tool
  writes one immediately after the header. Markers can occur elsewhere
  and support seeking to recordings. They do not consume tape time.
* 8000h is also zero duration (not an indefinite high level). Consume
  without advancing time; do not spin indefinitely at EOF.
* Maximum record duration is 32767 * 9 us = 294903 us. Split longer
  intervals into same-level records instead of saturating/discarding
  time. Preserve fractional quantization error across successive
  output transitions so it does not accumulate.
* Nominal 2400/1200 Hz half periods are approximately 23/46 T77
  ticks; FM-11's observed timer intervals are closer to 24/49 ticks.
  The latter must not be rejected by a strict 23/46 parser.
* Reject bad signatures and odd-length payloads; accept header-only
  and marker-only empty images. Require bounds checks, overflow-safe
  elapsed-time math, and finite processing of zero-length segments.

The original XM7 format webpage is currently unavailable through web
retrieval; the points above are verified against actual reader/writer
code, not claimed as quotations of the original specification.
Sources consulted (reference behavior, no source copied):
* https://github.com/Artanejp/XM7-for-SDL/blob/master/linux-sdl/vm/tapelp.c
  (tape_input, tape_output, tape_mark, tape_rew, tape_ff, tape_setfile)
* https://github.com/yas-sim/xm7-related-tools/blob/main/wav2t77/wav2t77.cpp
* https://github.com/yas-sim/xm7-related-tools/blob/main/t77dec/t77dec.cpp
* https://github.com/mamedev/mame/blob/master/src/lib/formats/fm7_cas.cpp
* Original format reference: https://xm7.la.coocan.jp/xm7/t77form.html

## CMT-2 implementation design

One cassette device on MainBoard, not per CPU card. A CMT write is
an output-latch update; input is obtained separately, so keyboard
reads and IRQ-mask writes are unchanged. Route FD00 writes and FD02
reads explicitly in Main6809Board and Main8088Bus (including V20).
The attached-card read of FD00 remains a keyboard read; FD01
keyboard acknowledgment must not occur on a cassette access. Z80
port translation must be checked, not assumed. The current shared
MainBoard::readIo does not implement FD02; Main6809Board falls back to a
card register and Main8088Bus may return the open-bus/adapter value.
Preserve existing lower-seven-bit status behavior while implementing
only the CMT bit, especially when no media is mounted. Do not apply
FM-7 printer flags directly to FM-11.

Timebase: the current PTM is guest-cycle based in deterministic mode
but uses steady-clock elapsed time in realtime mode. If cassette
time runs solely on CPU cycles while PTM3 is on realtime, software
will misclassify pulses when the CPU multiplier changes. Advance
cassette time using the same elapsed-time domain as the PTM, catching
up before accessing FD00/FD02 as well as PTM accesses. Serialize the
timebase with the existing PTM mutex or a carefully defined shared
clock; do not add a separate periodic pulse worker or double-advance
time. In realtime mode a late host scheduling wakeup may skip
transitions; verify guest compatibility under actual pacing, and
consider deterministic device timing or a controlled I/O-time pacing
policy for CMT if necessary. Never hide the limitation with a
BASIC-specific HLE. No mounted media / motor off should have negligible
cost. Pause/debug stepping, reset, speed changes and CPU switches must
not produce spurious long pulses. Keep media I/O outside the timing
lock if it can block.

Media state should distinguish:
* mounted vs absent, write-protected vs writable;
* host play/record/stop selection vs guest motor bit;
* current position, remaining duration, input level, output latch;
* dirty image and persistence errors.

Use explicit record selection (or a clearly explicit create/record
command) so guest FD00 writes alone do not overwrite an existing T77
image. Motor-off stops advancement and flushes a recording safely;
reset stops motor/recording, retains mounted image and current tape
position (like floppy reset, not a rewind). Rewind/end/seek are
host media controls. EOF/absent can return low initially, as in the
XM7 playback reference; actual FM-11 idle polarity and pull-up
behavior are unmeasured. Do not silently wrap or start recording
when EOF is reached. Preserve the original image on a failed save;
use bounded parsing and atomic replacement or an equally safe
persistence strategy. CMT-2 can use config/headless attachment and
test controls before the GUI is added in CMT-3.

## Validation plan

* Codec: independent expected T77 bytes, invalid header/size, marker
  handling, same-level runs, long durations and quantization.
* Device: motor control, play/record isolation, missing/readonly
  media, EOF, reset without rewind, pause, persistence, no unintended
  writes. Validate known synthetic pulses in microseconds.
* I/O: real guest instructions on 6809/6309 and 8088/V20; check
  FD00/FD02, FD01 and keyboard IRQ, PTM status and timing, both
  deterministic and realtime modes, CPU switch.
* Software: supplied F-BASIC V4.0 on standard and compatible
  bootstrap/subsystem ROMs, exercising MOTOR, SAVE, LOAD, MERGE,
  SKIPF and machine-language SAVE/LOAD where supported. Save and
  load a self-created program; verify bytes and checksums with
  an independent T77 decoder. Exchange a self-created T77 image
  with another implementation. Avoid redistributing proprietary
  BASIC, tape software or ROM images.
* Eventually monitor LOAD/SAVE via the actual device registers,
  then WAV conversion and real-hardware exchange when available.

Open items: precise physical signal polarity/idle level and analog
tolerance on FM-11; exact compatibility with arbitrary FM-7 software
and T77 marker/transport conventions; timing stability under
host scheduling delays. These do not block implementing CMT-2's
digital pulse-level device. A known-good FM-11-origin T77 or WAV
capture would be useful but is not required to begin.


## CMT configuration and behavior

```ini
[hardware]
cmt = true

[cmt]
image = /path/to/tape.t77
mode = auto
```

Auto is the default: mount at the beginning, with one transport cursor
for both reading and writing. New paths are created on first recording.
The guest starts and stops the motor with FD00 bit 1. A changing FD00
bit 0 while the motor is running signals recording; a steady output
latch permits playback. FM-11 has no separate direction bit, so this
is an inference, not a hardware recording-status signal.
The first output transition switches to recording at the original
motor-start position (including the initial output interval).
Motor-off without output transitions never writes the image.
Read-only files, symlinks and noncanonical WAV layouts cannot be
automatically recorded. Back up valuable images or make them read-only
before mounting. A reset stops the motor without rewinding.
Old configuration mode=play retains read-only playback until remount;
mode=record starts at the end for compatibility. New GUI mounts use auto.

Recording replaces the corresponding time interval at the cursor,
preserving earlier and later tape data, including partial pulses.
If a new recording is longer than the old one, it may overwrite the
next recording; use Wind to end for safe append. T77 recordings use
zero-duration markers. Motor-off, reset and normal exit save dirty data
by atomic replacement; I/O failure leaves dirty data retryable while
the device is alive. Never edit a mounted image externally.

The device is shared by all main CPUs. 6809/6309 memory cycles,
8088/V20 I/O cycles, and Z80 FDxx mapped memory accesses route to
the same device. FD00 reads/FD01 keyboard acknowledgment and FD02
IRQ-mask writes are unchanged; adapters retain their previous lower
seven status bits when reading FD02. New code models only the CMT
signal, not the printer port.

PTM and CMT advance together under the PTM synchronization lock:
guest cycles in deterministic mode, steady-clock elapsed time in
realtime mode. CMT accesses catch up realtime before consulting or
changing the signal. A paused realtime timer also pauses the tape.
Tape file persistence is executed after releasing the PTM lock,
with the motor stopped and the main CPU/bus owner serializing host
operations. There is no dedicated tape worker.
This describes the original CMT-2 policy. CMT-3 changes the SDL clock
policy for active tape, as described below.

Tests:
```sh
ctest --test-dir build -R 'cassette_device|machine_cassette' --output-on-failure
```
The device test checks independent expected bytes, malformed images,
time conversion, motor/EOF/seek, recording and append, readonly and
save failure, and configuration round-trip. The machine test executes
guest I/O on 6809/6309 and 8088/V20, verifies shared Z80 mapping,
keyboard acknowledgment, PTM timing, pause/reset and motor-off
persistence across CPU adapters. No proprietary guest data is used.


## CMT-3: live transport and guest timing

Enable Cassette (CMT) in Settings → Hardware, Apply, then Reset (disabled by default).
Use **File → Cassette (CMT)** in the SDL frontend. The menu displays
the path, motor/recording status, write protection, pulse counter and EOF.

* Open or create tape: one mount for both recording and playback.
* Rewind: return to the beginning.
* Previous/Next recording: move to the start of the previous/next
  detected recording. From within a recording, Previous returns to its
  start first.
* Wind to end: append a new recording without overwriting existing data.
* Eject now.

T77 navigation uses zero-duration recording markers. WAV has no markers:
navigation detects the monitor's long 1200 Hz leader (not all external
or BASIC WAV files have detectable boundaries). Monitor labels provide
another way to select a recording, by forward search.
Host operations require motor-off; stop the guest command or reset first.
No Apply/Reset is needed for media operations. Failed exchange retains
the previous medium; same-image Reset retains the cursor.
Tape position is not persisted across application launches.

### Clock policy

At normal SDL pacing, guest instructions are executed in batches,
and host sleeps can be longer than a 2400 Hz half-wave. Pure wall-clock
cassette advancement can skip edges and produce malformed recordings.
With a mounted tape and guest motor on, SDL therefore advances CMT
and **only PTM channel 3** by the executed guest cycles. The other two
PTM channels continue to use wall time. The PTM worker excludes
channel 3 from its realtime deadlines during this interval. When a
main CPU actually waits for an interrupt, CMT/PTM3 temporarily return
to realtime so a timer IRQ can still release the CPU; debugger pause
stops wall-clock advancement. When the motor stops, all three PTM
channels return to their previous realtime behavior. Headless SDL
also uses this policy; standalone Machine clients may opt in via
MainBoard::enableCassetteCycleTiming. The existing wholly
deterministic Machine mode is unchanged. At accelerated CPU speeds,
the cassette and PTM3 can run faster than real time, but their
relative pulse timing is preserved. Arbitrary guest software using
PTM3 for wall-clock time while playing a tape may notice the change.

### F-BASIC diagnostic and remaining interactive validation

The optional developer executable calls the actual byte-level
F-BASIC V4.0 timer setup, transmit and receive routines directly in
the emulated main CPU. It loads the routines from the user's D88 at
runtime; no BASIC code is bundled. It runs on MC6809 and HD6309 with
the realtime PTM/CMT policy. It checks the byte stream against
the expected payload after leader/sync detection, first recording
and reading back, then reading an independently generated nominal
23/46-tick T77 waveform.

Use the V4.0 image identified by SHA-256 in the Evidence section, not
V5.0 or an arbitrary D88. This is a bounded diagnostic, not a boot or
an emulation shortcut. With FM11_BUILD_TESTS=ON:

```sh
cmake --build build --target cassette_fbasic_probe
./build/cassette_fbasic_probe "/path/to/F-BASIC V40.d88"
```

The probe passed for MC6809 and HD6309. The complete BASIC command
path, including leaders, block framing/checksums, file names and
LOAD/SAVE/MERGE behavior, still needs interactive testing with a
booted BASIC and the GUI. Test with the standard and compatible
ROMs, save a short program to a **new** T77, switch to Playback
(rewind), clear the BASIC program, load it and RUN/LIST it. Repeat
with multiple recordings on the same tape and the CPU speed set to
1x and the normal accelerated setting. Existing FM-family T77
interoperability beyond the nominal test waveform and real hardware
exchange remain unverified.

## CMT-4: WAV interchange

Playback detects RIFF/WAVE by content. Integer PCM (8/16/24/32-bit, mono or stereo, 8–192 kHz) is supported; stereo uses the first channel. The decoder uses peak-derived DC midpoint and hysteresis and converts transitions to cumulative 9 us pulse times. No FSK-specific decoding or noise filtering is applied. Weak/noisy or clipped real recordings may need external conditioning. Record to a new .wav path (case insensitive); output is 48 kHz mono signed 16-bit PCM at approximately -6 dBFS, with cumulative sample rounding. Existing WAV files are writable only with the canonical 44-byte PCM header and 48 kHz mono signed 16-bit samples; original samples are retained byte-for-byte. Other PCM layouts are playback-only. Automatic recording replaces samples at the selected position, preserving samples outside the overwritten interval; winding to end appends. Changes are saved atomically at motor-off. Both file types have a 64 MiB file limit. WAV output is synthesized square wave, not a model of the analog output circuit. Real hardware interchange requires validation.

Interactive F-BASIC V4.0 T77 SAVE/LOAD was confirmed by the user after CMT-3, using explicit cassette selection (CAS0:). Interactive WAV SAVE/LOAD was also confirmed by the user after CMT-4.
