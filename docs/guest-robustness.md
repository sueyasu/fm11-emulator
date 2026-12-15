# Guest execution robustness

A wrong-CPU boot can decode arbitrary guest bytes. Previously the
8088/V20 decoder threw std::runtime_error for unsupported instructions,
invalid ModR/M forms, long prefix chains and invalid mode returns.
WorkerGroup captures these exceptions and the SDL loop rethrows them,
ending the host application. Replace decoder-generated exceptions with
a latched guest fault: stop only that CPU until reset, including IRQ/NMI
suppression. Do not swallow actual bus/device/host exceptions. This is
a deliberate safe fallback, not a claim of exact undefined-opcode
hardware behavior. The conformance runner still counts such faults as
unsupported, not successful emulation.

Native 8088 requires no host mode stack. Bound V20 mode bookkeeping
to 10922 entries (65536/6), preallocated, and fault on exhaustion.
This is a host resource limit, not a hardware nesting limit; arbitrary
guest segment/SP changes can exceed ordinary stack conventions.
Reset clears the latch and bookkeeping. Tests cover both variants,
invalid instructions, IRQ/NMI after fault, reset, recursive INT and
all primary opcode/second-byte combinations on a bounded test bus.
No local build, CTest, sanitizer or wrong-disk reproduction performed.
Further audit of other CPU cores, device/DMA paths and concurrency
is needed before claiming comprehensive host crash resistance.

The user reported failures in main8088_salc_timing and
main8088_esc_popcs after d77a51b. Both negative V20 cases explicitly
expected runtime_error. Update them to require the latched guest
fault and stopped state; retain all positive 8088 assertions.
No production code changes or local CTest run.

## ROBUST-2: 6x09 and Z80

User confirmed all tests after db0bbf1. Z80 adapter previously
waited without limit for z80_opdone; an all-DD/FD memory image can
prevent any instruction boundary, holding the main bus and blocking
pause/reset. Bound both boundary loops to 262208 ticks and latch a
reset-only fault. Ordinary HALT and finite prefix chains are unchanged.
6x09 decoder fatalerror and null register assertions now use a private
exception type caught only at the engine step boundary; latch Fault,
clear suspended continuation and suppress interrupt wake. Bus/host
exceptions and invalid host cycle budgets are not caught. Existing
DIVD/DIVQ zero guards and unsigned magnitude arithmetic retained.
Add opcode-page/operand sweeps, prefix-stream and reset regression,
and a test that bus exceptions still propagate. No local build or
sanitizer run; further device and threading audits remain.

## ROBUST-3: device boundaries

User confirmed all CTests on 2483833. Audit DMA bank/address masking,
FDD geometry and transfer buffers, MDC command parameters and timed
record bounds, display register indexing. Existing 20-bit DMA masking,
strict D88 parsing, CRTC index guards and MDC command parameter limits
are retained. Direct FDD load now cancels pending work on the replaced
medium; validate sector offsets and lengths before host writes and
validate FIFO length before read/commit. This is defensive coverage
for stale media/transfer state, not a reproduced wrong-CPU crash.
8088 WRITE TRACK temporary DMA writers capture local storage; restore
callbacks and DREQ on exception as well as success (host exceptions
still propagate). MDC timed transfer validates its pending range again
before iterator arithmetic. Add device boundary and MDC command sweep
regression. No local build/CTest or sanitizer run; DMA/thread lifetime
and concurrency audit continues in ROBUST-4/5.

## ROBUST-4: worker lifecycle and exception containment

User confirmed all tests on 67120ef. WorkerGroup::pause previously
returned as soon as stopping became true, even with another active
step. Wait for active count zero before allowing state inspection.
Expose captured exception_ptr without consuming it. GUI checks main,
display and realtime worker failures, stops all guest workers and
requires a cold reset; reports the original exception. Headless
execution still fails with nonzero status. Scope guard stops workers
on every exit before captured monitor/serial/machine objects expire.
MonitorInput previously started its thread before mutex/queue member
construction; reorder members. Regression injects a failure alongside
an active step and verifies pause waits and restart clears failure.
No local build, CTest, GUI fault injection or sanitizer run. No claim
of recovery from arbitrary native memory corruption or all host faults.

## ROBUST-5: sanitizer and integrated stress verification

User confirmed all tests on 52dd953. Add opt-in FM11_ENABLE_SANITIZERS
for GCC/Clang ASan and UBSan across all C++ targets. Use separate
RelWithDebInfo build, no LTO. UBSan errors are fatal. Add deterministic
machine_guest_stress with four main CPU variants, optional Z80,
both display models, fast/timed disks, 128/1024 KiB RAM, random ROM/RAM,
I/O and display register writes, frame capture, resets and parked worker
restart. Uses synthetic media only; prints seed and round before work.

```sh
cmake -S . -B build-sanitize -DCMAKE_BUILD_TYPE=RelWithDebInfo -DFM11_BUILD_TESTS=ON -DFM11_ENABLE_SANITIZERS=ON -DFM11_ENABLE_LTO=OFF
cmake --build build-sanitize -j2
ctest --test-dir build-sanitize --output-on-failure -j1
```

Run another seed with build-sanitize/machine_guest_stress 0x12345678.
No sanitizer suppressions. No local build or test execution in this
review; completion depends on user results. ASan/UBSan do not establish
absence of data races; TSan and GUI fault injection remain separate.

First UBSan stress failure on 0e973cb: DeterministicDisplayScheduler
computed INT64_MAX - credit_ with credit_=-4, overflowing the signed
range in the guard itself. Check conversion separately, and evaluate
remaining positive headroom only for positive credit. Preserve normal
instruction overspend debt and timing. Existing machine_guest_stress
seed reproduces the reported failure; rerun under UBSan. No local run.

ASan full-suite failure in display_cpu6809 at main entry: the test
kept many large MainBoard/DisplaySubsystem fixtures alive in one stack
frame, in addition to pixel arrays and snapshots. Move those fixtures
to unique_ptr ownership, retaining local references and all assertions.
No emulator production changes or stack-limit workaround. No local
ASan rerun; verify the failing test and then the full suite.
