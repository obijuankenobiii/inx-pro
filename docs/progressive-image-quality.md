# Progressive JPEG detail

Progressive JPEGs were taking a DC-only shortcut whenever either source dimension
was at least twice the requested size. That shortcut produces one luminance
sample per 8×8 block. Enlarging those samples for ordinary page illustrations
and covers discards fine lines and small lettering before resampling.

The renderer now attempts a complete progressive decode first. The existing
FreeInk ProgressiveJpeg decoder retains luminance coefficients and emits all
source rows, including AC/refinement detail. The shared adapter stores a full
gray image in PSRAM, services the watchdog during reads/row output, and releases
the coefficient store before scaling. Unsupported inputs retain the stb path,
including GIFs. Metalio and the native simulator only allow a DC fallback when
the requested dimensions fit inside the preview; other boards retain their
previous memory-failure fallback.

Progressive thumbnail generation uses the same full-detail decoder. Display
cache versions were incremented. Existing EPUB progressive `thumb.jpg` entries
use the retained `cover.jpg` as their source, because an old thumbnail may
already contain permanently blurred JPEG pixels. Subsequent draws use the new
rendered cache. Raw EPUB section images need no cache migration.

The simulator quality compositor now interprets its two image planes as
absolute image tones and preserves existing pixels outside an image window.
The previous preview required a black B/W base and could hide a quality cover
on white or recolor neighboring text. Legacy overlay composition is retained.

## Verification

- `test/progressive_images/run.py` compiles the production adapter and SDK
  decoder under ASan/UBSan, checks full dimensions and allocation-failure
  cleanup, and compares luminance against libjpeg's floating-point IDCT.
  With the supplied *Strange Pictures* EPUB, all 84 JPEGs matched within one
  luminance unit; the cover's tracked peak was 6,170,400 bytes.
- `test/progressive_images/preview_and_sources.py` checks simulator tones,
  window preservation, inversion, legacy overlays and original-cover selection.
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
