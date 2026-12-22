# Ubuntu 24.04 and 26.04 LTS packaging (amd64)

Build separately on each target Ubuntu release (24.04 or 26.04) with the
normal build dependencies plus dpkg-dev and binutils. Use a fresh build
directory on each system; do not reuse binaries from another release. Shared libraries are installed by APT, never bundled.
The required guest font inputs and their license notices are included in
fonts/. NASM and lwasm are required for the firmware; gettext is required
for the release message catalogs.

```sh
sudo apt install dpkg-dev binutils
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DFM11_BUILD_TESTS=OFF -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build-release -j"$(nproc)"
python3 tools/make_compatible_font_roms.py \
  --shinonome-ank fonts/shnm8x16r.bdf \
  --shinonome-kanji fonts/shnmk16.bdf \
  --unscii fonts/unscii-16.hex --k8x12 fonts/k8x12.bdf \
  --output build-release/roms/compatible \
  --provenance build-release/roms/compatible/font-provenance.json
python3 tools/package_deb.py --build build-release --version 0.6
. /etc/os-release
DEB="build-release/fm11-emulator_0.6-1~ubuntu${VERSION_ID}_amd64.deb"
dpkg-deb --info "$DEB"
dpkg-deb --contents "$DEB"
sudo apt install "./$DEB"
```

The version is an example. The script detects the Ubuntu release from
/etc/os-release and sets the Debian Version and default filename to
0.6-1~ubuntu24.04 or 0.6-1~ubuntu26.04. Use --revision 2 for a packaging-only
revision, or --output to select an alternative filename. The package name
remains fm11-emulator. dpkg-shlibdeps generates versioned dependencies
from the installed ELF and Ubuntu package metadata. Python is a runtime
dependency for the disassembly adapter; OpenGL and Japanese GUI fonts are
recommended. External MAME unidasm is optional and not bundled.

The native package includes all seven compatible ROMs, configuration
examples, desktop entry, icon, catalogs, and third-party notices. The
`builtin` INI token selects installed ROMs; existing settings are preserved.
With no saved configuration, all three CPU cards (6809, 8088 and Z80)
are installed, and the DIP-selected boot CPU is the 6809.
Run from an unrelated directory using a fresh XDG_CONFIG_HOME for initial
launch testing. Uninstall with `sudo apt remove fm11-emulator`.

The tracked font inputs and upstream notices are specified in
fonts/font-sources.json. Packaging verifies their hashes. The package rejects unexpected ELF files and collects
static GUI notices from the fetched sources. Review the manifest in
/usr/share/licenses/fm11emu/payload-manifest.json before publication.
Run the independent final package verifier before release:

```sh
python3 tests/check_release_deb.py "$DEB" --smoke
```

No guest OS images or external ROMs are included. System shared libraries
are not redistributed, so their source packages are not collected by this
workflow. The MIT license and third-party license terms remain unchanged.

Test each package on a clean installation of its target Ubuntu release: APT dependency resolution,
desktop launch, both CPU boot paths, GUI localization, ROM defaults,
configuration persistence, headless mode and uninstall. Do not publish
until these tests pass.
