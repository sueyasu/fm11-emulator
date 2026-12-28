# Floppy mixed-geometry design

Status: implemented 2026-12-28 on fdc-mixed-geometry. N>=4 rejected.

## Problem

`FloppyDevice` models each mounted medium with one uniform geometry
(`sectorsPerTrack`, `slotSize`). The D88 loader therefore rejects
real FM-11 2HD images whose track 0 side 0 is FM 26 sectors x 128
bytes while every other track is MFM 8 sectors x 1024 bytes (the
standard FM-11 2HD format, e.g. third-party MS-DOS 2HD images).
The same restriction rejects any other per-track variation that
real hardware and the MB8877A could handle: mixed sector sizes,
512-byte sectors, sparse/unformatted tracks, nonstandard sector
counts, or ID fields whose C/H differ from the physical position.

Policy (user direction, 2026-12-28): do not be overly restrictive.
Accept any format that real hardware could plausibly read or write,
and model the FDC search by ID field like the real controller.

## Current model

- `Medium::raw` is a flat array indexed by
  `((track*2+side)*sectorsPerTrack + sector-1) * slotSize`.
- Per-sector metadata already exists as parallel vectors:
  `offsets` (into the D88 container), `lengths`, `mfm`, `deleted`,
  `sectorStatus`. Only the geometry scalars are uniform.
- Consumers of the uniform geometry: sector lookup
  (`sectorOffset`, `sectorLength`, `sectorMfm`, `sectorMark`,
  `sectorDeleted`), READ ADDRESS / READ TRACK ID iteration,
  Type II timing (ID phase, bitrate), `formatTrack` (WRITE TRACK)
  and its D88 regeneration, multi-sector continuation in both CPU
  boards (`sectorsPerTrack(channel, drive)`), and the D88/raw
  loaders.

## Proposed model

Keep the flat padded-slot storage, generalize the geometry:

- `slotSize` becomes the maximum sector size on the medium
  (128/256/512/1024). `sectorsPerTrack` becomes the maximum sector
  count of any track. Raw storage is padded accordingly
  (worst case 77*2*64*1024 = 9.6 MB per 2HD drive, acceptable;
  typical mixed 2HD is 77*2*26*1024 = 4.0 MB).
- Add per-track records: for each physical track (cylinder, side),
  the list of sector IDs present, in physical (D88 record) order.
  Add per-sector ID fields `idC`, `idH`, `idR`, `idN` so READ
  ADDRESS and READ TRACK report what is actually recorded, and the
  Type II ID search matches on `idR` (and side-compare on `idH`)
  within the physical track under the head, like the real FDC.
- A sector slot is addressed by (physical track, position in the
  track's ID list), not by sector number. All existing
  `idx*slotSize` arithmetic keeps working with
  `idx = track*maxSectors + position`.
- Presence: a track may have zero sectors (unformatted) and IDs
  need not be contiguous or sorted. Reads of absent IDs return
  Record Not Found after the usual search timeout.

## Loader acceptance (D88)

Accept a D88 image for a channel when:

- Header size field matches the file; media byte matches the
  channel class (00h/10h for 2D, 20h for 2HD) as today. The
  frontend mount path may additionally try the other channel when
  the media byte disagrees with the slot, instead of failing.
- Each present track has 1..64 sector records; each record's
  length is 128/256/512/1024 and its N byte matches the length
  (allow N up to 3; reject inconsistent N/length pairs because the
  FDC transfer length is derived from N).
- Sector IDs within a track are unique by R (duplicate R with
  different C/H is physically possible but ambiguous for search;
  reject duplicates to keep behavior deterministic, or keep the
  first match in physical order like the real search would find.
  Decision: keep physical order and match the first, do not
  reject).
- C/H in ID fields may differ from the physical track position.
- Density byte is per sector as today (bit 6 = FM). Mixed density
  within a track is accepted in the image; with hardware control,
  sectors whose density does not match DDEN are simply not found,
  as today.
- Missing tracks (zero offset) and missing sectors are accepted
  as unformatted space.
- Physical capacity sanity: the sum over a track of
  (sector length + ID/data overhead ~ 62 bytes MFM, ~ 47 FM) must
  not exceed the track capacity at the recorded density
  (2HD MFM 500 kbit/s, 360 rpm: ~10416 bytes; FM 250 kbit/s:
  ~5208 bytes; 2D MFM 250 kbit/s, 300 rpm: ~6250 bytes).
  Images exceeding capacity cannot exist on real media; reject
  them with a clear error rather than silently truncating.
  (26x128 FM = 3328+overhead and 8x1024 MFM = 8192+overhead both
  fit comfortably.)

Raw images carry no geometry, so they keep the existing known
sizes only (2D 40x2x16x256; 2HD native/compact/8x1024). A raw
mixed-geometry image cannot be distinguished, so this is a format
limitation, not a policy restriction.

## WRITE TRACK (formatTrack)

- Parse the format stream generically: collect every FE address
  field (C/H/R/N) and following data field, whatever the sector
  size (128/256/512/1024) and count, instead of requiring the
  current uniform geometry.
- Validate: unique R within the track (first-match rule above
  applies to search, but a format stream with duplicate R is
  accepted and recorded as-is), total capacity fits the track at
  the current DDEN density, data field lengths match N.
- Replace the physical track's sector list with the formatted set;
  regenerate the D88 container from per-track records (the current
  regeneration already rewrites the whole container).
- For raw media, formatting to a different geometry than the raw
  layout cannot be persisted; keep rejecting geometry-changing
  formats on raw media (same-geometry formats still work). D88
  media accept any geometry that fits.

## Timing and search

- ID phase for search timing: position of the sector in the
  track's physical ID list divided by the track's sector count,
  replacing `sector-1 / sectorsPerTrack`.
- Bitrate from the sector's recorded density (hardware mode) as
  today; legacy mode derives it from density instead of the
  track-0 special case.
- Multi-sector continuation: next sector is R+1 searched on the
  same track; continuation ends when R+1 is absent (Record Not
  Found) or crosses the track end, matching MB8877A behavior.
  The boards' `sectorsPerTrack` check becomes a per-track
  `sectorPresent(channel, track, side, r, drive)` query.

## Compatibility

- Existing uniform images (2D, native 2HD 26x256 with FM boot
  track, 8x1024 2HD, compact raw) load into the same model with
  one geometry per track; behavior and timing are unchanged.
- D88 write-back preserves record order, IDs, density, deleted
  marks and status bytes per sector as today.
- Save/restore of medium state, if any, must include per-track
  records.

## Risks / open points

- Padded raw storage grows (max ~9.6 MB/drive). Acceptable.
- Duplicate R on one track: first physical match wins; WRITE
  SECTOR updates that record only. Real hardware behaves the
  same way (search stops at the first matching ID).
- Sector sizes above 1024 (N>=4) exist on some systems but not
  FM-11 media; the MB8877A could transfer them. Accepting N=4
  (2048) is possible with slotSize 2048; capacity check will
  reject most such tracks on 2D. Decision needed: accept up to
  N=4 or stop at 1024.
- The frontend currently decides 2D vs 2HD by slot; an image
  whose media byte disagrees with the slot is rejected. Trying
  the other channel automatically could surprise; keep slot-based
  mounting but improve the error message.

## Implementation stages

1. Medium model: per-track records + ID fields; loaders build
   them for existing geometries; all lookups go through
   (track, position). No behavior change; CTest green.
2. D88 loader acceptance per above; mixed 2HD image mounts and
   boots; synthetic mixed/sparse/512-byte fixtures in tests.
3. READ ADDRESS / READ TRACK / timing / multi-sector on per-track
   records.
4. WRITE TRACK generic format + D88 regeneration; format a mixed
   track and read it back; capacity rejection tests.
5. Frontend mount error messages; docs (fdd-interface.md) update.
