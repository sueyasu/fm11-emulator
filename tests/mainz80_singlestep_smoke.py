#!/usr/bin/env python3
"""Exercise JSON packing, actual CPU execution and negative results offline."""
import copy
import json
import subprocess
import sys
import tempfile
from pathlib import Path

base = dict(pc=0x1000, sp=0x8000, a=0x12, f=0x34, b=0x56, c=0x78,
            d=0x9a, e=0xbc, h=0xde, l=0xf0, ix=1, iy=2, i=0x20, r=0,
            af_=0x1234, bc_=0x4567, de_=0x89ab, hl_=0xcdef,
            wz=0, im=1, iff1=1, iff2=0, ei=0, p=0, q=0)
def case(code, changes, cycles, ports=(), extra=(), final_extra=None):
    initial = dict(base, ram=[[0x1000+i, b] for i,b in enumerate(code)]+list(extra))
    final = dict(initial, pc=0x1000+len(code), r=1, **{})
    final.update(changes)
    if final_extra is not None:
        final["ram"] = [[0x1000+i,b] for i,b in enumerate(code)]+list(final_extra)
    return dict(name="local smoke", initial=initial, final=final,
                cycles=cycles, ports=list(ports))
fetch = [[0x1000,None,"----"], [0x1000,None,"r-m-"]]
def m1(op):
    return fetch+[[0x2000,op,"----"],[0x2000,None,"----"]]
def operand(a,v):
    return [[a,None,"----"],[a,None,"r-m-"],[a,v,"----"]]
nop=case([0],{},m1(0))
load=case([0x3e,0x42],dict(a=0x42),m1(0x3e)+operand(0x1001,0x42))
inp=case([0xdb,0x56],dict(a=0x77,wz=0x1257),
         m1(0xdb)+operand(0x1001,0x56)+
         [[0x1256,None,"----"],[0x1256,None,"----"],
          [0x1256,None,"r--i"],[0x1256,0x77,"----"]],
         [[0x1256,0x77,"r"]])
store=case([0x32,0x00,0x40],dict(wz=0x1201),
           m1(0x32)+operand(0x1001,0)+operand(0x1002,0x40)+
           [[0x4000,None,"----"],[0x4000,0x12,"-wm-"],[0x4000,None,"----"]],
           extra=[[0x4000,0]],final_extra=[[0x4000,0x12]])
halt=case([0x76],{},m1(0x76))
scf=case([0x37],dict(f=0x25,q=0x25),m1(0x37))
scf["initial"].update(a=0,f=0x24,q=0)
scf["final"]["a"]=0
scf2=copy.deepcopy(scf)
scf2["initial"]["q"]=0x24
scf2["final"].update(f=0x05,q=0x05)
prefix=case([0xdd,0x37],dict(a=0,f=0x25,q=0x25,r=2),
            m1(0xdd)+[[0x1001,None,"----"],[0x1001,None,"r-m-"],
                       [0x2001,0x37,"----"],[0x2001,None,"----"]])
prefix["initial"].update(a=0,f=0x24,q=0x24)

with tempfile.TemporaryDirectory() as tmp:
    p=Path(tmp)/"smoke.json"
    p.write_text(json.dumps([nop,load,inp,store,halt,scf,scf2,prefix]),encoding="utf-8")
    cmd=[sys.executable,str(Path(__file__).with_name("run_z80_singlestep.py")),
         "--data-dir",tmp,"--runner",sys.argv[1],"--all","--limit","0"]
    result=subprocess.run(cmd,text=True,capture_output=True)
    print(result.stdout,result.stderr,end="")
    if result.returncode or "TOTAL=8 PASS=8 FAIL=0" not in result.stdout:
        sys.exit(1)
    bad=copy.deepcopy(nop)
    bad["final"]["a"] ^= 1
    p.write_text(json.dumps([bad]),encoding="utf-8")
    result=subprocess.run(cmd,text=True,capture_output=True)
    print(result.stdout,result.stderr,end="")
    sys.exit(0 if result.returncode==1 and "TOTAL=1 PASS=0 FAIL=1 REG=1" in result.stdout else 1)
