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
