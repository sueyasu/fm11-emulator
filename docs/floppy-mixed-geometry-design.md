# Floppy mixed-geometry design

Status: mixed geometry implemented 2026-12-28; GEOM-1 persistence
qualification and GEOM-2 controller search added 2026-12-29. N>=4 rejected.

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
  Type II ID search matches on `idC` and `idR` (and optional side-compare on `idH`)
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
  Decision: retain physical order and match the first eligible
  ID encountered, do not reject).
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
- Validate: total capacity fits the track at the current DDEN
  density, data field lengths match N. Duplicate IDs can be stored
  in D77/D88 and are searched in physical order.
- Replace the physical track's sector list with the formatted set;
  replace only those records in the D88 container and adjust the
  track table and cached sector offsets (GEOM-1).
- For RAW media, validate the target track against the implicit
  layout, including every C/H/R/N, length and density. Require
  all expected IDs exactly once and normal data marks. Canonicalize
  the physical order by R (RAW cannot represent interleave).
  D88 media accept any supported geometry that fits.

## Timing and search

- ID phase for search timing: position of the sector in the
  track's physical ID list divided by the track's sector count,
  replacing `sector-1 / sectorsPerTrack`.
- Bitrate from the sector's recorded density (hardware mode) as
  today; legacy mode derives it from recorded density instead of the
  track-0 special case.
- Multi-sector continuation: next sector is R+1 searched on the
  same track; continuation ends when R+1 is absent (Record Not
  Found) or crosses the track end, matching MB8877A behavior.
  The boards' `sectorsPerTrack` check becomes a per-track
  `sectorPresent(channel, track, side, r, drive)` query.

## Compatibility

- Existing uniform images (2D, native 2HD 26x256 with FM boot
  track, 8x1024 2HD, compact raw) load into the same model with
  one geometry per track. Padded 26x256 RAW uses MFM timing even
  on the boot side; compact RAW retains the FM boot side.
- D88 write-back preserves record order, IDs, density, deleted
  marks and status bytes per sector as today.
- Save/restore of medium state, if any, must include per-track
  records.

## Risks / open points

- Padded raw storage grows (max ~9.6 MB/drive). Acceptable.
- Duplicate R on one track: the first eligible record encountered
  wins; timed search uses rotational phase and initial Fast sector
  commands use file order.
  WRITE SECTOR updates that physical record only.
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

## GEOM-1: container integrity and RAW persistence

The format restrictions below concern storage fidelity, not MB8877A
ID matching or timing. GEOM-2 handles controller search and density
behavior separately.

- RAW: the 40-cylinder 2D layout and the three existing 77-cylinder
  2HD layouts remain supported. The padded 26x256 RAW layout has
  implicit 256-byte MFM sectors, including the first track; the
  compact layout can represent its FM 26x128 boot side. A format
  that cannot be serialized in the current RAW layout fails with
  Write Fault before calling the host writer. Formatting the same
  IDs in interleaved order is accepted, but data is stored and
  searched in canonical R order both before and after remount.
  RAW also cannot persist a deleted mark from WRITE SECTOR; reject
  that write with Write Fault rather than keeping session-only state.
  Use D77/D88 for nonstandard geometry or recorded mark metadata.
- D77/D88: require every nonzero track offset to be inside the file
  and unique across all 164 table entries. Reject records whose header
  or payload crosses the next physical file offset. Missing tracks, unsorted track offsets, and
  gaps/padding remain valid. Extra capture tracks beyond the mounted
  80 (2D) or 154 (2HD) side-tracks remain invisible to the FDC, but their record boundaries
  are checked and their bytes and relocated offsets are preserved.
- WRITE TRACK on D77/D88 replaces only the specified track's parsed
  records, or appends records for a previously absent track. Preserve
  all untouched track record bytes (including opaque sector header
  fields, alternative deleted-mark encodings, and padding), update the
  size and shifted track offsets, and refresh the per-sector backing
  offsets before publishing the new in-memory medium. A host writer
  reporting failure leaves the in-memory medium unchanged. This is
  not a guarantee of filesystem-level atomicity on a partial host
  I/O failure.
- Frontend: explicit D77/D88 extensions (case insensitive) or the
  matching container size/media header take precedence over a RAW
  size match. A recognized but malformed container is not retried as
  RAW. The selected drive must still match the media class.
- Regression coverage: per-track RAW rejection and canonical
  round trips for all supported RAW layouts; malformed/aliased/
  overlapping/out-of-file D88 offsets; extra capture-track preservation;
  grow/shrink/append of sparse
  tracks in unsorted file order; preservation of opaque metadata and
  padding, relocated subsequent sector writes and failed writer
  rollback; D77/D88 mounting and remounting at an exact RAW size.

## GEOM-2: controller search and density

- Type II searches the physical head position in strict/timed mode,
  matching the ID C byte to the Track Register and R to the Sector
  Register. The side latch selects the physical surface, while the
  command's optional side compare checks the recorded H. Legacy Fast
  retains the requested cylinder as the head position. Missing or
  CRC-invalid ID fields and incompatible density are skipped; a later
  eligible duplicate can match. ID CRC in search failure is derived
  from individual readable-density slots rather than the density of R=1.
- Timed searches choose by physical slot phase and retain the chosen
  slot through the data phase (length, CRC, address mark, data and write
  offset). Initial Fast sector commands choose the first eligible slot
  in file order; existing clocked multi-record continuation uses phase.
  READ ADDRESS walks eligible physical slots in Timed and strict Fast,
  including duplicates; legacy Fast retains its non-advancing spindle.
  It returns actual CHRN and density-specific computed CRC (MFM A1 sync
  bytes included even in legacy mode), and copies ID C to the Sector
  Register. Type I VERIFY compares recorded C to the Track Register.
- READ TRACK uses each slot's own metadata, not an R lookup. The
  synthetic track uses the selected density (legacy standard-FDC mode
  uses the first recorded slot's density), and shortens optional
  synthesized gaps/index field as necessary to fit a revolution,
  without truncating ID or data fields. Gap timing remains synthetic;
  D77/D88 does not store original flux or gap lengths.
- Capacity uses MFM byte-time equivalents (FM consumes twice the
  time per decoded byte), including minimum modeled ID/data overhead
  of 62 MFM or 47 FM bytes per sector. This is a conservative estimate,
  not flux-level validation. DDEN selects the new density for WRITE
  TRACK independently of the old D77/D88 IDs; RAW retains its fixed
  geometry/density constraints. Legacy mode uses the existing track
  density, defaulting to MFM for an empty track.
- 6809 Fast DMA on the Mini-FDC now uses the matched slot's actual
  data length instead of a fixed 256 bytes. Standard-FDC Fast DMA
  also uses the selected slot's length and completion status.
  The 8088 and timed adapters use the shared FIFO search.
- Tests cover duplicate IDs with different C/H/N/density, READ
  ADDRESS/READ TRACK, timed selection and FIFO consistency, density
  specific CRC failure, mixed-density capacity and changing D88
  density, and 128/512-byte DMA on both CPU adapters in Fast/Timed.
