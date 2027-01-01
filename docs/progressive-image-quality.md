# Progressive JPEG detail

Progressive JPEGs were taking a DC-only shortcut whenever either source dimension
was at least twice the requested size. That shortcut produces one luminance
sample per 8×8 block. Enlarging those samples for ordinary page illustrations
and covers discards fine lines and small lettering before resampling.

The renderer now attempts a complete progressive decode first. The existing
FreeInk ProgressiveJpeg decoder retains luminance coefficients and emits all
source rows, including AC/refinement detail. The shared adapter stores a full
gray image in PSRAM, batches SD reads through a 16 KiB read-ahead buffer,
services the watchdog during reads/row output, and releases
the coefficient store before scaling. Unsupported inputs retain the stb path,
including GIFs. Metalio and the native simulator only allow a DC fallback when
the requested dimensions fit inside the preview; other boards retain their
previous memory-failure fallback.

Progressive thumbnail generation uses the same full-detail decoder. Display
cache versions were incremented. Existing EPUB progressive `thumb.jpg` entries
initially use the retained `cover.jpg`, because an old thumbnail may already
contain permanently blurred pixels. The first small cover draw prepares
`thumb-detail-v1.jpg`, a baseline JPEG up to 480×720 at quality 95, from the full
progressive decode. Later thumbnails use the fast baseline decoder and normal
display caches, including after reboot and at other thumbnail sizes. Cache-only
probes do not trigger preparation. Preparation uses the private decoder worker,
4 KiB buffered writes and closed-temp publication; failure retains the original
source. Metadata rebuilding invalidates the prepared cover. Large cover draws
and embedded page images still use their source. Raw EPUB section images need
no cache migration.

Thumbnail resolution keeps `cover.jpg` as the display-cache identity before
and after generating the prepared JPEG; only the decode source changes.
Previously, switching identity to `thumb-detail-v1.jpg` stranded the existing
display cache and caused repeated failed lookups and sibling-file fallbacks.
A bounded 64-book source classification cache also avoids repeated SD existence
and JPEG-header probes for progressive, baseline and missing covers. Metadata
rebuilding and book-cache removal invalidate that book's classification.

`ImageRender` owns its source path. The original factory fix constructed a local
replacement path but stored a reference to it, leaving cache lookups with a
dangling string after the factory returned. The ownership regression test uses
the actual production header and factory, including temporary caller strings.

The simulator quality compositor now interprets its two image planes as
absolute image tones and preserves existing pixels outside an image window.
The previous preview required a black B/W base and could hide a quality cover
on white or recolor neighboring text. Legacy overlay composition is retained.

## Verification

- `test/progressive_images/run.py` compiles the production adapter and SDK
  decoder under ASan/UBSan, checks full dimensions and allocation-failure
  cleanup, and compares luminance against libjpeg's floating-point IDCT.
  With the supplied *Strange Pictures* EPUB, all 84 JPEGs matched within one
  luminance unit; the cover's tracked peak including read-ahead is 6,186,784
  bytes. An unavailable read-ahead buffer produces identical pixels through
  direct reads. The cover uses 84 buffered file reads in the host adapter test.
- `test/progressive_images/preview_and_sources.py` checks simulator tones,
  window preservation, inversion, legacy overlays and original-cover selection.
- `test/progressive_images/cover_cache.py` checks owned paths, one-time
  preparation, zero original-source opens/probes/decodes across 100 warm draws,
  protected embedded images and cleanup after open/encode/write/sync/publish
  failure, under ASan/UBSan.
  It also checks stable cache identity across preparation/restart, zero SD
  probes across 100 warm classifications, bounded replacement and invalidation.
- `test/progressive_images/simulator_cover_speed.py` upgrades a deliberately
  blurred old thumbnail, verifies a sharp baseline JPEG, then forces a fresh
  size decode and a display-cache hit. Warm runs must perform no progressive
  decode, and baseline/cache screenshot pixels must match. The first encounter
  still pays for one full-detail preparation; host timings are not panel timings.
- `test/progressive_images/simulator_smoke.py` opens the actual EPUB in SDL,
  captures Low/High prologue illustrations and the High cover, and isolates SD
  state in temporary storage. Spine 3 is specific to the supplied book.
- Before/after SDL captures showed restored drawing lines and cover lettering.
  A library run with a deliberately blurred legacy thumbnail recovered detail;
  its next cached render was pixel-identical to the regenerated render.
- GIF, image-watchdog, native image-composition and italic-overlap regressions
  passed. Simulator and Metalio builds are checked separately.

Simulator captures verify raster output, not physical panel appearance. This
change was not flashed during the image-quality task. Supplied EPUB assets and
screenshots remain outside the source repository.
