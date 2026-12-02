# SPDX-License-Identifier: MIT
import pathlib
import re
import subprocess
import sys

generator, source, output = map(pathlib.Path, sys.argv[1:])
if source.name not in ("m6809.lst", "hd6309.lst"):
    raise ValueError("unknown CPU decoder: " + source.name)
result = subprocess.run([sys.executable, str(generator), str(source)],
                        check=True, stdout=subprocess.PIPE)
# MC6809 uses a local continuation gate; HD6309 retains the upstream
# return-based dispatch. Keep upstream generator and opcode tables untouched.
# Every generated MC6809
# void return (including a budget yield) reaches the same continuation
# gate formerly in Six09Engine::step. No new instruction is dispatched
# after a completed boundary. Exiting the switch also destroys any
# block-local automatic variables, just as returning from it did.
generated = result.stdout.decode("utf-8")
if source.name == "m6809.lst":
    generated, count = re.subn(r"\breturn;", "goto fm11_dispatch_exit;", generated)
    if count == 0:
        raise RuntimeError("decoder contains no continuation exits")
output.write_bytes(generated.encode("utf-8"))
