#!/usr/bin/env python3
"""Verify generated font ROMs and gather exact input notices for packaging."""
import argparse
import hashlib
import json
import shutil
from pathlib import Path

SIZES = {"ank.bin":4096,"kanji.bin":131072,"kanji2.bin":131072}
KEYS = ("shinonome_ank","shinonome_kanji","unscii","k8x12")

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def verify(path, expected, size=None):
    if size is not None and path.stat().st_size != size:
        raise ValueError(f"{path}: wrong size")
    if digest(path) != expected:
        raise ValueError(f"{path}: SHA-256 mismatch")

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--manifest",type=Path,required=True)
    p.add_argument("--rom-dir",type=Path,required=True)
    p.add_argument("--sources",type=Path,required=True,
                   help="JSON source metadata and notice paths; see FONTS.md")
    p.add_argument("--output",type=Path,required=True,
                   help="new directory for reviewed manifest and notices")
    a = p.parse_args()
    try:
        manifest = json.loads(a.manifest.read_text())
        sources = json.loads(a.sources.read_text())
        root = Path(__file__).resolve().parent
        verify(root/"make_compatible_font_roms.py",manifest["generator_sha256"])
        verify(root/"fm11_kanji2_address.py",manifest["mapping_sha256"])
        if set(manifest["inputs"]) != set(KEYS) or set(sources) != set(KEYS):
            raise ValueError("expected exactly four font input entries")
        if set(manifest["outputs"]) != set(SIZES):
            raise ValueError("unexpected ROM output set")
        report = {"schema":1,"build":manifest,"sources":{}}
        copies = []
        for key in KEYS:
            src = sources[key]
            for field in ("version","url","file"):
                if not isinstance(src[field],str) or not src[field].strip():
                    raise ValueError(f"{key}: missing {field}")
            if src["version"].startswith("REPLACE_"):
                raise ValueError(f"{key}: replace example version")
            if not src["url"].startswith("https://"):
                raise ValueError(f"{key}: expected HTTPS source URL")
            path = a.sources.parent / src["file"]
            verify(path,manifest["inputs"][key]["sha256"])
            if "sha256" in src:
                verify(path,src["sha256"])
            if key == "unscii" and ("full" in path.name.casefold() or
                                    "full" in src["version"].casefold()):
                raise ValueError("UNSCII full variant not accepted")
            notices = src["notices"]
            if not isinstance(notices,list) or not notices:
                raise ValueError(f"{key}: provide upstream notices")
            recorded = []
            for i, name in enumerate(notices):
                notice = a.sources.parent / name
                if not notice.is_file() or not notice.stat().st_size:
                    raise ValueError(f"{key}: missing/empty notice {notice}")
                dest = f"{key}/{i+1:02d}-{notice.name}"
                recorded.append({"file":dest,"sha256":digest(notice)})
                copies.append((notice,dest))
            report["sources"][key] = {"version":src["version"],"url":src["url"],
                "filename":path.name,"sha256":digest(path),"notices":recorded,
                "version_evidence":src.get("version_evidence","not recorded")}
        for name,size in SIZES.items():
            record = manifest["outputs"][name]
            if record["bytes"] != size:
                raise ValueError(f"{name}: manifest size mismatch")
            verify(a.rom_dir/name,record["sha256"],size)
        a.output.mkdir(parents=True,exist_ok=False)
        for source,dest in copies:
            path = a.output/dest
            path.parent.mkdir(parents=True,exist_ok=True)
            shutil.copyfile(source,path)
        (a.output/"font-release-provenance.json").write_text(
            json.dumps(report,indent=2)+"\n",encoding="utf-8")
    except (OSError,ValueError,KeyError,TypeError) as e:
        p.error(str(e))
    print("PASS: input and output hashes match; notices collected.")
    print("Source identity and license applicability require human review.")

if __name__ == "__main__":
    main()
