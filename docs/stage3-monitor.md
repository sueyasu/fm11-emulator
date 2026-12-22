# Terminal debugger

Use `./build/fm11-sdl --monitor` to open the debug prompt on the
launching terminal. SDL rendering remains active. A polling stdin
thread only collects full lines; SDL's UI thread executes commands
after the main CPU, sub CPU and realtime PTM workers acknowledge pause.

Commands (addresses are **hexadecimal**; step counts and dump lengths are **decimal** by default, or `0x`-prefixed hexadecimal):
- `help`: command summary
- `info cpus`: installed CPUs and current execution owner
- `info machine`: read-only board status (RAM, 6809 IRQ/FDC state, 8088 PIC/DMA masks, Z80 bank)
- `info io FDXX`: 6809 FD00–FDFF register access counters and last write (does not read the actual I/O port)
- `cpu main6809|main8088|z80|sub`: change debugger target ONLY
- `stop` and `cont`: stop/restart all workers
- `step [COUNT]`: single-step selected CPU while other CPUs remain stopped; prints registers and the next instruction when unidasm is installed
- `regs`: show target CPU register bank
- `dis [ADDRESS] [COUNT]` (alias `u`): decode selected CPU memory at ADDRESS, or current PC; default 8 and maximum 64 instructions. Addresses are hexadecimal and COUNT decimal by default
- `x ADDRESS [LENGTH]`: side-effect-free target CPU memory dump (main8088 also accepts `SEG:OFF`)
- `xp ADDRESS [LENGTH]`: 1 MiB main physical RAM dump
- `b HEXADDR`: set an execution breakpoint on the selected CPU; main8088 accepts `SEG:OFF` and stores its 20-bit physical address
- `bl`: list all CPU-specific execution breakpoints
- `bc [HEXADDR]`: clear one breakpoint, or all breakpoints for the selected CPU
- `w r|w|rw HEXADDR`: set a one-byte memory access watchpoint on the selected CPU (including `sub`; read, write, or both)
- `wl`: list memory watchpoints
- `wc [HEXADDR]`: clear watchpoints on the selected CPU (all if address omitted)
- `wp r|w|rw PHYSADDR`: set a 20-bit physical memory access watchpoint for the 6809 board, including DMA accesses
- `wpc [PHYSADDR]`: clear the physical-memory watchpoint at the address, or all physical watchpoints
- `wi r|w|rw PORT`: watch actual I/O reads, writes, or both on the selected 6809, 8088/V20, or Z80 target
- `wil`: list all I/O watchpoints
- `wic [PORT]`: clear I/O watchpoints on the selected CPU (all if no port is specified)
- `log start FILE`, `log stop`, `log status`: append monitor input/output to a log. Logging is off by default; repeated `log start` does not reopen the file and `log stop` closes it. Starting again appends to the same file
- `fdd fault status`, `fdd fault clear`, `fdd fault 2d|2hd DRIVE read|write|format crc|rnf|lost|protect|writefault COUNT`: deterministic FDC command-error injection for guest error-handling tests (off by default). See [FDD interface](fdd-interface.md) for semantics and the guest regression procedure

`step` on an inactive main/optional card is refused; select that
card using guest hardware mechanisms first. The sub CPU can be stepped
independently. Device I/O locations return FF from `x`, without
consuming FIFOs, acknowledging interrupts or changing emulation state.
Bus-accurate I/O inspection can be added later as an explicit operation.

Execution breakpoints are checked before instruction
execution for main6809, main8088, z80 and the independent display CPU (sub).
They do not patch guest memory. On a hit, all CPU/PTM workers pause and the
monitor prints the CPU and PC. `cont` skips the triggering breakpoint once
to avoid immediately stopping at the same instruction. With no breakpoints,
the main CPU hot path checks only an atomic enabled flag before reading
CPU type or PC. With breakpoints, each CPU uses a compact, per-CPU atomic
bitset (main8088: 20-bit physical addresses; other CPUs: 16-bit addresses).
The execution threads perform no string conversions, allocations, set lookups,
or mutex acquisitions to test breakpoints. UI commands retain an ordered set
for listing entries; atomic bitmaps allow the execution workers to read them
safely without blocking. Main8088 breakpoints
are matched against the 20-bit physical CS:IP address.
Repeat `--breakpoint HEXADDR` on the command line to register startup
breakpoints on the initially selected CPU before workers start. This
option implies `--monitor`; use `bl`, `bc` and `cont` as usual.

## External MAME `unidasm` integration

Obtain the MAME `unidasm` executable to enable disassembly. **Ubuntu 24.04 LTS
`mame-tools` does not include `unidasm`** (confirmed against the Ubuntu
package file list), whereas newer Ubuntu releases such as 26.04 do.

On a release that packages it:

```sh
sudo apt install mame-tools
command -v unidasm
```

For Ubuntu 24.04, build from the [MAME source](https://github.com/mamedev/mame)
using the [official build instructions](https://docs.mamedev.org/initialsetup/compilingmame.html).
The build system supports `TOOLS=1 EMULATOR=0` to build utility programs
without the MAME emulator executable. After building, provide the resulting
`unidasm` executable via your `PATH` or set `FM11_UNIDASM` to its
absolute path. MAME build dependencies are separate from fm11-emulator's.

```sh
# Run inside an appropriately prepared MAME source checkout:
make TOOLS=1 EMULATOR=0 USE_QTDEBUG=0 REGENIE=1 -j"$(nproc)"
export FM11_UNIDASM="/absolute/path/to/built/unidasm"
```

The build command disables the Qt debugger and forces project-file
regeneration. If stale build files still cause Qt errors, run
`make clean` and repeat the command. See the
[NEC 8080 patch build guide](../tools/mame/README.md) for details.

Verify the path with `"$FM11_UNIDASM" -arch z80` (this command displays
usage because an input file is required).

The monitor keeps its `dis`/`u` interface and invokes
`tools/disassemble.py` only on demand. The Python adapter sends the
side-effect-free memory snapshot to MAME `unidasm` using binary stdin.
The adapter has no local disassembler opcode tables. The external
MAME disassembler source is not vendored into this repository. `FM11_UNIDASM` can override the
executable path, including a custom MAME build.

CPU mapping (MAME's architecture identifiers):

- MC6809: `m6809`
- HD6309: `hd6309`
- Z80: `z80`
- 8088: `x86_16` (16-bit x86 decoding; instruction legality on an
  original 8088 is not verified by this general-purpose mode)
- V20 native mode: `nec`
- V20 8080 emulation mode: `nec80` (optional patched unidasm)

## Disassembly behavior and regression checks

The monitor captures at most `16 * COUNT` bytes, wrapping the selected
CPU's visible address space at 64 KiB for 6809/6309/Z80 and 1 MiB for
8088/V20. The external MAME backend remains the sole instruction decoder.
A disassembly listing is linear from the requested address: a jump does
not cause `dis` to follow its target, so subsequent data may appear as
instructions. Stepping is distinct and executes a guest instruction.

The adapter converts the monitor's instruction count into a bounded
byte-span for `unidasm -count`, because MAME's `-count` argument counts
PC units rather than decoded instructions. It then limits the output
to the requested number of instructions. MAME's original mnemonics and
operand formatting are preserved. Guest memory is not modified.

Tests now cover: 6809 indexed addressing and page-10 opcodes; HD6309
LDQ/TFM/BITMD; Z80 CB/ED/DD-CB prefixes; 8088 ModR/M and segment
overrides; V20 native mode and V20/8080 jump sequences; V20 CALLN/RETEM;
20-bit address labels, the 64-instruction limit, and next-instruction
display after `step`. The unidasm integration checks do not implement
CPU opcode decoding locally.

V20 8080-mode disassembly requires an external unidasm build that
supports the nec80 architecture. Apply the optional BSD-3-Clause
[patch for MAME 0.285](../tools/mame/README.md) and build unidasm
as described there. To require this optional integration check, set
`FM11_REQUIRE_NEC80=1`; the test fails if nec80 is unavailable.

```sh
export FM11_UNIDASM=/absolute/path/to/nec80-enabled/unidasm
export FM11_REQUIRE_NEC80=1
cmake --build build
ctest --test-dir build -R 'unidasm_|debug_monitor' --output-on-failure
ctest --test-dir build --output-on-failure
```

For V20 CP/M-80 images that map 8080 address DC00 into physical
address 1DC00, use `cpu main8088`, then `b 1DC00` to stop on that
physical address. A displayed instruction's address is the physical
address; `JMP $DF5C` still names the 8080 logical jump destination.
This particular memory mapping must not be assumed for other guest
configurations.

For automated verification, `unidasm_adapter` uses a mocked external
process and has no MAME dependency. `unidasm_live` checks the installed
MAME decoders for all CPU modes and skips tests if the required binary
is absent (or the NEC extension is absent unless explicitly required).
`debug_monitor` checks the output after `step` and `dis` when MAME is
installed and validates the missing-tool error otherwise. Neither Python
nor MAME is needed for the core emulator's normal execution.

Stage 3-C-A: read-only machine/board diagnostics (in progress)

`info machine` pauses guest workers, then displays per-board information
using existing getters only. It does not read live device I/O ports or
acknowledge IRQs. It includes installed memory size, active CPU board,
6809 IRQ/FDC state and counters, 8088 PIC/DMA masks, and Z80 RAM bank.

`info io FDXX` displays the 6809 board's cumulative read/write
counters and the last written value for the named FDxx register. It
does not return or consume the device's *current* register value.
This is intentionally limited to the 6809 board's existing counters,
not a universal I/O trace. For example:

```text
fm11[main6809]> info machine
fm11[main6809]> info io FD06
```

Stage 3-C-B: CPU and physical-memory watchpoints

The `w`, `wl`, and `wc` commands use optional access observers on the
6809, Z80 and 8088/V20 memory bus entry points. Read and write bitmaps
are per target. The worker only sets an atomic event when an access
matches; the SDL thread pauses workers and formats the event afterward.
Execution occurs through the watched instruction, so a watchpoint
stops *after* the reported memory access rather than before it.

```text
fm11[main8088]> w rw 1DC00
fm11[main8088]> wl
fm11[main8088]> c
Watchpoint: main8088 write 1DC00 value=C3
fm11[main8088]> wc 1DC00
```

6809, Z80, and display-sub-CPU (`sub`) watchpoint addresses are
16-bit **CPU-visible logical** addresses, including memory-mapped I/O addresses read/written through
their CPU memory access entry points. Z80 IN/OUT instructions use a
separate I/O port path and are not included. The 8088/V20 watchpoint
addresses are 20-bit bus addresses; for the current V20 CP/M-80 memory
layout, 8080 logical DC00 maps to physical 1DC00.

The regular debugger `x`/`dis` inspection uses peek methods and
does not trigger a watchpoint or consume I/O input. A `read` watchpoint
can also match instruction fetch bytes when they travel through the
CPU's ordinary memory read entry point. Watchpoints monitor bus
access attempts, including writes that hardware may discard.

The additional `wp` command watches the **6809 board's 20-bit
physical memory accessor**. It can capture FDD/HDD DMA paths that go
through `readPhysical`/`writePhysical`, independently of the
CPU-visible 16-bit MMU address. The event is labeled `physical`:
this does not prove the access came from DMA; the 6809's 7C00-window
CPU accesses also use these physical methods. For example:

```text
wp rw 2DC00
wl
wpc 2DC00
```

The display sub-CPU is observed at its `GetMemByte`/`SetMemByte`
entry points; debugger inspection and host display rendering do not
trigger these CPU-specific watchpoints.

**Scope limits:** 8088/V20 DMA accesses use the shared bus and may
trigger a `main8088` watchpoint, without identifying the DMA channel.
6809 DMA transfers are visible through `wp` only when they use the
instrumented physical memory methods. Fast mapped host-pointer RAM
accesses or writes performed by other devices outside these APIs
are not claimed to be globally traced. Shared RAM access is attributed
to the observed board/access path, not automatically to a bus master.
Port-based I/O on Z80 and 8088/V20 is not covered by memory watchpoints.
At present the report identifies the accessed byte, not the precise
instruction PC or DMA channel that initiated it.

Stage 3-C regression checks:

The `debug_monitor` CTest exercises 6809 FDxx register reads/writes,
8088/V20 full-width I/O ports, Z80 `IN`/`OUT` ports, and the distinction
between Z80 port `20` and Z80 memory-mapped `FD20`. It also asserts a
single underlying I/O read per observed access, that clearing the
watchpoint disables further notifications, and that the I/O watchpoint
namespace does not overlap memory watchpoints.

```sh
git pull
cmake --build build
ctest --test-dir build -R debug_monitor --output-on-failure
ctest --test-dir build --output-on-failure
```

Stage 3-C-C: I/O watchpoints

`wi r|w|rw PORT`, `wil`, and `wic [PORT]` independently monitor bus-I/O
accesses. These use separate, byte-addressed atomic bitmaps and the same
post-access stop mechanism as memory watchpoints.

- `main6809` (MC6809/HD6309): FD00–FDFF only, including MMU control
  registers accessed via `readIo`/`writeIo`. The I/O observer reads
  the value already returned by the device; it never reads the device
  a second time (important for interrupt-acknowledging registers).
- `main8088` (8088/V20): 0000–FFFF I/O ports, including the card PIC,
  8237 DMA controller, and FM-11 FDxx peripheral ports.
- `z80`: 00–FF Z80 `IN`/`OUT` ports. The hardware's separate
  `FCxx`/`FDxx` memory-mapped I/O accesses are NOT treated as
  Z80 port accesses. Continue to use `w` for the CPU's memory-mapped
  accesses.
- `sub`: there is no separate x86/Z80-style port space; use `w`
  for sub-CPU memory-mapped I/O such as AFE0–AFEF.

Example:

```text
fm11[main6809]> wi rw FD06
fm11[main6809]> wil
fm11[main6809]> c
I/O watchpoint: main6809 read port=FD06 value=... path=6809-board-I/O
fm11[main6809]> wic FD06
```

The `path=` field names the entry point that actually recorded the
transaction. **It does not claim that a particular instruction or DMA
channel initiated the transaction.** Main8088 bus-level I/O may also be
called by another device/host path. CPU memory watchpoints and I/O
watchpoints are independent. An I/O-mapped memory access can trigger
both when both are armed; only the first event is latched and reported
on a given stop.

Watchpoints report the address/port, transfer value, direction, and
observable access path, but not yet the initiating PC, DMA channel,
or a global total order of simultaneous CPU/sub-CPU accesses. Such
source attribution would require explicit per-instruction/DMA context
propagation through every hardware path. The high-frequency execution
path performs no string formatting or heap allocation to test the
atomic watch bits. Memory and I/O observers are absent from normal
operation without `--monitor` and do not poll memory.


Input editing uses the terminal's
canonical/echo mode initially; history and Tab completion can be
added independently with libedit. Existing --trace-* output does not
become part of the monitor session log.
