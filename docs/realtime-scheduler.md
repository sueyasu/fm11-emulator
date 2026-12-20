> Historical development record. The heuristic suspension and its diagnostics described below have since been removed. AFE0 READY waiting now handles ordinary command idle for all ROMs; `idle = auto` retains only the compatible-ROM ACK polling hint. Old `idle = heuristic` settings are read as `auto`.

# Real-time scheduler (RT-1 through RT-5)

This describes the current runtime, superseding the historical 1 ms PTM
polling and early worker architecture descriptions in the README.

## Time domains

| Component | SDL / fm11-sdl --no-gui | Deterministic Machine execution |
| --- | --- | --- |
| MC6840 PTM | Host monotonic time, 19,200 Hz external and provisional 1.94 MHz internal | Guest CPU cycles or explicit virtual time |
| Display NMI | Host monotonic time, 20 ms period | Virtual time, split at NMI boundaries |
| Display CPU | Independent host-paced cycle budget; configurable speed and limit | Configured display clock and virtual time |
| Main CPU | Frontend pacing (--speed 0 is unlimited) | Caller-driven instructions |
| USART (clocked PTY) | Host monotonic time, configured baud | Guest cycles or explicit virtual time |
| Timed FDD and HDD | Host monotonic time × independent disk speed | Guest cycles or explicit virtual time |
| Host image sync | Host I/O maintenance, not guest hardware time | Host I/O maintenance where enabled |

The legacy standalone headless runner can opt into real-time PTM without
starting the display CPU worker. Each time source has one owner; never
advance a real-time source again using guest cycles. Disk DMA and main CPU share a main-bus mutex; per-byte DRQ service remains ordered. Clocked USART uses the common scheduler; immediate PTY and physical serial retain the existing byte transport.

## Shared timer worker

Machine owns one WorkerGroup for PTM, display NMI, clocked USART and timed disks. It computes the
earliest absolute steady_clock deadline, then waits on a condition
variable. An empty schedule waits indefinitely. PTM register writes,
source lifecycle changes and reset notify the worker. The wake generation
is sampled before inspecting device state to avoid lost notifications.
PTM register reads/writes catch up to host time under ptmMutex_; fractional
ticks are retained. PTM IRQ state is atomic; CPU adapters own delivery.
The timer worker never acquires the display bus or modifies CPU registers.

Display NMI phase belongs to the selected timebase owner. NMI requests
are an atomic one-bit latch, not a queue; the CPU consumes the latch at
an instruction boundary. Only a newly pending NMI notifies the display
worker. FD05 and mailbox writes also notify it. SYNC/CWAI and HALT retain
a 20 ms fallback for external stimuli; debugger probes retry at 200 us.
The display wake observer is removed before destroying its worker.

## Delays and lifecycle

- Normal host jitter: advance by actual elapsed time and keep fractional
  phase; do not schedule a new period relative to a late wake.
- Long host delay: PTM advances elapsed ticks and latches interrupt status;
  NMI coalesces unserviced edges to one pending request. Display CPU
  catch-up credit is capped at 20 ms. This is not a hard real-time guarantee.
- Hardware HALT: NMI source continues with at most one request pending.
- Debugger pause: freeze each paused source, retain phase and rebase on
  resume; time spent paused is not replayed. Other sources may remain active.
- RESET: stop workers before clearing device state; restart sources that
  were enabled. Reset restarts them running, rather than preserving pause.
- Stop: the last active source releases the timer worker; a paused display
  worker retains it for resume. Lifecycle APIs belong to the control thread.
- Host suspend: elapsed time depends on the platform's steady_clock.

The NMI latch follows MC6809 edge-sensitive interrupt semantics; exact
FM-11 board-level behavior has not been measured on hardware.

## Regression and concurrency checks

```sh
cmake -S . -B build -DFM11_BUILD_TESTS=ON
cmake --build build
ctest --test-dir build --output-on-failure
ctest --test-dir build -R '^(realtime_scheduler|realtime_ptm|realtime_display_cpu|worker_group|machine_ptm_time)$' --output-on-failure
ctest --test-dir build -R '^realtime_scheduler$' --repeat until-fail:20 --output-on-failure
```

The deterministic fixtures check phase arithmetic and 50 Hz virtual
delivery. The runtime integration tests use bounded eventual checks,
not exact host wake latency; they cover independent pause/stop, both
sources paused, reset, and repeated startup/shutdown in both orders.

For a separate GCC/Clang Linux ThreadSanitizer build (do not reuse the
normal build directory):

```sh
cmake -S . -B build-tsan -DFM11_BUILD_TESTS=ON -DFM11_ENABLE_LTO=OFF \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_CXX_FLAGS="-fsanitize=thread -fno-omit-frame-pointer" \
  -DCMAKE_EXE_LINKER_FLAGS="-fsanitize=thread"
cmake --build build-tsan --target realtime_scheduler realtime_ptm realtime_display_cpu worker_group
TSAN_OPTIONS=halt_on_error=1 ctest --test-dir build-tsan \
  -R '^(realtime_scheduler|realtime_ptm|realtime_display_cpu|worker_group)$' --output-on-failure
```

TSan availability depends on the host/compiler; these commands are not
a claim that the full emulator is race-free. Confirm NitrOS-9, CP/M-80
and CP/M-86 boot, input responsiveness, and clock behavior separately.

## RT-4 USART

Clocked serial timing in SDL and --no-gui uses the shared worker's
absolute next frame deadline, independent of main CPU speed or HLT.
USART register and queue accesses catch up to monotonic time before
mutation under the device lock. The scheduler advances only USART
state; CPU adapters sample IRQ levels on their own instruction thread.
Pause freezes the remaining frame time, resume rebases, reset restarts
the selected source. Explicit virtual time and instruction cycles do
not double-advance the realtime USART. Standalone Machine tests remain
deterministic by default. Host transport servicing remains in its
existing CPU worker until RT-6; no new serial transport thread is added.

## RT-5 disks

In SDL and --no-gui, [floppy] and [hdd] accept speed = 0.1..100
(default 1), independently of CPU speed. The common worker services
elapsed disk time in bounded host wake intervals; CPU instructions also
catch up under the same main-bus lock. DMA uses existing per-byte FDC
and per-record MDC service paths; host image persistence is unchanged.
Real-time 6809 PIO deliberately holds an outstanding DRQ until consumed
instead of turning host scheduling jitter into lost data. This stretches
PIO transfer timing and may stall a deliberately abandoned PIO command
until force interrupt/reset; deterministic tests retain strict lost-data
semantics. CPU-cycle and explicit virtual-time advancement do not advance
realtime disks. Pause/reset/mount operations quiesce the source.
GUI speed editing and interrupt-driven main CPU parking are later stages.

## RT-6 CPU parking and common pacing

Main and display workers use RealtimeCpuPacer for bounded host-time
instruction budgets, with separate effective CPU frequencies. The main
worker checks SYNC/CWAI, native and emulated V20 HLT and Z80 HALT before
executing another instruction. PTM level changes, ATTENTION/BREAK, serial
input/clocked IRQ changes and active timed disk events notify the main
worker. Interrupt delivery remains on the CPU owner, and masked IRQs do
not release CWAI or x86 HLT. SYNC can resume on a masked IRQ. On wake,
credit from the parked interval is discarded. The display CPU retains
its independent clock cap. The host serial backend remains on the main
worker and is serviced even while parked (1 ms nonblocking poll); without
serial a 20 ms fallback covers direct external stimuli. Optional Z80
interrupt wiring is unchanged; HALT refresh fetches are omitted only in
runtime parked mode. Deterministic stepping remains unchanged. Debugger
pause/resume and shutdown interrupt condition-variable waits.

## RT-6A host thread identification

Linux thread names are assigned once when each owned worker starts:
main CPU (all selected cards) `fm11-maincpu`, display CPU
`fm11-subcpu`, shared PTM/NMI/USART/disk clock `fm11-realtime`,
host image persistence `fm11-disk-sync`, and optional monitor input
`fm11-monitor`. The process leader retains its executable name for
pgrep and is the frontend. SDL audio and graphics driver threads keep
their library-assigned names. Headless mode uses the same CPU workers.
No affinity, priority, scheduling or guest timing is changed.

With an OS booted and sitting at its prompt, use a second terminal:

```sh
pid=$(pgrep -n -x fm11-sdl)
top -H -p "$pid"
python3 tools/thread-load.py "$pid" --interval 5 --count 3
```

The Python sampler reads Linux /proc task CPU-time counters at two
monotonic-time endpoints; 100% means one logical CPU, not the whole
machine. TOTAL sums the threads present at both endpoints (thread
creation/exit during sampling is reported). CPU percentages include
kernel time, e.g. bus locking and host I/O. Use matching CPU speed,
disk timing/multipliers, ROM, renderer, serial settings and idle
workload when comparing OSes. Do not enable --cpu-speed for the
primary load comparison: it adds instruction accounting and locking.
Use it separately when guest execution MHz is needed.

The measurement does not infer whether guest instructions are useful
work or polling. If fm11-subcpu dominates, examine the idle subsystem
ROM path in RT-6C; if fm11-maincpu dominates, examine IRQ/bus overhead
in RT-6B. The sampling tool is optional, not an emulator dependency.

## RT-6B main CPU instruction boundary

The SDL worker owns one main-bus lock per instruction boundary. The
combined realtime step catches up timed disks, samples IRQs once and
checks architectural wait state before executing. Deterministic and
monitor stepping retain the existing executeOne API. Disabled serial
IRQ sources do not require UART state sampling; unchanged timed disk
IRQ latches do not recompute the 6809 IRQ aggregator. Main CPU pacing
uses a minimum 250 us budget wait (architectural park remains event
interruptible). No ROM polling loop is identified or skipped.

For diagnosis only, --cpu-speed now also prints CPU wait parked= (wall
fraction spent in architectural waits), waits= (number of wait calls),
and a sampled PC. On 6809/6309 it prints CWAI/SYNC/RUN, hexadecimal CC
and cached FD03 IRQ bits, plus cumulative accepted IRQ and PTM assertion
counts. The snapshot does not acknowledge IRQs. The fraction is approximate
because intervals may overlap reporting boundaries. Compare successive
IRQ counts to distinguish frequent IRQ entry from normal idle. Disable
--cpu-speed when measuring host thread CPU percentages.

### RT-6B combined optimization

Restore the original 05880f7 instruction-boundary and IRQ optimizations
and retain the subsequent USART lock-held helper refactor from 1e51cbe.
The SDL worker uses executeRealtimeOneLocked instead of separate locked
entry points; both avoid recursive acquisition of the main bus.
The original 250 us budget wait floor is restored as well.

The user reported that the lock-only version boots NitrOS-9 from 2HD
with timed FDD speed 1.0 and CPU --speed up to 4, but not at 5 or above.
This supports a CPU/FDD relative timing dependency, not proof that all
original IRQ changes are correct. Recheck boot at low CPU speed and
with fast FDD, plus IRQ-sensitive keyboard and serial operations.
The exact boot failure mechanism remains unresolved; investigate it
separately rather than deliberately slowing down the emulator core.

NitrOS-9 idle PC samples matched fm11console KPWaitDone for INKEY 2;
no architectural waits were observed. Interrupt-driven guest keyboard
input remains OPT-4B/4C, and display ROM idle work remains RT-6C.

## RT-6C compatible display firmware idle

Both compatible display ROM personalities advertise an optional idle
location with FM11I1 and a big-endian address at EFE0..EFE7, immediately
before the existing ANK marker. At that location real hardware executes
an ordinary backward BRA. The realtime worker may park only at the
advertised location, after two visits with unchanged wake generation,
READY status and an empty mailbox, without pending sub IRQ/FIRQ. The
second visit ensures a full firmware scan follows any earlier event.
The generation is sampled at the decision and passed to the interruptible
wait to close the check-to-sleep race. After waking the worker scans
again, and idle time does not accumulate guest cycle credit.

Mailbox writes, FD05 writes, FD04 ACK and the 50 Hz NMI source wake the
worker; the existing 20 ms fallback remains for direct device changes.
No synthetic IRQ is injected for mailbox or ACK. Older compatible ROMs
and stock ROMs without the marker retain the existing instruction path;
deterministic execution and debugger stepping do not use the hint.
Blocking GET/GET KEY and graphics drawing are not changed. The marker
uses eight formerly padded bytes and the existing 20 KiB ROM limit.

The compatible_display and compatible_display6309 tests also start the
realtime worker to check reduced idle instruction counts, repeated
mailbox commands, empty HALT handoff, two keyboard ATTENTION events
with explicit ACK, and pause/resume. Use the existing thread-load.py
procedure to compare fm11-subcpu usage before and after RT-6C.

### Interrupt return at the idle boundary

A wake generation alone does not prove that the foreground loop ran.
NMI can interrupt the idle BRA, deliver a keyboard latch, and FIRQ can
queue the key; RTI then returns to the same idle address before the
foreground has serviced it. Require an unchanged CPU-owner interrupt
activity counter across the two idle visits, and no pending NMI, in
addition to the existing event-generation and hardware checks. This
forces another foreground scan after interrupt dispatch. The counter
is reset with the CPU and does not change guest interrupt semantics.

## RT-6D-1 static display redraw suppression

The SDL thread still polls host events and checks the display at the
existing 32 ms cadence. A small display state key (subsystem revision,
main display control/palette, effective cursor visibility and frontend
view state) is compared with the last presented frame. Unchanged frames
skip snapshot/capture, software composition, OpenGL texture uploads,
drawing and presentation. Text RAM and the AFE0 cursor address bit
participate in the subsystem revision; reset invalidates it as well.
Main palette/control are sampled under the display lock, not per
instruction. Unchanged VRAM/text writes do not increment the revision.

Cursor blink uses the original host tick and redraws only at a visible
phase transition. Window/input events, reset, media exchange, pause,
view changes, and active menu/popup or settings windows invalidate the
gate or retain the normal frame cadence. The gate samples before frame
capture; concurrent guest writes cannot be lost. No guest timing,
headless execution, or texture partial-upload logic is changed.

Run display_frame_gate along with the existing display tests. Compare
idle CPU use with tools/thread-load.py for GL and software separately;
verify typing, scrolling, graphics animation, palette changes, cursor
blink, F1/F2, resize/expose, menus and reset. RT-6D-2 will address
texture upload granularity and host event waiting separately.

## RT-6D-2 texture row deltas and SDL event wait

Each OpenGL texture keeps an owning copy of the bytes last uploaded.
The first frame initializes every row; later frames compare full rows
and coalesce adjacent changed rows into one TexSubImage2D call. If more
than eight disjoint ranges would be required, use a single full upload
instead to bound driver overhead. Palette/CRTC/cursor-only frames bind
the existing textures without uploading any bytes. Snapshot capture
and comparison remain separate from the GPU operations; the latter
never hold the display lock. A replacement Machine is compared by
content rather than by potentially reused revision numbers. Software
rendering keeps its RT-6D-1 frame suppression and full-frame upload.

SDL_WaitEventTimeout replaces the unconditional 1 ms GUI sleep.
The consumed event is dispatched first on the next loop before
draining remaining events. The wait ends at the next 32 ms frame
deadline, capped at 8 ms for open menus, settings/file picker or
monitor input. Guest display changes do not need a new SDL event;
the bounded timeout checks them at the existing cadence. Headless
polling and all guest CPU/device scheduling remain unchanged.
The frontend_render_wait test covers row coalescing, first/unchanged
uploads, fragmented fallback and deadline bounds. Measure with the
same renderer and OS workload as RT-6D-1; test active GUI and monitor
interaction in addition to the usual display regressions.

## RT-6D-3 host serial readiness

Host transport remains owned by the main CPU worker. An optional
fm11-serial thread waits in poll on the endpoint and a control pipe,
not on guest device state. Readiness is one-shot; after the CPU owner
drains input/flushes output it rearms POLLIN and enables POLLOUT only
for pending bytes with CTS permission. Shutdown joins before closing
the endpoint. The UART separately notifies the CPU owner on the first
completed host TX byte, including realtime-clocked TX even when no
IRQ level changes. The existing 8251 clock and IRQ delivery remain
on their existing owners. PTY parked waits use the 20 ms fallback
rather than 1 ms; no serial syscalls on idle CPU batches unless
readiness, output or a retry is pending. Physical TTY retains the
1 ms modem-pin polling fallback and synchronizes mode changes.
Persistent HUP/ERR is rechecked after a bounded retry interval.
Pause still prevents guest I/O; readiness may wake the parked worker
without executing guest instructions. The serial_backend test covers
PTY notification/rearming and clocked TX completion, as well as the
existing termios and modem policy tests. Physical hardware timing
requires an actual serial adapter test.

## RT-6D-4 idle disk deadlines

The common realtime worker no longer schedules a 1 ms disk discovery
deadline when neither controller has a timed event. FDC Type I/II,
WRITE TRACK and force-interrupt commands and MDC timed scheduling
notify the worker under the main-bus ownership boundary. Idle spindle
phase is caught up from the monotonic elapsed time at the next main
CPU instruction or direct timed command; it is not frozen. The direct
command pre-hook avoids charging idle elapsed time to a new command.
Reentrant catch-up during multi-sector continuation is suppressed.
The active transfer 100 us to 1 ms coalescing bounds, PIO protection,
speed multipliers, DMA and IRQ publication are unchanged. Observer
installation/removal is serialized with the main bus and restart.
Media exchange continues to require paused workers. Deterministic
time advancement is unaffected. The realtime_scheduler test includes
disk-only idle command wake, pause/resume and restart without CPU
execution. Compare timed and fast media configurations separately.

## RT-6D-5 main CPU hot path

The SDL/headless CPU worker takes the main bus for at most 16
instructions rather than once per instruction. Interrupt sampling,
CPU-card handoff, debugger probes, cycle accounting and architectural
wait decisions remain per-instruction. No lock is held during pacing
waits. The shared realtime worker retains its independent deadlines.

A conservative disk-work latch is set on timed command notification
and cleared only after catch-up verifies no pending timed event.
Idle runtime instructions no longer advance spindle time or republish
disk IRQs. FDC/MDC register access and direct command hooks catch up
elapsed time under the bus lock, including index/Type-I status reads.
Deterministic and debugger stepping retain their original catch-up.
DMA/PIO byte timing is unchanged while commands are active.

Immediate UART transport rejects cycle-based timing with an atomic
clock-configured flag before taking the USART lock. The 8088 shared
IRQ path skips masked serial sources and ORs the rising IRQ bits
directly into PIC IRR, equivalent to the previous per-line loop.
Realtime disk mode also avoids redundant shared-pointer acquisitions
in the deterministic disk cycle helpers. No instruction cycle counts
or CPU core decode rules are changed.

The realtime_scheduler regression checks lazy spindle catch-up and
command origin. Run all CPU, DMA, FDC/MDC, debugger and scheduler
tests, then compare sustained CPU throughput and real disk/graphics
workloads separately from idle thread-load measurements.

## RT-6D-6 idle audio release

SDL audio is initialized and opened lazily on the first pending tone.
The main and sub CPU gates publish a single SDL user-event notification
on aggregate pending-audio transitions; the callback also notifies
when any deferred pulse drains. The frontend handles these events
without invalidating the video frame. The normal frontend deadline
is a fallback if an event cannot be enqueued. All SDL audio lifecycle
operations run on the frontend, outside guest/device locks.

When both voices and deferred pulses are silent for 250 ms, close the
audio device and quit the SDL audio subsystem to release backend
threads, including PulseAudio where supported. Reopen on the next
tone. The grace period avoids opening/closing for every short gap.
A pulse that ends before its first rendered sample is retained in a
separate frontend-only queue (up to 32 pulses per channel, each at
most 250 ms); this avoids losing short tones during device startup.
Already rendered tones keep the existing gate and waveform semantics.
Reset clears pending audio. No audio subsystem or observer is installed
in headless mode. An unavailable audio backend logs once and does not
prevent guest execution. The beeper_device regression covers pending
notifications, short-pulse retention, dual gates and reset. Actual SDL
backend latency and PulseAudio thread load require host testing.

## RT-6D-7 CPU pacing configuration

```ini
[main_cpu]
speed = 0
[display_cpu]
speed = auto
speed_limit = auto
```

All numeric values are decimal multipliers 0..20. Zero means unlimited.
Display speed auto inherits the main multiplier. As of RT-6D-8D,
limit auto means no additional ceiling, exactly like explicit zero.
A numeric limit 1..20 caps both explicit and inherited speed requests,
including unlimited requests. The main multiplier applies to all main
and optional CPU cards. Missing keys default to the values above.
The CLI --speed, --display-speed and --display-speed-limit override INI
at startup; GUI edits the effective configuration and applies on Reset.
The public CLI range is now 0..20 rather than the old 0..100.
The display pacer uses the physical clock and resolved multiplier;
unlimited never disables the worker. PTM, 50 Hz NMI, serial and disk time
remain independent. Deterministic scheduling uses physical clock only.
Tests cover parsing, serialization, all speed/limit combinations, and
unlimited display worker NMI timing. ROM identification by validated
idle metadata is used for idle detection only, not speed resolution.
Actual throughput depends on host resources.

## RT-6D-8B stock ROM idle diagnostics

Use --display-idle-diagnostics with an original display ROM. For example:

    fm11-sdl --speed 20 --display-speed 20 --display-speed-limit 0 --display-idle-diagnostics

Once per second the frontend reports executed instructions, candidate
instructions (percentage of executed instructions, NOT wall time),
new confirmed loops, last confirmed PC/period/repeats, unsafe memory
accesses, noneligible hardware states and external activity changes.
The detector compares CPU register snapshots and per-instruction
read fingerprints, with periods up to 128 instructions and 16
confirmations. All writes and all reads in A000-AFFF except AFE0
invalidate history. BUSY, HALT, pending interrupts, NMI masked,
execution outside ROM, and shared/video/interrupt/wake activity also
invalidate history. This intentionally conservative first version may
miss valid loops, especially routines that use a stack or poll keyboard
or VSYNC ports. Hash collisions and unobserved internal state mean
a candidate is not proof of safe suspension.

Diagnostic reporting is opt-in and stock/unknown ROM only. Reporting
itself does not sleep, alter CPU state, or change pacing policy; it may
be combined with heuristic suspension (RT-6D-8C). Instrumentation itself
adds overhead; do not use these runs for performance benchmarks.
Compare command prompts, keyboard input, disk activity and BASIC DEMO.
Zero candidates on a stock ROM is useful evidence; do not loosen
the exclusions until the actual loop is understood. The Z80 shared
RAM write path now also sends the common display wake notification.

## RT-6D-8C optional heuristic suspension

[display_cpu] idle = off | auto | heuristic (default auto).
CLI --display-idle overrides the file. Auto preserves metadata-based
compatible-ROM parking; off disables both emulator-specific detectors
(not architectural HALT/SYNC/CWAI); heuristic additionally enables the
RT-6D-8B repeated-state detector on stock/unknown ROMs. The heuristic
is disabled when a display debugger probe is installed. Diagnostics
can still observe stock ROM execution in any mode.

After confirmation, release the display lock and wait for a wake
generation change or 100 microseconds, doubling after a timeout up
to 1 ms. Execute at least one verified full loop between timeout
waits. Any observed activity, mismatched state, unsafe access,
pause/resume or event wake invalidates the candidate and resets the
backoff. No CPU cycle credit is accumulated while parked. The NMI
timebase stays at 50 Hz. No ROM PC addresses are hardcoded.

Use --display-idle-diagnostics to report sleeps, sleep_ms,
event_wakes, other_wakes and parked (measured wait duration / reporting
interval, approximate because waits can straddle intervals). Compare:

    fm11-sdl --speed 20 --display-speed 20 --display-speed-limit 0 --display-idle auto
    fm11-sdl --speed 20 --display-speed 20 --display-speed-limit 0 --display-idle heuristic

Heuristic suspension is experimental and can affect timing;
switch to auto/off if unexpected behavior occurs. Diagnostic
candidate percentages are instruction-based, not parked time.

## RT-6D-8D automatic speed ceiling removal

The original RT-6D-7 auto ceilings of 4x (stock) and 16x (compatible)
are removed. They could cause boot failures on stock ROMs when the main
CPU ran much faster than the sub CPU. Auto and 0 now both mean no
additional ceiling; explicit numeric limits 1..20 remain available.
This applies to every idle mode and ROM. With omitted settings, both
CPUs run without pacing, but idle remains auto: metadata-based parking
for compatible ROMs only. Stock ROMs may use a full host CPU thread
unless the user explicitly enables heuristic suspension.

On the tested AD2+ ROM, matched 20x and unlimited CPU speeds worked.
With heuristic enabled, command-idle host CPU load was about 7% and
F-BASIC DEMO and keyboard input worked. These are user-observed results,
not a guarantee for other ROM versions or host scheduling ratios.
Use --display-idle heuristic (or idle = heuristic in the INI) to opt in.
To restore the former ceiling, set speed_limit = 4 or 16 explicitly.

The exhaustive machine_config test verifies all legal speed/limit
combinations, defaults for old config files, equivalence of auto and 0,
and explicit ceilings. machine_config_save checks auto round-trip.
The low-level Machine API retains its legacy one-argument ceiling for
existing direct callers; the frontend always supplies the resolved
multiplier with a zero additional limit.

## RT-6D-9 integration and measured results (2026-12-02)

Current runtime defaults: main speed 0, display speed auto, display
speed_limit auto, display idle auto. Both CPUs are unpaced by default.
Explicit finite ceilings remain available. Original ROM heuristic
suspension is optional; compatible ROM hints remain enabled by default.
The independent PTM/NMI timebases are not accelerated by CPU multipliers.

### User-reported historical idle-load measurements

NitrOS-9 Level 2, compatible display ROM, command prompt; each recorded
stage uses three approximately five-second thread-load samples.
The initial approximately 30% figure is an earlier estimate, not a
controlled baseline. Percentages represent host CPU time relative to
one logical CPU; aggregate usage may exceed 100%.

| Stage | Mean process CPU (%) | Change |
|---|---:|---|
| Before RT-6D | ~30 | approximate initial observation |
| RT-6D-1 | 25.05 | suppress unchanged frames |
| RT-6D-2 | 20.26 | texture row deltas and SDL wait |
| RT-6D-3 | 15.99 | serial readiness |
| RT-6D-4 | 14.52 | disk deadlines |
| RT-6D-5 | not separately measured | main CPU hot path |
| RT-6D-6 | 3.60 | release idle audio backend |

RT-6D-4 audio thread means: PulseMainloop 6.86%, SDLAudioP2 2.53%,
PulseHotplug 1.60%, total 10.99%. These threads disappeared at idle
after RT-6D-6; sound playback was verified by the user. The aggregate
process percentages are as reported, not sums of rounded thread values.
Relative to RT-6D-4 the final measured reduction was about 75%.
RT-6D-7 unlimited speeds were also reported to preserve low idle load.

Original AD2+ display ROM, fast FDD, NitrOS-9 Level 2 command prompt:

| Mode | Observed result |
|---|---|
| Main 7x, display capped at 4x | boot works; about 50% process CPU |
| Main 8x, display capped at 4x | boot fails |
| Main/display 20x, no ceiling, no heuristic | boot works; about 90-100% CPU |
| Matched speeds, heuristic suspension | about 7% CPU |
| Both CPUs unlimited, heuristic suspension | normal operation; about 7% CPU |

RT-6D-8B diagnostic-only reports: 8.63-9.01 million executed
instructions per approximately one-second report, 99.92% candidate
instructions at idle, period six, 50-52 new matches per report.
F-BASIC DEMO: candidate fraction 84.39-96.36%. The reported PC is
only the last candidate, not a complete list of loops.

RT-6D-8C: 12,633-13,194 instructions per report and 96.50-97.95%
measured parked time in the 16 reported intervals. Approximately
1,000 waits and 50 event wakes per interval. Candidate percentage
falls to about 45% because idle instructions are no longer executed;
it is not a wall-time measure. User confirmed normal fast DEMO,
keyboard response and unlimited-speed operation. These observations
are not a guarantee for other original ROM versions. Measurements
were not all obtained with identical speed settings; do not treat
them as a controlled benchmark across ROMs or hosts.

### Keyboard startup recognition

Unlimited pacing exposed a firmware initialization race. The compatible
ROM formerly checked AFE4 once before READY; the first host-time NMI
could deliver the recognition word 0050h after that check, leaking P
into ordinary input. The emulator now delivers the recognition word
once per reset, ahead of host keys, through the shared AFEC/AFED/FIRQ
path for every ROM. The compatible firmware consumes it before READY,
using a 100-NMI timeout and reporting keyboard failures in the shared
mailbox. See [display firmware](../roms/compatible/DISPLAY.md).
The user reported successful build, all tests and OS startup at maximum
speed without spurious P after this correction.

### Regression and release checks

User verification through the final keyboard fix: build and CTest
passed; NitrOS-9 L1/L2, CP/M-80/86 and BASIC integration were exercised
over the optimization series. The last report confirms OS startup at
maximum speed. It does not establish every combination of ROM, CPU,
renderer, disk mode and serial endpoint.

For future release or regression runs:

    cmake --build build -j"$(nproc)"
    ctest --test-dir build --output-on-failure
    python3 tools/thread-load.py "$(pgrep -n -x fm11-sdl)" --interval 5 --count 3

Compare the same guest, ROM, speed, renderer, disk and serial settings
with diagnostics disabled. Check default unlimited compatible-ROM
startup and idle, original-ROM startup with auto and heuristic modes,
BASIC DEMO, keyboard/PF, beeper, disk writes and format, serial input,
monitor stop/continue, settings Apply/Reset and headless shutdown.
Use scratch media for write tests. Record exact configuration and
host environment for new measurements. The documentation-only RT-6D-9
checkpoint does not claim a new local build or benchmark.

Remaining limitations: speculative idle detection is not a proof of
quiescence; its maximum requested timeout remains 1 ms and it is
disabled under the display debugger. Host scheduling can overshoot
requested waits. No further performance code changes are required
by the reported results.

## Lazy non-interrupting PTM updates

The real-time worker schedules only PTM expiries that can newly assert
an interrupt on a channel. IRQ-disabled channels and channels with an
unacknowledged pending IRQ retain their counter/status semantics via
elapsed-time catch-up, without periodic host wakeups. An acknowledged
channel remains scheduled even if its status flag is still latched.
Register reads that change the next IRQ deadline notify the worker;
register writes retain their existing notification. Deterministic
next-event calculations, external and internal clocks, fractional phase, beeper pitch,
and CPU interrupt delivery remain unchanged. The compatible 8088 ROM's
non-interrupting four-tick timer no longer requires 2425 wakeups/s.
The realtime_ptm regression covers lazy status/counters, fractional
phase, periodic IRQ rearming via status/counter reads and worker wakeup.

## Whole-machine FDC reset

Machine RESET now resets the shared FDC register bank and all timed
seek/sector/track/force-interrupt states, including partial transfer
buffers. Mounted images, dirty flags, host writer callbacks and timing
configuration survive. The 6809 adapter also resets its private PIO and
multi-sector state, and both adapters clear their timed dispatch guards.
Individual attached CPU-card resets still preserve shared controller
state. The regression in machine_floppy_shared exercises an armed
command across a parked real-time reset, card selection and media exchange.
This addresses a concrete reset-state omission; confirmation of the
reported intermittent GUI boot failure requires guest testing.
