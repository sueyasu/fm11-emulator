#!/usr/bin/env python3
"""Build a native Ubuntu 24.04 or 26.04 amd64 binary package from a release build."""
import argparse
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
from release_inventory import inventory

ROOT=Path(__file__).resolve().parents[1]
ROMS={"boot6809.bin":4096,"boot8088.bin":4096,"display6809.bin":20480,
      "display6309.bin":20480,"ank.bin":4096,"kanji.bin":131072,"kanji2.bin":131072}

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--build",type=Path,default=ROOT/"build-release")
    p.add_argument("--version",required=True,help="upstream release version, e.g. 0.4")
    p.add_argument("--revision",type=int,default=1,help="positive packaging revision (default: 1)")
    p.add_argument("--output",type=Path,help="output .deb path")
    p.add_argument("--font-sources",type=Path,default=ROOT/"fonts/font-sources.json")
    a=p.parse_args()
    env=dict(os.environ,LC_ALL="C")
    env.pop("LD_LIBRARY_PATH",None)
    def run(args,**kwargs):
        return subprocess.run(args,env=env,check=True,**kwargs)
    os_release=dict(line.split("=",1) for line in Path("/etc/os-release").read_text().splitlines()
                    if "=" in line and not line.startswith("#"))
    ubuntu_version=os_release.get("VERSION_ID","").strip('"')
    if os_release.get("ID","").strip('"')!="ubuntu" or ubuntu_version not in ("24.04","26.04"):
        p.error("build the package on Ubuntu 24.04 or 26.04")
    if a.revision<1:
        p.error("--revision must be positive")
    for tool in ("dpkg","dpkg-deb","dpkg-shlibdeps","readelf","cmake"):
        if not shutil.which(tool):
            p.error("missing tool: "+tool)
    if run(["dpkg","--print-architecture"],capture_output=True,text=True).stdout.strip()!="amd64":
        p.error("only amd64 is supported")
    if not re.fullmatch(r"[0-9][0-9A-Za-z.+~]*",a.version):
        p.error("use an upstream version without an epoch or packaging revision")
    package_version=f"{a.version}-{a.revision}~ubuntu{ubuntu_version}"
    run(["dpkg","--validate-version",package_version])
    build=a.build.resolve()
    output=(a.output or build/f"fm11-emulator_{package_version}_amd64.deb").resolve()
    if output.exists() or output.suffix!=".deb":
        p.error("output must be a new .deb file")
    run(["python3",str(ROOT/"tests/check_release_build.py"),str(build),"--built"])
    for name,size in ROMS.items():
        path=build/"roms/compatible"/name
        if not path.is_file() or path.stat().st_size!=size:
            p.error(f"missing or invalid ROM: {path}")
    output.parent.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="fm11-deb-",dir=output.parent) as tmp:
        work=Path(tmp)
        root=work/"payload"
        root.mkdir()
        subprocess.run(["cmake","--install",str(build),"--prefix","/usr"],
                       env=dict(env,DESTDIR=str(root)),check=True)
        for name,size in ROMS.items():
            if (root/"usr/share/fm11emu/roms"/name).stat().st_size!=size:
                raise RuntimeError("staging failed: "+name)
        notices=root/"usr/share/licenses/fm11emu"
        run(["python3",str(ROOT/"tools/verify_font_release.py"),
             "--manifest",str(build/"roms/compatible/font-provenance.json"),
             "--rom-dir",str(root/"usr/share/fm11emu/roms"),
             "--sources",str(a.font_sources.resolve()),"--output",str(notices/"fonts")])
        binary=root/"usr/bin/fm11-sdl"
        # Resolve actual ELF dependencies against Ubuntu package metadata.
        debian=work/"debian"
        debian.mkdir()
        (debian/"control").write_text(
            "Source: fm11-emulator\nSection: otherosfs\nPriority: optional\n"
            "Maintainer: FM-11 Emulator maintainers <fm11-emulator@users.noreply.github.com>\n\n"
            "Package: fm11-emulator\nArchitecture: amd64\n"
            "Description: Fujitsu FM-11 emulator\n")
        result=run(["dpkg-shlibdeps","-O","-e"+str(binary)],cwd=work,
                   capture_output=True,text=True)
        if result.stderr:
            print(result.stderr,end="")
        deps=next((line.split("=",1)[1] for line in result.stdout.splitlines()
                   if line.startswith("shlibs:Depends=")),"")
        if not deps:
            p.error("dpkg-shlibdeps returned no dependencies")
        # Python is used by the optional disassembly adapter; OpenGL is
        # loaded at runtime rather than necessarily appearing in DT_NEEDED.
        depends=deps+", python3"
        doc=root/"usr/share/doc/fm11-emulator"
        doc.mkdir(parents=True,exist_ok=True)
        shutil.copyfile(notices/"LICENSE",doc/"copyright")
        (doc/"README.Debian").write_text(
            f"Native Ubuntu {ubuntu_version} package. System shared libraries are not bundled.\n"
            "Additional third-party notices: /usr/share/licenses/fm11emu/\n"
            "MAME unidasm is optional and is not included.\n")
        report=inventory(root,build,notices)
        if report["unresolved"]:
            raise SystemExit("\n".join(report["unresolved"]))
        control=root/"DEBIAN"
        control.mkdir()
        size=sum(x.stat().st_size for x in root.rglob("*") if x.is_file() and not x.is_symlink())
        (control/"control").write_text(
            f"Package: fm11-emulator\nVersion: {package_version}\nArchitecture: amd64\n"
            "Section: otherosfs\nPriority: optional\n"
            "Maintainer: FM-11 Emulator maintainers <fm11-emulator@users.noreply.github.com>\n"
            f"Installed-Size: {(size+1023)//1024}\nDepends: {depends}\n"
            "Recommends: libgl1, fonts-noto-cjk\n"
            "Homepage: https://github.com/sueyasu/fm11-emulator\n"
            "Description: Fujitsu FM-11 emulator\n"
            " Emulator with compatible firmware and SDL2 graphical frontend.\n")
        run(["dpkg-deb","--root-owner-group","--build",str(root),str(work/"package.deb")])
        shutil.move(work/"package.deb",output)
    print("Created:",output)
    print("Depends:",depends)

if __name__=="__main__":
    main()
