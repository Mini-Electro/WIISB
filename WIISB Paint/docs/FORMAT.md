# The `.wpaint` project format (version 2)

A `.wpaint` file is a small chunked binary container. Everything is little-endian. The reference implementation is
`src/core/ProjectIO.cpp`; the limits below are `kProjectVersion`, `kMaxDimension`, `kMaxPixels` in `ProjectIO.h`.

## File layout

```
offset  size  field
0       8     magic "WPAINT01"
8       4     u32 format version (1 = a still picture, 2 = an animation; see "Animation" below)
12      4     u32 reserved (0)
16      ...   chunks, back to back, ending with an "END " chunk
```

### Chunk

```
4   tag      ASCII, e.g. "META"
4   flags    u32, 0 in version 1 (reserved)
8   length   u64, payload length in bytes
n   payload
4   crc32    u32, IEEE CRC-32 (poly 0xEDB88320) of the payload only
```

Order written: `META`, one `LPLN` per pixel plane, `THMB`, `END `.

| Tag | Meaning |
|-----|---------|
| `META` | UTF-8 compact JSON: canvas, layer tree. Described below. |
| `LPLN` | One pixel plane (a layer's colour pixels, or its mask). Described below. |
| `THMB` | PNG thumbnail of the flattened image, for file browsers and the recent-files list. Optional for readers. |
| `END ` | Empty payload. A file with no end marker is treated as truncated. |

Readers **skip chunks whose tag they do not know** (after verifying the checksum), so later versions can add chunks.

## META

```json
{
  "format": "wpaint", "version": 1, "minReader": 1, "app": "WIISB Paint",
  "width": 3000, "height": 2000, "dpi": 300,
  "colorSpace": "sRGB", "premultiplied": true, "tileSize": 256,
  "nextId": 12, "activeId": 7, "editMask": false,
  "layers": [ { "id": 7, "name": "Ink", "folder": false, "visible": true, "locked": false,
                "alphaLock": false, "clip": false, "reference": true, "expanded": true,
                "opacity": 1.0, "blend": 0, "hasMask": false, "maskEnabled": true,
                "children": [] } ]
}
```

* `layers` is the root list, bottom layer first. A folder has `"folder": true` and its own `children`.
* `blend`: 0 Normal, 1 Multiply, 2 Screen, 3 Overlay, 4 Add (see `Pixel.h`).
* `reference: true` marks a layer used as the fill boundary.
* `minReader` is the lowest reader version able to open the file. A reader whose version is lower must refuse it.

## LPLN (one pixel plane)

```
4   layer id            u32  (matches a layer id in META)
4   plane               u32  0 = colour pixels, 1 = mask
4   fill                u32  pixel value of every tile that is absent (0 = transparent)
4   tile count          u32
repeat tile count times:
  4  tx                 u32  tile column
  4  ty                 u32  tile row
  4  compressed size    u32
  n  data               Qt qCompress() output: 4-byte big-endian decoded size, then a zlib stream
```

A tile is 256 x 256 pixels, premultiplied ARGB32 (`0xAARRGGBB` in a 32-bit word), 262,144 bytes decoded. Only tiles that were
ever painted are stored, so an empty 8000 x 8000 canvas is a few kilobytes. Tile (tx, ty) covers pixels
`[tx*256, tx*256+256) x [ty*256, ty*256+256)`.

## Animation (version 2)

A project that is an animation is written with header version 2 (stills keep writing version 1, so an older reader can still open them).
A flip-book: every frame is a complete set of layers.

* `META` and `LPLN` describe the **current frame**, exactly as in version 1, so the structure of the file is unchanged.
* `ANIM` (JSON): `{ "fps": 12, "current": 2, "loop": true, "onion": false, "count": 6, "frames": [ <layer list>, ... ] }`.
  `frames[i]` is the layer tree of frame *i* in the same shape as `META.layers`; the entry for `current` is empty because that
  frame is in `META`.
* `FPLN` (one per layer of each other frame): `u32 frame index` followed by the same payload as `LPLN`.
* Layers have an extra `"carry": true|false` key. A "carry" layer (paper, background) copies its pixels into every new blank frame.
* `"noOnion": true` (app 0.5.0; written only when set) keeps a layer out of the onion skin. Imported video layers have it.
* Limits on load: at most 2000 frames and 100,000 layers in total, `fps` 1..120. A version-2 file with no `ANIM`
  chunk, an out-of-range frame index, or a layer id that does not belong to its frame is refused.

### Sound (animations only, added in app 0.5.0)

* `SNDS` (JSON): `{ "rate": 48000, "channels": 2, "clips": [ { "id": 40, "name": "boing", "start": 3, "volume": 1.0,
  "samples": 24000 } ] }`. `start` is the frame the clip begins on, `samples` the number of left/right pairs, `volume` 0..2.
* `SNDD` (one per clip): `u32 clip index`, then Qt `qCompress()` output of the clip's signed 16-bit interleaved stereo.
* The sound is stored in the project, so it does not depend on the file it came from.
* Limits on load: at most 32 clips, 10 minutes each, 30 minutes in total.

The header version stays 2. An app older than 0.5.0 skips these chunks: it opens the animation without sound, and saving
there drops it.

## Validation done on load

A file is rejected with a plain-English message, and nothing is opened, when:

* the magic is wrong, or the file is shorter than a header;
* the format version, or `minReader`, is newer than this build understands;
* a chunk header or payload is cut off, or any chunk checksum does not match;
* `END ` is missing;
* the canvas is smaller than 1 px, wider/taller than **16,384 px**, or larger than **100 megapixels**;
* the layer tree is implausibly deep or large;
* an `LPLN` names a tile outside the canvas, claims more tiles than the canvas can hold, has a compressed size that
  overruns the chunk, or decodes to anything other than 262,144 bytes (this is checked *before* allocating).

## Saving

Projects are written with `QSaveFile`: the bytes go to a temporary file beside the target and replace it only after a full,
successful write. A failed or interrupted save leaves the previous file untouched (covered by a test that simulates a
write failure part-way). Exporting PNG/JPEG never changes the project's path or its "unsaved changes" state.

## Recovery snapshots

While a document has unsaved changes, a snapshot is written every 45 seconds to
`%AppData%\<org>\<app>\recovery\<uid>.wpaint` (plus a small `.json` with the title and original path). It uses the same format.
Snapshots are made from a copy-on-write copy of the document on a background thread, so drawing is not interrupted. They are
deleted when the document is saved or closed normally. After a crash the next start offers to restore them.

## Compatibility rules for future versions

1. Never change the meaning of an existing field; add new JSON keys and new chunk tags instead.
2. Raise `version` when a new reader is needed to see the file correctly, and set `minReader` accordingly.
3. Older readers will skip unknown chunks and ignore unknown JSON keys.
