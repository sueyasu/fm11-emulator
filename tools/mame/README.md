# MAME unidasm: NEC V20/V30 8080 mode

The optional `unidasm-nec80.patch` exposes MAME's existing
`nec_disassembler::dis80` through a new `nec80` architecture.
It adds seven lines to `src/tools/unidasm.cpp`; no decoder is copied
into FM-11 Emulator.

## Pinned upstream

- MAME 0.285 (tag `mame0285`)
- Commit: `f379cd060ac3b2bd567ebbd0957aed059d6895ff`
- Original unidasm.cpp Git blob: `ded12f49f090553057f89cf39ac31769e92b91ce`
- [Original source and license header](https://github.com/mamedev/mame/blob/f379cd060ac3b2bd567ebbd0957aed059d6895ff/src/tools/unidasm.cpp)
- [NEC disassembler](https://github.com/mamedev/mame/blob/f379cd060ac3b2bd567ebbd0957aed059d6895ff/src/devices/cpu/nec/necdasm.cpp)

The upstream unidasm.cpp header identifies Aaron Giles and BSD-3-Clause.
The patch and its upstream context are provided under BSD-3-Clause;
see [LICENSE](LICENSE). This is not a license for the entire MAME tool
or for other MAME files. The unidasm executable is not bundled in the
FM-11 Emulator deb package.

The patch was rebased against the pinned source and its exact hunk
context was checked. Other MAME versions may need adjustment.

## Build

Install MAME's build dependencies according to the
[official instructions](https://docs.mamedev.org/initialsetup/compilingmame.html).
From the FM-11 Emulator repository root:

```sh
FM11_ROOT="$PWD"
git clone --branch mame0285 --depth 1 https://github.com/mamedev/mame.git ../mame-0285
cd ../mame-0285
git rev-parse HEAD
git apply --check "$FM11_ROOT/tools/mame/unidasm-nec80.patch"
git apply "$FM11_ROOT/tools/mame/unidasm-nec80.patch"
make TOOLS=1 EMULATOR=0 USE_QTDEBUG=0 REGENIE=1 -j"$(nproc)"
export FM11_UNIDASM="$PWD/unidasm"
```

The command disables the unnecessary Qt debugger and regenerates the
build project files. Qt development packages are not needed for this
configuration. If stale generated build files still cause Qt compilation
errors, run `make clean` and repeat the build command; this preserves the
applied source patch.

Check that the printed HEAD matches the pinned commit above. If your
build places unidasm elsewhere, set FM11_UNIDASM to its actual path.
Test the architecture with an 8080 JMP instruction:

```sh
printf '\\xc3\\x5c\\xdf' | "$FM11_UNIDASM" - -arch nec80 -basepc 1dc00 -count 3
```

Expect a JMP to DF5C at physical address 1DC00 (case and formatting may
vary). From the FM-11 Emulator repository, with a test-enabled build:

```sh
cd "$FM11_ROOT"
FM11_REQUIRE_NEC80=1 ctest --test-dir build -R 'unidasm_|debug_monitor' --output-on-failure
```

See [the monitor guide](../../docs/stage3-monitor.md).
