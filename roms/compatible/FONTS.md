# Compatible font ROM generation (initial implementation)

Uses Python 3.10+ only. Obtain the original upstream fonts and their
license texts; no Fujitsu ROM image is used as input.

- Shinonome 8x16 JIS X 0201 and 16x16 JIS X 0208 Gothic BDF
  (shnm8x16r.bdf, shnmk16.bdf):
  https://github.com/code4fukui/shinonome-font
- UNSCII-16 (not full), fontfiles/unscii-16.hex:
  https://github.com/viznut/unscii
- k8x12 Unicode BDF:
  https://littlelimit.net/k8x12.htm

Run from the repository root:

```sh
python3 tools/make_compatible_font_roms.py \
  --shinonome-ank /path/to/shnm8x16r.bdf \
  --shinonome-kanji /path/to/shnmk16.bdf \
  --unscii /path/to/unscii-16.hex \
  --k8x12 /path/to/k8x12.bdf \
  --output build/roms/compatible
```

The ANK image is 4096 bytes; both Kanji banks are 131072 bytes.
ANK uses LSB-first raster bytes. Kanji uses MSB-first interleaved
left/right bytes. First-level placement follows the observed ROM
block organization; second-level placement uses the existing firmware
selector implementation. JIS78 code swaps and four relocated
variants are handled; minor historical glyph-form differences remain.
This is an initial generator: verify real font inputs and stock
display firmware before treating the images as release-ready.

Do not distribute generated ANK data without the original copyright
and license notices of all input fonts. The AN and K glyphs use native Shinonome 8x16 bitmaps, except for a
thin diagonal added to digit zero. No Terminus data or OFL dependency
remains. The generator remains MIT.

## Stock display ROM undefined-glyph marker

The stock subsystem treats a first 16-bit raster of 0001h as an
undefined character. A valid Shinonome glyph can have that raster
(e.g. JIS 213Fh, full-width slash). Both Kanji banks now clear that
single pixel in defined glyphs only, preserving the remaining 15
rasters. Unassigned slots retain sixteen 0001h rasters. The generator
validates every slot against the assigned-slot sets before writing ROMs.

## ANK data inside compatible display firmware

The assembler reserves EFE8h..EFEFh for `FM11ANK1` and EFF0h..FFEFh
for the 4096-byte raw ANK font. The emulator copies the configured
ANK image into that reserved ROM area on either display-ROM load or
ANK-ROM load; stock ROM without marker is unaffected. This preserves
the standard 20 KiB ROM size and makes the same data visible to the
sub CPU without additional hardware registers. For a physical ROM
image, insert the 4096-byte generated ank.bin at file offset 3FF0h
(e.g. `dd if=ank.bin of=display6809.bin bs=1 seek=16368 conv=notrunc`).
Keep the 8-byte marker and final vectors intact. Font files themselves
are not added to source control. Firmware performs raster conversion.

## Release provenance

Use the additional argument `--provenance build/roms/compatible/font-provenance.json`
when building release font ROMs. The JSON records SHA-256 of the four
input files, generator, address mapping helper and three outputs.
Keep actual upstream version/commit identifiers and complete notices
with these records. The filename rejection for UNSCII full variants
is a guard against accidental selection, not a license or content
check; verify the actual input file and hash. A manifest alone is
not permission to redistribute. Do not include original ROM inputs.

## Release input verification and notices

The original Shinonome LICENSE and AUTHORS are authoritative for the
font data, not the mirror's modern README.md summary. Regular UNSCII
is public domain; exclude the full variant. k8x12 permits commercial
and noncommercial copying, modification and redistribution without
warranty (https://littlelimit.net/font.htm). Record actual releases;
2021-05-05 is an available k8x12 BDF release, not an asserted local version.

The tracked `fonts/font-sources.json` records the four developer-supplied
input hashes and version evidence, distinguishing inferred and unknown
versions. Place the local inputs and complete notices at the paths listed
in that file (relative to `fonts/`). For different input files, copy
`font-sources.example.json` and record their own provenance. Preserve the complete notices from the actual
upstream distribution, including any additional notices in the archive.
If supplied only on a website, save the applicable upstream notice locally.
Generate the ROMs with the existing --provenance option, then run:

```sh
python3 tools/verify_font_release.py \
  --manifest build/roms/compatible/font-provenance.json \
  --rom-dir build/roms/compatible \
  --sources fonts/font-sources.json \
  --output build/font-release-notices
```

The output directory must not already exist. The verifier checks the
current generator and mapping hashes, all four input hashes (including pinned source hashes when supplied), and all
three output hashes and sizes, then copies complete notice files into
separate component directories. Include the output directory in the
release notice bundle. It does not authenticate an upstream download or
infer licensing from filenames; verify the recorded versions and notices
against the actual distribution. Do not commit local font inputs.
