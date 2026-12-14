#!/usr/bin/env python3
"""Verify the final deb, independently of the staging/packaging script."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile

ROOT=Path(__file__).resolve().parents[1]
NOTICE=Path("usr/share/licenses/fm11emu")
ROM=Path("usr/share/fm11emu/roms")
ROMS={"boot6809.bin":4096,"boot8088.bin":4096,"display6809.bin":20480,
      "display6309.bin":20480,"ank.bin":4096,"kanji.bin":131072,"kanji2.bin":131072}

def require(condition,message):
    if not condition:
        raise ValueError(message)

def sha(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def verify(root):
    manifest=json.loads((root/NOTICE/"payload-manifest.json").read_text())
    require(manifest["schema"]==1 and not manifest["unresolved"],"invalid or unresolved manifest")
    actual={}
    elfs=[]
    for path in sorted(root.rglob("*")):
        rel=path.relative_to(root).as_posix()
        if path.is_symlink():
            raise ValueError("unexpected symlink: "+rel)
        if path.is_dir():
            continue
        require(path.is_file(),"unexpected nonregular file: "+rel)
        if rel==(NOTICE/"payload-manifest.json").as_posix():
            continue
        actual[rel]={"path":rel,"bytes":path.stat().st_size,"sha256":sha(path)}
        with path.open("rb") as stream:
            if stream.read(4)==b"\x7fELF":
                elfs.append(rel)
    entries=manifest["files"]
    expected={row["path"]:row for row in entries}
    require(len(expected)==len(entries),"duplicate manifest path")
    require(actual==expected,"payload files or hashes differ from manifest: "+
            ", ".join(sorted(k for k in actual.keys()|expected.keys()
                             if actual.get(k)!=expected.get(k))))
    require(elfs==["usr/bin/fm11-sdl"],"unexpected ELF payload: "+str(elfs))
    require({p.name for p in (root/ROM).iterdir()}==set(ROMS),"unexpected ROM set")
    for name,size in ROMS.items():
        require((root/ROM/name).stat().st_size==size,"wrong ROM size: "+name)
    required=[
        "usr/bin/fm11-sdl","usr/share/applications/fm11emu.desktop",
        "usr/share/icons/hicolor/scalable/apps/fm11emu.svg",
        "usr/share/fm11emu/config/fm11emu.conf.example",
        "usr/share/fm11emu/config/fm11bs.conf.example",
        "usr/share/fm11emu/tools/disassemble.py",
        "usr/share/locale/en/LC_MESSAGES/fm11emu.mo",
        "usr/share/locale/ja/LC_MESSAGES/fm11emu.mo",
        "usr/share/doc/fm11-emulator/copyright",
        "usr/share/doc/fm11-emulator/README.Debian",
    ]
    required += [str(NOTICE/name) for name in (
        "LICENSE","mame6x09-LICENSE","chips-z80-notice.h",
        "static/fm11_imgui/LICENSE.txt","static/fm11_imgui/imgui_draw.cpp",
        "static/fm11_imgui/imstb_rectpack.h","static/fm11_imgui/imstb_textedit.h",
        "static/fm11_imgui/imstb_truetype.h","static/fm11_file_dialog/LICENSE",
        "fonts/font-release-provenance.json")]
    for name in required:
        require(name in actual and actual[name]["bytes"]>0,"missing/empty "+name)
    allowed=set(required)|{str(ROM/name) for name in ROMS}
    fonts=root/NOTICE/"fonts"
    prov=json.loads((fonts/"font-release-provenance.json").read_text())
    require(prov["schema"]==1,"unknown font provenance schema")
    require(set(prov["build"]["outputs"])=={"ank.bin","kanji.bin","kanji2.bin"},
            "wrong font output set")
    for name,row in prov["build"]["outputs"].items():
        require(sha(root/ROM/name)==row["sha256"] and ROMS[name]==row["bytes"],
                "font ROM provenance mismatch: "+name)
    require(set(prov["sources"])=={"shinonome_ank","shinonome_kanji","unscii","k8x12"},
            "wrong font source set")
    for key,row in prov["sources"].items():
        require(row["notices"],"missing font notices: "+key)
        for notice in row["notices"]:
            rel=Path(notice["file"])
            require(not rel.is_absolute() and ".." not in rel.parts and rel.parts[0]==key,
                    "invalid font notice path")
            path=fonts/rel
            require(sha(path)==notice["sha256"],"font notice mismatch: "+str(rel))
            allowed.add(path.relative_to(root).as_posix())
    require(set(actual)==allowed,"unexpected release files: "+str(sorted(set(actual)-allowed)))
    for name in ("fm11_imgui","fm11_file_dialog"):
        require(re.fullmatch("[0-9a-f]{40}",manifest["static"][name]["commit"]),
                "missing static source commit: "+name)
    binary=root/"usr/bin/fm11-sdl"
    require(os.access(binary,os.X_OK),"emulator not executable")
    require(binary.read_bytes()[:6]==b"\x7fELF\x02\x01","not ELF64 little endian")
    require(int.from_bytes(binary.read_bytes()[18:20],"little")==62,"not x86-64")
    dynamic=subprocess.check_output(["readelf","-d",str(binary)],text=True)
    require("(NEEDED)" in dynamic,"expected native dynamic dependencies")
    require("(RPATH)" not in dynamic and "(RUNPATH)" not in dynamic,"unexpected runtime search path")
    print("PASS: extracted payload, ROM sizes, font hashes, notices and ELF checks")
    return binary

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("deb",type=Path)
    p.add_argument("--smoke",action="store_true",help="run extracted binary on its target Ubuntu release")
    a=p.parse_args()
    deb=a.deb.resolve()
    try:
        def field(name):
            return subprocess.check_output(["dpkg-deb","-f",str(deb),name],text=True).strip()
        require(field("Package")=="fm11-emulator","wrong package name")
        require(field("Architecture")=="amd64","wrong architecture")
        version=field("Version")
        match=re.fullmatch(r"[0-9][0-9A-Za-z.+~]*-[1-9][0-9]*~ubuntu(24\.04|26\.04)",version)
        require(match is not None,"missing or invalid Ubuntu release suffix")
        target=match.group(1)
        if a.smoke:
            host=dict(line.split("=",1) for line in Path("/etc/os-release").read_text().splitlines()
                      if "=" in line and not line.startswith("#"))
            require(host.get("ID","").strip('"')=="ubuntu" and
                    host.get("VERSION_ID","").strip('"')==target,
                    "smoke test must run on the target Ubuntu "+target)
        deps=field("Depends")
        for name in ("libc6","libstdc++6","python3"):
            require(re.search(r"(?:^|,\s*)"+re.escape(name)+r"(?:\s|,|$)",deps),
                    "missing dependency: "+name)
        # SDL2 may be supplied by the native library or SDL2 compatibility
        # packages. dpkg-shlibdeps determines the actual dependency.
        require(re.search(r"(?:^|[,|]\s*)(?:libsdl2-2\.0-0|libsdl2-compat(?:-0)?)(?=\s|[,|]|$)",deps),
                "missing SDL2 runtime dependency")
        with tempfile.TemporaryDirectory(prefix="fm11-release-check-") as tmp:
            root=Path(tmp)/"payload"
            subprocess.run(["dpkg-deb","-x",str(deb),str(root)],check=True)
            binary=verify(root)
            require(f"Native Ubuntu {target} package." in
                    (root/"usr/share/doc/fm11-emulator/README.Debian").read_text(),
                    "package documentation target mismatch")
            if a.smoke:
                env=dict(os.environ)
                env.pop("LD_LIBRARY_PATH",None)
                env.pop("LD_PRELOAD",None)
                env["XDG_CONFIG_HOME"]=str(Path(tmp)/"config")
                subprocess.run([str(binary),"--help"],cwd=tmp,env=env,check=True,
                               stdout=subprocess.DEVNULL,timeout=15)
                subprocess.run([sys.executable,str(ROOT/"tests/sdl_no_gui_integration.py"),
                                str(binary)],cwd=tmp,env=env,check=True,timeout=90)
                # Reproduce a first-run preference-only save from an unrelated cwd.
                cfg=Path(env["XDG_CONFIG_HOME"])/"fm11emu/fm11emu.conf"
                cfg.parent.mkdir(parents=True,exist_ok=True)
                cfg.write_text("[display]\nscale = 2\n",encoding="ascii")
                subprocess.run([str(binary),"--no-gui","--config",str(cfg),
                                "--run-for-ms","180"],cwd=tmp,env=env,check=True,timeout=15)
                print("PASS: extracted executable help, headless regression and partial config")
        print("Package:",deb.name)
        print("SHA256:",sha(deb))
        print("Depends:",deps)
    except (OSError,ValueError,KeyError,TypeError,subprocess.SubprocessError) as exc:
        p.exit(1,"FAIL: "+str(exc)+"\n")

if __name__=="__main__":
    main()
