# RE-1B: Z80 single-step conformance

Use [SingleStepTests/z80](https://github.com/SingleStepTests/z80), v1.
These MIT-licensed tests were generated from an emulator derived from
Ares, not captured from hardware. External data are not vendored.

```sh
cmake -S . -B build -DFM11_BUILD_TESTS=ON
cmake --build build -j"$(nproc)"
ctest --test-dir build -R mainz80_singlestep_smoke --output-on-failure
git clone --filter=blob:none --sparse https://github.com/SingleStepTests/z80 external/z80-tests
git -C external/z80-tests sparse-checkout set v1
python3 tests/run_z80_singlestep.py --opcode 00 --limit 100
python3 tests/run_z80_singlestep.py --opcode "ed b0" --limit 0
python3 tests/run_z80_singlestep.py --all --limit 0 > /tmp/z80-sst.log
```

The native runner uses Z80Core::executeInstruction, the actual production
adapter, with isolated 64 KiB RAM and full 16-bit port callbacks.
The Python wrapper reads the JSON files, including names with spaces,
and passes a binary stream to the executable. --limit 0 means all cases.
--fail-fast stops after the first failing file. Exit codes: 0 all pass,
1 comparison failures, 2 input/runner errors. Case indexes are zero-based.
The summary counts failing cases in each category (categories can overlap);
REG includes WZ; FLAGS compares all eight flag bits. BUS checks the order,
address, data and direction of each memory/port request, normalized from
the reference's simplified one-pulse-per-request trace. TSTATE compares
the total number of T-states, not individual pin transitions. RAM checks
listed final bytes and unexpected changed writes. A block repeat is one
iteration, as in the reference. HALT PC is normalized to the reference's
post-opcode convention. No instruction families or flag bits are masked.

Q is loaded and compared (Q counter) after RE-1C. P is not loaded/compared. EI delay is not loaded/compared
(no external interrupt is injected by this suite); existing interrupt
regressions remain necessary. Full per-T-state pin comparison, including
refresh and idle bus values, is not implemented here. The runner reports
behavioral mismatches rather than declaring them upstream core bugs.
The offline smoke tests cover NOP, LD A,n, IN, memory store, HALT and a
deliberate negative result. RE-1C also adds SCF and prefixed SCF cases.
See RE-1C-Z80.md for the reported 1,604,000-case full-suite pass.
