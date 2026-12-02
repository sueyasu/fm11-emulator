#!/usr/bin/env python3
"""Static dispatch inventory; actual timing is tested by execution, not tables."""
import csv
import re
import sys
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]

def inventory(model):
    path=ROOT/'third_party/mame6x09/standalone'/('m6809.lst' if model=='6809' else 'hd6309.lst')
    page=0
    result=set()
    for line in path.read_text().splitlines():
        if line.startswith('DISPATCH10:'): page=0x1000
        elif line.startswith('DISPATCH11:'): page=0x1100
        elif re.match(r'^[A-Z][A-Z0-9_]*:',line) and line not in ('MAIN:','DISPATCH01:','EXECUTE01:'): break
        if '%ILLEGAL' in line or '%FREERUN' in line: continue
        for op in re.findall(r'case\s+0x([0-9a-fA-F]+):',line):
            if int(op,16) not in (0x10,0x11): result.add(page+int(op,16))
    return result

def main(model):
    manifest=ROOT/'tests/data'/('mc6809_reference.csv' if model=='6809' else 'hd6309_opcode_reference.csv')
    with manifest.open() as f:
        rows=list(csv.DictReader(l for l in f if not l.startswith('#')))
    expected={int(row['opcode'],16) for row in rows}
    # Prefix bytes are dispatch selectors, never standalone instructions.
    expected-={0x10,0x11}
    observed=inventory(model)
    missing=sorted(expected-observed)
    print(f'{model}: explicit decoder entries {len(observed)}, reference forms {len(expected)}, missing {len(missing)}')
    extra=sorted(observed-expected)
    if extra: print('Additional decoder entries:', ' '.join(f'{op:04X}' for op in extra))
    if missing: print('Missing:', ' '.join(f'{op:04X}' for op in missing))
    return bool(missing)
if __name__=='__main__':sys.exit(main(sys.argv[1]))
