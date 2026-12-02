#!/usr/bin/env python3
"""Inventory the native Debian payload; reject any bundled ELF dependency."""
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def run(*args):
    return subprocess.check_output(args,text=True,stderr=subprocess.STDOUT,
                                   env=dict(os.environ,LC_ALL="C")).strip()

def inventory(root, build, notices):
    report={"schema":1,"files":[],"elf":[],"unresolved":[]}
    unresolved=report["unresolved"]
    for path in sorted(root.rglob("*")):
        if path.is_symlink():
            if not path.exists() or not path.resolve().is_relative_to(root):
                unresolved.append("broken or escaping symlink: "+str(path.relative_to(root)))
            continue
        if not path.is_file():
            continue
        with path.open("rb") as stream:
            if stream.read(4)!=b"\x7fELF":
                continue
        rel=str(path.relative_to(root))
        report["elf"].append({"path":rel,"sha256":sha(path)})
        if rel!="usr/bin/fm11-sdl":
            unresolved.append("unexpected bundled ELF: "+rel)
    if len(report["elf"])!=1:
        unresolved.append("expected exactly one ELF executable")
    # Exact fetched sources of statically linked components, not web summaries.
    cache=(build/"CMakeCache.txt").read_text()
    if re.search(r"^FM11_SETTINGS_GUI:BOOL=ON$",cache,re.M):
        for name,license_name,extras in (
            ("fm11_imgui","LICENSE.txt",["imstb_textedit.h","imstb_truetype.h","imstb_rectpack.h","imgui_draw.cpp"]),
            ("fm11_file_dialog","LICENSE",[])):
            override=re.search(r"^FETCHCONTENT_SOURCE_DIR_"+name.upper()+r":PATH=(.+)$",cache,re.M)
            src=Path(override.group(1)) if override else build/"_deps"/(name+"-src")
            dest=notices/"static"/name
            dest.mkdir(parents=True,exist_ok=True)
            for filename in [license_name]+extras:
                if not (src/filename).is_file():
                    unresolved.append("missing static notice source: "+str(src/filename))
                else:
                    shutil.copyfile(src/filename,dest/filename)
            try:
                report.setdefault("static",{})[name]={"commit":run("git","-C",str(src),"rev-parse","HEAD")}
            except subprocess.CalledProcessError:
                unresolved.append("unknown static source commit: "+name)
    for path in sorted(root.rglob("*")):
        if path.is_symlink():
            report["files"].append({"path":str(path.relative_to(root)),"symlink":os.readlink(path)})
        elif path.is_file() and path!=notices/"payload-manifest.json":
            report["files"].append({"path":str(path.relative_to(root)),"bytes":path.stat().st_size,"sha256":sha(path)})
    (notices/"payload-manifest.json").write_text(json.dumps(report,indent=2)+"\n")
    return report
