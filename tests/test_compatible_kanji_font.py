"""Exercise both Kanji banks without external font inputs."""
import sys
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from make_compatible_font_roms import (
    JIS78, UNDEFINED_KANJI, encode_kanji, make_kanji,
    level1_slot, jis_to_fm11_level2_slot, validate_kanji,
)

rows = [1] + [1 << i for i in range(1, 16)]
original = list(rows)
expected = b"\x00\x00" + b"".join(r.to_bytes(2, "big") for r in rows[1:])
assert encode_kanji(rows) == expected
assert rows == original
assert encode_kanji([2] + rows[1:]) == b"\x00\x02" + expected[2:]
assert encode_kanji([1] * 16) != UNDEFINED_KANJI
font = {}
for ku in list(range(1, 8)) + list(range(16, 84)):
    for ten in range(1, 95):
        jis = ((ku + 32) << 8) | (ten + 32)
        font[JIS78.get(jis, jis)] = rows
banks = make_kanji(font)
for bank, count in zip(banks, (3418, 3384)):
    glyphs = [bank[i:i+32] for i in range(0, len(bank), 32)]
    assert len(glyphs) == 4096
    assert glyphs.count(expected) == count
    assert glyphs.count(UNDEFINED_KANJI) == 4096 - count
assert banks[0][level1_slot(1,31)*32:level1_slot(1,31)*32+32] == expected
slot = jis_to_fm11_level2_slot(48,1)
assert banks[1][slot*32:slot*32+32] == expected
# The validator must reject a marker collision in a defined slot.
bad = [bytearray(UNDEFINED_KANJI*4096) for _ in range(2)]
try:
    validate_kanji(bad, [{0}, set()])
except ValueError:
    pass
else:
    raise AssertionError("accepted a defined glyph with undefined marker")
print("PASS: both Kanji banks preserve undefined slots and avoid marker collisions")
