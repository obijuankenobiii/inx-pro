# Metalio vendor display restore

The active engine uses the complete EPDiy dependency pinned by the official
[FreeInk SDK `eb38ed4`](https://github.com/Free-Ink/freeink-sdk/tree/eb38ed492fd1280f591d292ed7a582ac1e466576):
[Free-Ink/epdiy `76d3793`](https://github.com/Free-Ink/epdiy/tree/76d3793abf81f0bf9a7c1818495cd76d7679314f).
Its entire waveform directory is replaced with the 19 original files from
[CloudZao `8c3359f`](https://github.com/CloudZao/Metalio-E-INK4-Plus/tree/8c3359f45a3ce88080d84ea584dce69afa112ff4/main/boards/common/display/epdiy/waveforms).
The original vendor waveform tables remain intact. Include paths are relocated
and the separate DU24 extension described below has been added. This removes the experimental calibration, endpoint adjustment
and sleep-settling waveforms, including ones present in the SDK's dependency.

`freeink-sdk/libs/display/epdiy/vendor-metalio.json` records all 81 source files:
62 SDK engine files and 19 CloudZao waveform files, with repository commits,
original and installed SHA256 hashes. The library build settings are restored
unchanged from the pinned SDK dependency. The import covers high-level updates,
native packing, LUT generation, queues, render context, phase scheduler,
RISC-V conversion, LCD/DMA/interrupt handling, display definitions and waveforms.
CloudZao-only stub files left by previous imports have been removed.

## The three supplied repositories

- [vroland/epdiy `91e4157`](https://github.com/vroland/epdiy/tree/91e415704e18b1dfd59ca03164d61a443a0f8957)
  supplies the generic upstream reference; it does not implement this Metalio
  S31 integration by itself.
- CloudZao supplies the actual panel waveforms, pin mapping, VCOM value and
  normal power sequence. Fast now selects the previous c61789a conditioning
  profile described below.
- FreeInk supplies the SDK integration and its pinned complete S31 engine.
  Its driver explicitly requires `EPD_LUT_64K` because the 1-KB path underruns
  on this panel. INX now uses that same setting and the complete corresponding
  engine, including its S31 pixel-pair conversion.

These repositories are different implementations and cannot all be byte-identical.
The manifest identifies the source of every installed engine and waveform file.

## INX integration

INX retains a buffer/API facade and shared-I2C board adapter. Full/Half/resync
use GC16; Fast uses the old conditioned 20-phase DU; gray/spatial requests use
the vendor GL profiles.
Each draw completes synchronously and powers the panel off. There is no local
power-off timer, split VCOM policy, extra sleep render, separate settling scan,
leading-phase skip or calibrated replacement waveform. The gray calibration
compatibility methods return false.

The board uses the vendor's pin mapping, 1200-mV VCOM and normal TPS power order.
Sleep stops buffered touch and storage users, waits the standby interval, parks
the complete bus, then cuts P05 followed by P14. The initial local sources are
backed up at `/tmp/inx-before-complete-vendor-restore.tar.gz`.

## Verification

Source checks verify all 81 installed files and unmodified build settings.
Host checks cover every DU transition, all GC16 S31 pixel-pair outputs, clear
fault propagation, GL transition preservation, facade refresh selection,
CPU/power/recovery handling and board/consumer sleep ordering. The affected
Metalio checks pass under ASan/UBSan where applicable. The unrelated A4 harness
still fails to compile because its mock lacks `micros()` and `Serial`.

The Metalio build passes (48.309 seconds). The 6,081,024-byte raw app was flashed
only at `0x10000` and its flash hash verified; bootloader, partitions, OTA
selection, NVS and SD files were preserved. App SHA256:
`6fe96294a5b463b704bb8a06c3095ede34eaf4f432d0f59cfcb31155fec9ff56`.
Build log: `/tmp/inx-vendor-restored-final-build.log`.
Flash log: `/tmp/inx-vendor-restored-flash.log`.

The live capture records GC16 success (`result=0x0`, waveform 833 ms) followed by
Fast DU14 success (`result=0x0`, waveform 281 ms), each ending with panel power
off. The 40-second capture contains 20 successful draws, including repeated Fast
updates, native gray images, sleep entry and a power-key wake. No scan underrun
or assertion was observed. The brief sleep interval does not validate long-term
gray retention.
Capture: `/tmp/inx-vendor-restored-live.log`.
Serial success does not establish physical gray retention on the panel.

## Driver-only Fast and text-AA selection

The attempted EPUB/renderer policy edits were reverted. Reader page-count and
image-transition refresh choices retain their existing behavior.

The EPDiy facade identifies text AA from its driver mode (1/2 spatial,
3 non-animated) and submits GL16 even when the image API requests quality.
Non-animated native text uses the complete 16-level GL table rather than the
8-gray image table. Spatial text retains the vendor spatial GL waveform.
The draw mode is GL16; using the waveform object named MY_WAVEFORM does not
select its GC16 mode.

Fast/AA failures no longer append clear/GC16 recovery or automatically arm a
GC16 redraw for the following Fast frame. Explicit full/resync sessions retain
recovery. A staged grayscale base no longer arms GC16 through its unused
fallback mode. Failed differential draws can leave optical residue; manual
full refresh remains available to recover the physical image.

### Spatial AA scan preparation

On-device capture found that spatial AA itself underruns: phase 1/66, line
343/688, result `0x400`. A pixel-pair LUT experiment also underruns and was
reverted. Logs: `/tmp/inx-metalio-driver-aa-gl16-live.log` and
`/tmp/inx-metalio-aa-spatial-pairs-live.log`. Neither failure appended GC16.

The engine now converts the complete spatial phase before starting its LCD
scan. During DMA, feeders copy prepared packed rows instead of performing
per-pixel spatial lookups. One temporary 207,936-byte frame is allocated in
PSRAM for the spatial update and freed after its feeders stop, including on
scan failure. Allocation failure frees all spatial buffers and reports an
error. Vendor waveform actions, phase count, band delays, direction and the
normal Fast conversion path remain unchanged.

This supersedes the earlier unmodified-engine statement: the manifest records
five adapted engine files (`render.c`, `render_context.c/.h`, `render_lcd.c`,
`spatial_wipe.h`) with original and installed hashes. No waveform file is
changed by this adaptation. Host checks compare all prepared panel pixels
against a scalar waveform model for both axes, reversal and every band delay.
The EPDiy host suite passes, including packing, DU phases, clear error handling,
and source provenance. Driver submission/error tests also pass.

The prepared-spatial Metalio build passes (48.009 seconds). App:
`/tmp/inx-metalio-aa-prepared.bin`. Build log:
`/tmp/inx-metalio-aa-prepared-build.log`. The 6,080,928-byte app was flashed at
`0x10000` and its hash verified. SHA256:
`bff89c7ec9e046591208f6e8d95d2899d5da80a4d249c9b97b421d0ebd6b8038`.
Flash log: `/tmp/inx-metalio-aa-prepared-flash.log`.

Live spatial text-AA draws complete with `mode=GL16 result=0x0 power=off`,
including consecutive page turns. The first three take 3510, 3543 and 3511 ms;
preparing rows adds latency, and the current animated pass takes about 3.5 s.
An explicit requested GC16 draw also succeeds. No stream underrun or assertion
appears in this capture. Log: `/tmp/inx-metalio-aa-prepared-live.log`.
Visual text quality and longer-term panel retention remain unverified.

## Animation preparation optimization

The initial prepared-row implementation rebuilt every panel pixel for every
phase, taking about 3.5 seconds for speed 1 on-device. Preparation now caches
packed bands for the duration of a spatial update. A band is converted again
only if its 256-entry waveform action table changes; phases are still scanned
in their original order. Zero-initialized tables/output establish the initial
no-op cache. Cache lifetime ends with the update, so a new input image never
reuses the previous image's pixels.

Horizontal span boundaries are computed once per phase instead of per row.
The preparation function is compiled at O3 and remains in IRAM. DMA feeders
still copy prepared rows, retaining the underrun prevention. There are no
changes to waveform pulses, phase count, band delays, speed mapping or direction.

Against all real vendor profiles, band conversion counts fall from 770 to 320
(speed 0), 660 to 320 (speed 1), and 540 to 230 (speed 2): 52–58% fewer band
conversions. These counts are host measurements of work avoided, not measured
wall-clock speedup. Scalar comparisons verify every cached output pixel for
all profiles, axes and reversals; full-panel synthetic checks also cover
repeated and reversed phase progression. The complete EPDiy host suite passes.

Metalio build passes (48.770 seconds). Raw app:
`/tmp/inx-metalio-aa-cached-bands.bin` (6,083,360 bytes), SHA256
`bcd83519a7265bd2ee9fb3abf8fc315d9cf8fb7356a3da996e528e8c75ddc964`.
Build log: `/tmp/inx-metalio-aa-cached-bands-build.log`. The optimized app was
flashed at `0x10000` and its hash verified. Flash log:
`/tmp/inx-metalio-aa-cached-bands-flash.log`.

The first live capture contains six successful non-animated AA GL16 draws,
775–803 ms, with no underruns/assertions. The device was configured with
animation disabled during that capture, so it does not establish animated
performance. Logs: `/tmp/inx-metalio-aa-cached-bands-live.log` and the extended
animation capture `/tmp/inx-metalio-aa-cached-animation-live.log`.

The extended capture verifies five spatial animation draws at speed 2,
1675–1687 ms, all returning `result=0x0` with no stream faults or assertions.
Fast DU14 draws also succeed (246–294 ms). This is the fastest animation
setting; the old 3510–3543-ms measurement used speed 1, so these logs are not a
like-for-like speed ratio. Other animated speeds pass the pixel/phase host
checks but were not timed on-device in this capture.

## Boot-only GC16 wallpaper cleanup

The driver tracks boot cleanup independently from normal resync and AA mode.
The first successfully displayed frame uses full-screen GC16, including when
startup opens directly into native or animated text AA. It presents the first
requested image directly; no separate blank-screen draw is added. Full GC16
keeps all rows/columns and same-color waveform actions enabled so retained
wallpaper is driven even in margins that the new framebuffer considers white.

The flag is cleared only on a successful frame. A failed power-up or draw
leaves startup cleanup pending. Later Fast/AA failures do not rearm it. After
startup, existing GL16/spatial AA and Fast DU14 behavior is preserved. Manual
or otherwise explicitly requested Full/Half refreshes retain their behavior.

Driver tests cover startup on Fast and all three text-AA modes, the second
draw returning to DU/GL, startup power/scan failures, and unchanged first-frame
submission. The Metalio build passes (52.305 seconds); the affected display
suites pass. The pre-existing A4 host harness still lacks its micros/Serial
stubs. Raw app: `/tmp/inx-metalio-boot-gc16.bin` (6083392 bytes), SHA256
`c92af083c8bef0a06b0f82b735a1e8d08ca8073118b420041d34e36e0b2a7399`. Build log: `/tmp/inx-metalio-boot-gc16-build.log`.
The boot cleanup was subsequently installed with the current-frame button
refresh build documented below.

## Button refresh uses the current native frame

Metalio's short power-button refresh and mapped reader PAGE_REFRESH now select
MANUAL_REFRESH. This enters the existing retained-native-frame path rather
than submitting whichever facade write buffer happens to be selected. The
mapped action no longer copies a potentially stale active B/W facade buffer
over prepared data before native redraw. The retained driver image includes
the latest AA pixels and images; unknown native state retains the existing
active-buffer synchronization/resync fallback. Ordinary HALF submissions that
present newly rendered content retain their behavior.

Regression tests model different previous, prepared and current native pages,
then exercise both production button handlers. The current native page is
redrawn and the prepared buffer remains intact. The tests also cover unknown
native state and other boards. Button-mapping/migration tests pass. The Metalio
build passes (47.296 seconds). App: `/tmp/inx-metalio-current-frame-refresh.bin`
(6083392 bytes), SHA256
`2f87041a628e9ef0a4674ee3b082454c0f78b75280954394e3df36bcb30c6079`. Build log:
`/tmp/inx-metalio-current-frame-refresh-build.log`. App-only flash at `0x10000`
completed and its hash verified. Flash log:
`/tmp/inx-metalio-current-frame-refresh-flash.log`. This installs the boot-only
GC16 startup cleanup as well.

The 60-second live capture contains exactly one `GC16 reason=boot` startup draw
(839 ms), subsequent successful Fast/AA updates, and four short power-button
refreshes, each followed by successful requested GC16 (835–836 ms). All 14
draws return `result=0x0`; no stream faults/assertions are observed. Log:
`/tmp/inx-metalio-current-frame-refresh-live.log`. Serial verifies successful
refresh execution; page identity/pixel preservation is covered by the production
handler regression test, and visual confirmation remains with the device user.

## Stronger Fast DU refresh

At the user's request, ordinary Fast B/W refresh now selects MODE_DU from the
vendor MY_WAVEFORM object: the complete 20-phase DU table instead of the
14-phase my_waveform_fast_du profile. The vendor waveform data is unchanged.
It is still a differential DU draw, without an additional clear or GC16 pass.
Boot-only GC16, current-native button refresh, gray images and spatial/non-spatial
text AA retain their existing selection and behavior. Earlier DU14 timings
above document the superseded build.

Host tests verify that Fast selects the complete waveform with MODE_DU; the
actual waveform test checks all 256 old/new transitions across all 20 phases.
The Metalio build passes (52.785 seconds). App:
`/tmp/inx-metalio-strong-fast-du20.bin` (6083328 bytes), SHA256
`9b6dc3e2d64e8d9c553cd5d3c50b21998d9e997b58634bb6d31b969fb2cd7798`.
Build log: `/tmp/inx-metalio-strong-fast-du20-build.log`.
The app-only flash at `0x10000` completed and its hash verified. Flash log:
`/tmp/inx-metalio-strong-fast-du20-flash.log`. Startup GC16 succeeds (839 ms)
with no faults/assertions in the 45-second serial capture:
`/tmp/inx-metalio-strong-fast-du20-live.log`. No ordinary Fast action occurred
in that capture, so DU20 runtime timing and visual cleanup strength are not
measured yet. Host tests verify its actual selection and complete transition
set. The pre-existing unrelated A4 harness still lacks micros/Serial stubs.

## Fast DU24 extension

Fast now selects a separate 24-phase DU profile. It preserves vendor DU phases
0–17, repeats driving phase 17 four additional times, then runs the original
closing phases 18–19 as phases 22–23. It is one differential pass, without a
separate cleanup render or GC16 pass. A full black-to-white or white-to-black
transition receives 22 driving phases instead of 18. This is an explicit
extension of the vendor table, not a claim that the vendor supplies DU24.

The source DU20, DU14, DU8, full GC/GL and the three spatial AA profiles keep
their original data/counts. The new profile is prepared lazily after normal
waveform initialization; its data/descriptor are only referenced by the new
Fast getter. The manifest records additions in my_waveform.c/.h with original
and installed hashes.

Tests compile the real waveform module and check all 256 transitions across
all 24 phases, the preserved closing phases, repeated getter calls, the
unchanged original profiles and the three AA profile counts. The Metalio build
passes (59.812 seconds). App: `/tmp/inx-metalio-fast-du24.bin`
(6083488 bytes), SHA256
`771dd16c06719c8cad41e27377ca80bc6bfbb645f6aad53c21e418371fef7460`. Build log: `/tmp/inx-metalio-fast-du24-build.log`.
Affected display/EPDiy suites pass; the unrelated A4 mock still lacks its
micros/Serial stubs. USB connection is pending for flash and live validation.

## Ultra window packing and combined AA/HQ page

The Ultra window caller supplied full-panel 4bpp data to an API that reads a
tightly packed window. GfxRenderer now crops physical native rows into a
window-sized payload after mapping orientation and alignment. This fixes the
wrong source pixels/stride that could replace an image with a blank area.
FreeInkDisplay window inversion also now touches only `(w*h+1)/2` bytes, rather
than the full-panel size, so tight payloads remain in bounds in inverted mode.

When text AA and High/Ultra images are enabled, Metalio composes AA text and
all native-quality JPEG/PNG images in one 4bpp page buffer, then submits one
full-page quality waveform. There is no B/W base display, separate AA display
or image-window display for a successfully composed page. This covers normal
and prepared page turns. Slow-image placeholders are bypassed for this path,
and image decoding/cache hits only write pixels until the single commit.
Stored marks/search controls can join the same page. Original paths remain
available as a fallback if an image format, allocation, decode or submission
fails; incomplete image sets do not silently commit a partial page.

After commit, a thresholded B/W copy of the actual full native page is synced
to facade buffers without another waveform. This avoids restoring the earlier
blank image placeholder during a later sync. Cached native images copy only
their exact logical image rectangle into composition, preserving AA outside
the rectangle. Standalone Ultra with AA disabled keeps the corrected image
window path.

Host checks under ASan/UBSan cover all rotations, cropped/clipped/odd rectangles,
image/text pixel preservation, inverted tight-window bounds, B/W baseline sync,
normal/prepared single-commit paths, JPEG/PNG/progressive/cache handling, multiple
images and failure fallbacks. Commands: `python3 test/metalio_gray16_page/run.py`
and `python3 test/metalio_gray16_page/pipeline.py`. Driver/manual refresh checks
also pass. The unrelated A4 harness still lacks micros/Serial mocks; the EEGO
watchdog harness references the absent EegoImageWorkBudget.h header.

The Metalio build passes (47.138 seconds, after the complete header rebuild).
App: `/tmp/inx-metalio-ultra-combined.bin` (6085360 bytes), SHA256
`502dd73f48f20a358fa94affa1141d2724a1bfc2436219ced94e97dc4f831074`.
Build log: `/tmp/inx-metalio-ultra-combined-final-build.log`. App-only flash at
`0x10000` completed and its hash verified. Flash log:
`/tmp/inx-metalio-ultra-combined-flash.log`. This installs Fast DU24 as well.

Startup GC16 succeeds (838 ms, `result=0x0`). The first serial capture lost the
USB connection during a subsequent text-page turn, before an image page was
observed; it contains no reported assertion or stream fault. Image-page runtime
verification remains pending reconnection. Log:
`/tmp/inx-metalio-ultra-combined-live.log`.

The reconnect capture subsequently verifies four combined JPEG image pages.
For each `images=1 high_quality=1 text_aa=1` page, exactly one successful GC16
run occurs before `[EPUB][GRAY16-PAGE] text_aa=1 hq_images=1 window=0 shown=1`.
There is no image-window draw in any of those four page submissions. The
quality runs take 837–839 ms; full cached page render takes about 1.77 seconds
in the last example. No stream fault or assertion appears. Log:
`/tmp/inx-metalio-ultra-combined-reconnect-live.log`. The serial connection
was removed again after those successful page turns. Standalone Ultra cropping
is verified by the native-window pixel tests; visual appearance remains a
device check.

## Remove Ultra image GC16 black reset

The requested change concerns the Ultra image waveform, not the boot cleanup.
The boot-only GC16 override remains intact. Quality native images and combined
AA/HQ full pages now identify themselves as gray requests and use the complete
16-level GL mode from MY_WAVEFORM. They still run one full-page quality update;
there is no separate reset pass. The 8-gray fast image profile is not substituted
for quality. Explicit B/W Full/Half, manual, resync and boot cleanup keep GC16.

The GL table leaves white-to-white pixels undriven except for the existing
white tick, unlike the GC16 black/reset sequence. Table tests check that no
retained-white GL action drives black. Driver-call tests verify MODE_GL16 for
quality images and the combined page, no clear/GC16 recovery after a failed
image draw, and preserved boot/manual GC16 behavior. The window-packing and
combined-page regression suites pass. The unrelated A4 host mock failure
remains as documented above. The Metalio build passes (52.609 seconds).
App: `/tmp/inx-metalio-ultra-no-black.bin` (6085392 bytes), SHA256
`cba9bc59e90a592292135992f693f4c838e28b97d14f12988fa7ef43e74786f7`. Build log: `/tmp/inx-metalio-ultra-no-black-build.log`.
USB connection is pending for app-only flash and live mode validation.

## Restore previous Fast conditioning while retaining sleep handling

The supplied [mac-ganibo/epdiy repository](https://github.com/mac-ganibo/epdiy)
resolves HEAD to `c61789ac1bcc18fa8fc749c9795b46956a371e1a`. That revision's
`complete_du_build()` adds white drive to neutral even phases for white-ending
transitions and reinforces unchanged endpoint pixels within 20 phases. Its SDK
consumer submits Fast with `epd_hl_update_screen_full(..., MODE_DU, ...)`, so
unchanged pixels actually receive those pulses. The current DU24 differential
path used dirty masks, suppressed unchanged white transitions and had four
additional driving phases: more phases did not reproduce the old cleanup.

The old builder is now copied with only table/function names changed into
`my_waveform_conditioned_du()`. Ordinary Fast selects this separate 20-phase
profile with full-frame MODE_DU coverage and logs `Fast-DU20Clean`. Existing
source DU20/DU24, GC/GL, Ultra and AA builders retain their data/counts. There
is no additional clear/GC16 render. The selected waveform uses four fewer
phases than DU24. Actual speed still includes current panel power-up overhead.

The previous SDK kept panel rails/VCOM active between Fast frames. That
power-session policy is not imported. Current per-draw power-off and complete
sleep bus parking remain in place. Board/TPS shutdown, LCD driver shutdown and
HAL sleep source hashes are unchanged. This preserves the current shutdown
implementation; it does not prove that the older conditioning pulses cannot
affect sleep retention on the physical panel.

The host waveform test checks all 256 old/new transitions across all 20 phases,
including 10 white-to-white and 5 black-to-black conditioning phases. Driver
call tests require full-frame MODE_DU and reject differential-mask submission
for Fast. GC/GL/AA profile counts remain covered. The Metalio build passes
(52.206 seconds). Build log:
`/tmp/inx-metalio-fast-c617-conditioning-build.log`.

Conditioning app: `/tmp/inx-metalio-fast-c617-conditioning.bin`
(6085584 bytes), SHA256
`2b418428f6e508c5445b55ddbc682c67b82d86c5187db7f89106ea24439ee88d`.
The app-only flash at `0x10000` completed and its hash verified. Flash log:
`/tmp/inx-metalio-fast-c617-conditioning-flash.log`. A PlatformIO serial monitor
held the port; it was stopped to release USB for flashing. The new display and
EPDiy host suites pass; the pre-existing A4 mock still lacks micros/Serial
declarations.

The live capture records 17 successful `Fast-DU20Clean` updates, each taking
387–389 ms for the waveform, with `result=0x0` and `power=off`. Display submission
also includes power/setup overhead (about 480–485 ms in the later browsing
updates). Boot GC16 succeeded. Two short power-button presses requested GC16
manual refreshes; this capture does not establish a sleep-entry test. No stream
fault, assertion or backtrace appears before USB disconnect. Log:
`/tmp/inx-metalio-fast-c617-conditioning-live.log`. Visual cleanup and sleep
retention remain physical-panel checks.

## Idle gray residue after the conditioning trial

The user reports gray residue slowly appearing after 10–15 seconds of awake
idle on the c61789a conditioning build. Successful serial draw results did not
establish physical retention. In the restored algorithm, unchanged white pixels
receive ten white-drive phases and unchanged black pixels receive five black
phases on every Fast submission. The white reinforcement also drives phase 18,
which is neutral in the original vendor table. These are differences to isolate;
the observation alone does not prove which pulse causes the drift.

Ordinary Fast now selects `my_waveform_vendor_du()`, referencing the original
immutable `my_wm_du` table directly. All 20 phases and all original transitions
are preserved, including neutral unchanged endpoints and neutral closing phases
18/19. The conditioning table and builder have been removed. Full-frame DU
submission, per-draw power-off, bus shutdown and sleep handling are unchanged.
No added cleanup render or GC16 pass is introduced, and AA/Ultra paths retain
their existing profiles.

`test_fast_du_vendor.py` compiles the real waveform module and checks every
transition/phase against the original vendor table, endpoint/closing neutrality,
gray-to-endpoint driving and unchanged GC/GL/AA profile lengths under ASan/UBSan.
The driver-call harness still requires a single full-frame DU submission and
power-off, with no automatic clear/GC16 on failure. Physical awake-idle and sleep
retention need a device check on this replacement profile.

The Metalio build passes (61.747 seconds). The display/EPDiy host suites pass
except for the previously documented unrelated A4 mocks missing `micros`/`Serial`.
Board/TPS shutdown, LCD driver shutdown and HAL sleep source hashes still match
the pre-conditioning build. Build log:
`/tmp/inx-metalio-fast-vendor20-idle-build.log`. App:
`/tmp/inx-metalio-fast-vendor20-idle.bin` (6085296 bytes), SHA256
`9a68af791079033195c32bb31347356d69136636fda3de96696ac0f68a63ef22`.
App-only flash at `0x10000` completed and the written hash verified. Initial
`usb-reset` handshakes lost the port before any erase/write; the `default-reset`
handshake succeeded. Flash log:
`/tmp/inx-metalio-fast-vendor20-idle-flash-default.log`. The completed 100-second
capture is in `/tmp/inx-metalio-fast-vendor20-idle-live.log`; boot GC16 succeeds
(839 ms, `result=0x0`, `power=off`). Thirteen Fast updates succeed at 388–389 ms
per waveform, each reporting `power=off`, followed by over 50 seconds without
another logged redraw. No stream fault, assertion or backtrace appears, and
the capture closes the serial port normally. Visual idle retention is not yet
established; serial success alone cannot confirm whether gray residue stopped.

## Stronger Fast cleanup with neutral endpoints

The user judged the original 20-phase vendor cleanup too weak and requested
strong cleanup. Fast now uses `my_waveform_strong_du()` with 24 phases. Its source
is the immutable vendor DU table, rather than `s_du_data`, so the complete-DU
builder's unchanged-black reinforcement is excluded. Original phases 0–17 are
followed by four repeats of phase 17 and the original neutral phases 18/19.
Every changed gray-to-black/white transition receives four extra driving phases;
black-to-white and white-to-black increase from 18 to 22 driving phases.
Unchanged black/white pixels and the final two phases remain neutral.

This is one full-frame DU submission, logged as `Fast-DU24Strong`. It adds no
separate clear or GC16 pass. Current per-draw power-off, board shutdown, sleep,
AA and quality-image behavior are unchanged. The real-waveform test checks every
transition across all 24 phases, four added drive phases for every changed
endpoint, neutral unchanged endpoints/tail and unchanged GC/GL/AA profile lengths.
Physical cleanup and idle/sleep retention still require a device check.

The Metalio build passes (59.167 seconds), and the display/EPDiy host suites
pass apart from the known unrelated A4 mocks missing `micros`/`Serial`. Shutdown
and sleep source hashes remain unchanged. Build log:
`/tmp/inx-metalio-fast-du24-neutral-build.log`. App:
`/tmp/inx-metalio-fast-du24-neutral.bin` (6085392 bytes), SHA256
`11659f72e407d00285721ebae8ee534438cb41efce29db9b350e390eff3f837c`.
App-only flash at `0x10000` completed and the written hash verified. Flash log:
`/tmp/inx-metalio-fast-du24-neutral-flash.log`. The completed 75-second capture
is in `/tmp/inx-metalio-fast-du24-neutral-live.log`. Eight Fast updates succeed
at 452–453 ms per waveform with `result=0x0` and `power=off`; boot GC16 succeeds
at 838 ms. No stream fault, assertion or backtrace appears. Over 40 seconds of
serial quiet follow the last Fast submission, and the serial port closes
normally. Physical cleanup and idle/sleep retention validation remain pending.

## Restore the preferred old cleanup after both weaker trials

The user still judged the transition-only DU24 cleanup too weak and explicitly
preferred the old cleanup. Fast again selects `my_waveform_conditioned_du()`:
the exact c61789a 20-phase builder and full-frame MODE_DU coverage. The white
conditioning reaches unchanged backgrounds (ten white-to-white pulses), and
black-to-black receives five reinforcement pulses. This is the actual preferred
table, including its original final-phase behavior, rather than an approximation
that only extends changed-pixel drive. GC/GL/AA and shutdown/sleep code remain
unchanged. The previously reported 10–15-second idle gray residue is unresolved;
restoring cleanup is not evidence of a retention fix.

The host test compares all 1280 LUT bytes against the frozen SHA256 of a table
compiled from c61789a's own builder and DU header:
`62713444c98f503f27b49a624f0f3baa01ab3c9f7422c1e0059695703e52599c`.
The original DU20 and transition-only DU24 references remain unselected.

The Metalio build passes (60.500 seconds), and the display/EPDiy suites pass
apart from the known unrelated A4 mocks missing `micros`/`Serial`. The old-table
byte comparison and GC/GL/AA profile checks pass. Shutdown and sleep source hashes
are unchanged. Build log: `/tmp/inx-metalio-fast-old-cleanup-build.log`. App:
`/tmp/inx-metalio-fast-old-cleanup.bin` (6085584 bytes), SHA256
`8fc738065c3e0b70ad5c91877de9d2c3996cc3fd2f1ecaaf548945573d17e4c9`.
App-only flash at `0x10000` completed and the written hash verified. Flash log:
`/tmp/inx-metalio-fast-old-cleanup-flash.log`. The first live capture lost USB
after successful boot GC16, before a Fast draw. The reconnect capture completes
normally and verifies 15 `Fast-DU20Clean` updates at 388–389 ms per waveform,
each with `result=0x0` and `power=off`; boot GC16 succeeds at 839 ms. No stream
fault, assertion or backtrace appears. Log:
`/tmp/inx-metalio-fast-old-cleanup-reconnect-live.log`. Preferred cleanup and
physical retention feedback remain pending; the reported drift is unresolved.

## Preserve old cleanup and test a second neutral closing phase

The user reports lighter gray drift with the restored preferred cleanup. The
original vendor table has two neutral closing phases (18/19); old conditioning
adds white drive at phase 18, leaving only phase 19 neutral. The selected trial
keeps all original 20 cleanup phases byte-for-byte and appends one neutral phase
inside the same full-frame DU run. It logs `Fast-DU20CleanTail` and has 21 phases
total, with neutral phases 19/20. All ten white and five black reinforcement
pulses remain intact. No cleanup pulse is removed or rescheduled, no second
render occurs, and power/shutdown/sleep/AA behavior is unchanged.

The conditioned profiles share the same initialized table, with 64 extra zero
bytes for the neutral tail. The 20-phase reference remains available; tests
verify its original frozen hash, compare all 20 phases of the selected profile
against it, check every action in the last two phases is neutral, and retain
GC/GL/AA and single-DU/power-off checks. This tests a closing-phase difference;
it does not establish that a neutral scan discharges the panel or fixes drift.

The Metalio build passes (59.338 seconds). The display/EPDiy suites pass apart
from the known unrelated A4 mocks missing `micros`/`Serial`. Shutdown and sleep
source hashes remain unchanged. Build log:
`/tmp/inx-metalio-fast-old-cleanup-tail-build.log`. App:
`/tmp/inx-metalio-fast-old-cleanup-tail.bin` (6085648 bytes), SHA256
`21ae9558ae5ef63aa40e74b52848589897e83b6a7d47049b123a8e9c271f63f3`.
App-only flash at `0x10000` completed and the written hash verified. Flash log:
`/tmp/inx-metalio-fast-old-cleanup-tail-flash.log`. The completed 75-second
capture in `/tmp/inx-metalio-fast-old-cleanup-tail-live.log` records 16 successful
Fast updates at 404–405 ms per waveform with `result=0x0` and `power=off`. Boot
GC16 succeeds at 833 ms; there is no stream fault, assertion or backtrace.
The first seven Fast updates are followed by about 47 seconds before the next
Fast submission. The capture closes the serial port normally. This remains an
unconfirmed retention trial; serial success does not establish visible stability.

## Remove the neutral-tail trial after texture feedback

The user reports a light-gray texture on the neutral-tail trial. That feedback
does not identify its cause, but the extra neutral phase did not establish a
retention fix. The added profile, phase and API are removed; Fast again selects
the exact preferred 20-phase cleanup. The original-table hash check, driver
selection and manifest are restored accordingly. There are no further waveform
or power/timing changes in this rollback. Light-gray drift/texture remains
unresolved; a close-up of the actual pattern is needed to distinguish spatial
texture from remnants of earlier content before choosing another change.

The rollback uses the previously built, tested old-cleanup app:
`/tmp/inx-metalio-fast-old-cleanup.bin`, SHA256
`8fc738065c3e0b70ad5c91877de9d2c3996cc3fd2f1ecaaf548945573d17e4c9`.
Its hash was rechecked before flashing. App-only flash at `0x10000` completed and
the written hash verified. Log: `/tmp/inx-metalio-fast-texture-rollback-flash.log`.
The 15-second boot capture completes normally with successful boot GC16 at
834 ms (`result=0x0`, `power=off`) and no stream fault, assertion or backtrace.
It contains no Fast submission. Log:
`/tmp/inx-metalio-fast-texture-rollback-live.log`. The display/EPDiy rollback suites
pass except the known unrelated A4 mocks missing `micros`/`Serial`; current
shutdown/sleep source hashes are unchanged.

The user describes the texture as fine dots or grain. A temporary diagnostic,
`/tmp/inx-white-grain-diagnostic.py`, feeds a uniform 1216-pixel white-to-white
row through the production S31 LUT builder, pair expansion and output converter
for every restored cleanup phase. Every output pixel in each phase receives the
same expected white/neutral action (`0xAA` or `0x00` packed output); there is no
alternating/dither pattern for that input. The old LUT frozen-hash comparison
also passes under ASan/UBSan. This does not measure the actual device framebuffer,
physical bus or glass; it does not establish the cause of the visible grain.
A close-up of the affected white area is still needed before further tuning.

## Gray returns after successful manual GC16 while idle

The user reports that manual refresh clears the screen to white, then it turns
gray again without another refresh. The live comparison verifies manual GC16
submissions at 835/834 ms, including a roughly 33-second gap after the second
one before another Fast submission. All return success and power-off, with no
assertion/backtrace/stream fault. Log:
`/tmp/inx-metalio-gray-manual-comparison-live.log`. This means the visible drift
also follows GC16; changing only Fast cleanup cannot explain or establish a fix.
No framebuffer history mismatch was found: ordinary Fast rebuilds the target
from B/W, and successful full submissions copy the complete target to history.

The [TPS65185 datasheet](https://www.ti.com/lit/ds/symlink/tps65185.pdf), sections
8.3.1 and 8.3.4, specifies the configured down strobes followed by a further
100-ms active-discharge interval. Default DWNSEQ1=0xE0 takes
3+6+24+48+100=181 ms. WAKEUP low does not itself truncate that interval: the
chip finishes it before sleep. However, restarting it can shorten discharge,
and cutting its supply too soon prevents completion. The existing adapter
returned after 1 ms and its sleep path waited 120 ms before the supply cut.

The new board diagnostic reads actual DWNSEQ1 before shutdown and waits for
its full configured interval plus a 20-ms guard after lowering the control
lines. It then probes REVID and logs `awake_after` (I2C response, not a voltage
measurement). A failed sequence read uses the longest possible delay, 2430 ms;
already-off calls skip the extra wait. This serializes draws/restarts and supply
cut after discharge, and keeps CPU restoration until after that interval.
Default settings add about 201 ms to each completed draw during this diagnostic.
The preferred old Fast table, all GC/GL/AA paths, bus parking and HAL sleep code
remain unchanged. This corrects the incomplete discharge budget; whether it
fixes the observed idle gray still needs physical validation.

The board host suite checks default/minimum/maximum intervals, failed-read
fallback, already-off calls, XOE lead time, and parking/supply-cut ordering.
The original 20-phase cleanup hash and driver/manual/sleep checks are retained.

Those checks pass, including ASan/UBSan board timing/failure-path tests. The
Metalio build passes (50.548 seconds). Build log:
`/tmp/inx-metalio-complete-discharge-build.log`. Diagnostic app:
`/tmp/inx-metalio-complete-discharge.bin` (6086080 bytes), SHA256
`58bf0f1ab62008565ab725732e76a9d60c11ce8172d3b3ffb8a077c01a6c99f9`.
App-only flash at `0x10000` completed and the written hash verified. Log:
`/tmp/inx-metalio-complete-discharge-flash.log`. This is a board-shutdown change;
LCD shutdown, HAL sleep and the preferred 20-phase Fast LUT are unchanged.

The completed 90-second capture in `/tmp/inx-metalio-complete-discharge-live.log`
records DWNSEQ1=0xE0 on all 12 shutdowns, a 201-ms wait, and an I2C response after
each wait. The `awake_after=1` field only establishes an ACK/read response; it
does not establish actual rail voltage or a fully active chip. Nine Fast draws
succeed at 601 ms including shutdown/probe overhead; manual GC16 succeeds at
1047–1048 ms. There is no stream fault, assertion or backtrace. The serial port
closes normally.

On this installed build the user explicitly confirms that, after several Fast
updates and a manual refresh, the white background stays clear through the
20-second idle observation. This is the first positive physical result in this
comparison and preserves the preferred strong cleanup. Keep this known working
build in place. It supports the complete-discharge wait as the effective change
in this test; it does not by itself measure rails or identify the exact internal
mechanism. The current cost is approximately 0.2 seconds per completed refresh.

## Residual light haze: STV idle-low and full shutdown readbacks

The user subsequently reports very light, tolerable graying and wants a pure
white background. The complete-discharge build remains the baseline; this
feedback supersedes interpreting the earlier 20-second result as a complete fix.

The LCD scan routine explicitly leaves the vertical-start GPIO (STV/SPV) high
after starting each frame. `boardPowerOff()` clears `state->ep_stv`, but
`boardSetCtrl()` only drives XOE and MODE, so that flag did not pull the physical
STV pin low. The new board change explicitly drives PIN_SPV low after gating
XOE/MODE and before the 12-us lead and TPS control shutdown. It leaves the LCD
bus initialized; the next scan's existing STV/CKV preamble is unchanged. This
targets one signal that remained high into the unpowered interval, without
changing cleanup pulses or the now-established discharge wait. Its effect on
the remaining visible haze requires a device check.

The diagnostic also replaces the ACK-only error with readbacks of REVID,
ENABLE, PG, VCOM code and the expander's actual TPS-control, power-good and supply
input bits. An I2C ACK alone is not treated as proof that rails remain active.
These are digital status/readback values, not analog voltage measurements.
The board host test now requires STV low before the TPS rails drop and retains
the configured-delay/failure-path and supply-cut checks. The original Fast LUT
hash and GC/GL/AA/manual paths remain unchanged.

The board, application sleep, driver/manual and original-cleanup hash checks
pass. The Metalio build passes (48.687 seconds), with no board compiler warnings.
Build log: `/tmp/inx-metalio-stv-idle-low-build.log`. App:
`/tmp/inx-metalio-stv-idle-low.bin` (6086160 bytes), SHA256
`ab111b1014480e705868169ce9de2f42b1a9b17dcb932d63a4f8f7a681ef118c`.
App-only flash at `0x10000` completed and the written hash verified. Flash log:
`/tmp/inx-metalio-stv-idle-low-flash.log`. The capture lost USB after successful
boot GC16 (1041 ms including shutdown), before any Fast submission. The available
shutdown snapshot reports REVID=0x65, ENABLE=0x20, PG=0x00, VCOM code=0x078,
actual TPS control inputs=0x0000, power-good input low and supply input high;
all reads succeed with the 201-ms wait. Log:
`/tmp/inx-metalio-stv-idle-low-live.log`. There is no reported assertion or
backtrace. At this point USB is absent and the visual 30-second haze comparison
is pending. PG=0 means none of the monitored rails report in-regulation; ENABLE
still requests the V3P3 switch. Neither fact is an analog voltage measurement.

The user subsequently confirms on this installed STV-idle-low build: after Fast
browsing, one manual refresh and 30 seconds untouched, the background stays clear
white and the faint haze is gone. Keep this exact build as the new physical
baseline. It preserves the original strong cleanup and complete-discharge wait;
no V3P3-switch change is made based solely on its enabled-bit readback. This is
positive validation for the stated 30-second test, not an unmeasured long-duration
or deep-sleep claim. USB did not provide Fast runtime logs in this capture, so
the browsing/idle result is the user's physical observation.

## Longer observation still drifts: finish logic-supply shutdown

The user later reports drift during longer testing. The previous 30-second
positive observation is not a complete fix. Keep the original strong 20-phase
cleanup and the configured discharge wait, and address the measured ENABLE=0x20
state (V3P3 switch still requested on after HV shutdown).

After the full discharge interval, normal frame power-off now deinitializes the
stopped LCD/RMT bus once and drives all panel data/control pins low. It then
reads ENABLE and PG. Only when no HV regulator/VCOM enable bits remain requested
and no monitored rail reports power-good does it clear the V3P3 enable bit.
Read/write failures and live-HV status leave that switch alone and report the
failure. This avoids switching off panel logic while its inputs remain high.
The shutdown snapshot is taken afterward to verify the new register state.

On the next draw, all bus pins remain low while the existing TPS power-up
sequence and ENABLE/VCOM setup run. LCD/RMT are reinitialized only after power
good and before XOE is enabled. The existing framebuffer history is retained;
there is no added clear, GC16 pass, new waveform or sleep image redraw.
Sleep reuses the parked bus, adds its GPIO holds and cuts P05/P14 without a
second LCD deinitialization. Already-off calls are idempotent.

The production board host harness checks 25 complete shutdown/restart cycles,
restoration only after power-good, repeated shutdown/sleep, configured/default/
maximum waits, and read/write/live-HV guards. Application sleep ordering, driver
submission/manual checks and the exact original-cleanup hash remain covered.
This is a further hardware-shutdown trial; longer visible retention is still
required before calling the drift resolved.

Those checks pass, including the original LUT's frozen hash. The Metalio build
passes (49.764 seconds). Build log:
`/tmp/inx-metalio-complete-idle-off-build.log`. App:
`/tmp/inx-metalio-complete-idle-off.bin` (6086896 bytes), SHA256
`6fc29bc1a4877e1edff82dae547d2aa8f12e7508e536211e69a30b06d33f3400`.
App-only USB flash is in progress. The previous STV/discharge build remains
available at `/tmp/inx-metalio-stv-idle-low.bin` for rollback.

That trial failed on hardware: after successful boot cleanup and ENABLE=0x00,
the TPS stopped responding on subsequent power-up attempts. The user reported a
new display/refresh problem. Logs show repeated power-on retries and Fast
`result=0x400`. The combined logic-cutoff/per-frame-reinit change was removed
immediately and the exact previous STV/discharge app was reflashed with its
hash verified. Logs: `/tmp/inx-metalio-complete-idle-off-live.log` and
`/tmp/inx-metalio-idle-off-rollback-flash.log`. The rollback live capture confirms
15 successful Fast updates at 590–592 ms including shutdown, manual GC16 at
1036 ms and the previous ENABLE=0x20/PG=0x00 state. It has no reported assertion,
backtrace or stream fault. The precise cause of the failed power-up is not
isolated between the two changes; neither is kept.

## Isolate bus pad parking while retaining logic supply and peripherals

The user requests continuation. This trial only disconnects the stopped LCD
and CKV output routes from the panel pins and drives those pads low after the
existing discharge wait. It retains the LCD/RMT/DMA allocations, clocks,
callbacks, frame state and logic supply. On the next draw the original GPIO/
IOMUX routes reconnect after rails are ready and before XOE. There is no
per-frame peripheral deinit/reinit or V3P3 cutoff. Full sleep still deinitializes
the bus and holds pins as before. Old strong cleanup, its exact LUT bytes and
the 201-ms default discharge wait are unchanged.

The production pad-routing harness checks all 13 data/clock/control GPIOs over
25 park/restore cycles, including idempotent calls. The board harness checks
25 powered restore cycles, readback failures, failed power-good and sleep-only
resource teardown. This is a retention trial, not a confirmed drift fix.

The Metalio build passes (52.818 seconds); the ELF contains the new pad API and
route-restoration helper. Board/pad-routing, application sleep, all EPDiy and
display host suites pass apart from the known unrelated A4 mocks missing
`micros`/`Serial`. The exact original-cleanup LUT hash is unchanged. Build log:
`/tmp/inx-metalio-pad-only-idle-build.log`. App:
`/tmp/inx-metalio-pad-only-idle.bin` (6086528 bytes), SHA256
`52883bc63bb555c0a153b947653564956b647a8690e1134f68a30210955d935a`.
USB is absent, so flashing/live verification is pending reconnection.

After reconnection, the app-only flash completed with hash verification. The
first boot GC16 succeeds, but subsequent power-on attempts fail waiting for
power-good before pad routes reconnect. The log shows `result=0x400`; no successful
Fast submission was captured. The prior STV/discharge app is being restored.
Log: `/tmp/inx-metalio-pad-only-idle-live.log`; rollback flash:
`/tmp/inx-metalio-pad-only-rollback-flash.log`. This disproves treating full
peripheral reinit or logic cutoff as necessary for the observed failure: the
late pad-reconnect order alone is sufficient in this test.

The corrected trial restores the original vendor order by reconnecting pad
routes before TPS power-up begins, while still parking only pads during idle.
It leaves logic supply, resources, waveforms and the complete-discharge wait
unchanged. The board host harness now checks reconnect-before-power over 25
cycles and the failed-power-good path. Hardware verification remains pending.

The rollback app flash completed and its written hash verified. The corrected
build passes (49.571 seconds), including pad-routing, 25 board cycles, sleep and
the unchanged original cleanup hash. App:
`/tmp/inx-metalio-pad-before-power.bin` (6086528 bytes), SHA256
`13b69b4b79d38d677ac06a003c77001fa4280a3336e1810da9606eade38e8207`.
Build log: `/tmp/inx-metalio-pad-before-power-build.log`. Corrected app-only
flash at `0x10000` completed and the written hash verified. Flash log:
`/tmp/inx-metalio-pad-before-power-flash.log`. Live capture is running in
`/tmp/inx-metalio-pad-before-power-live.log`; the first GL16 and repeated Fast
submissions succeed without the previous power-up failures. The two-minute
physical retention check remains pending.

The user confirms on this corrected GPIO-only build that the screen stays clear
white for the full two-minute test after repeated Fast browsing and manual
refresh. Repeated Fast, manual GC16 and GL16 submissions all succeed in the live
capture without power-good timeouts, stream faults, assertion or backtrace.
Keep this exact build as the new baseline; it leaves the logic supply and
peripheral resources intact, and retains the preferred strong cleanup. This
validates the stated two-minute observation, not indefinite or sleep retention.

The 180-second serial capture completes normally and closes USB: 18 successful
Fast updates at 590–591 ms including shutdown, two GC16 updates at 1036–1041 ms,
and four spatial text-AA GL16 updates at 2194–2207 ms. All report `result=0x0`;
there are no captured power-good failures, stream faults, assertions or
backtraces. Post-draw snapshots retain ENABLE=0x20, PG=0x00 and actual TPS control
inputs=0x0000. The successful visual result is the user's observation; this
capture includes further browsing and does not itself prove an uninterrupted
two-minute idle interval. No additional firmware changes follow that result.

## Rebase text-AA animation speeds after clean-retention confirmation

The user confirms clean operation without gray drift and requests the current
Fast animation become Slow, with quicker Normal and Fast. The three profiles
now share the previous Fast wipe: 8 DU erase phases followed by the same trimmed
37-phase from-white GL sequence. Slow keeps all 45 local phases exactly (54
scans including the nine-band delay). The GL sequence begins with 11 phases
where every target's from-white action is neutral. Normal omits six of those
empty phases and Fast omits all eleven, yielding 39/34 local phases and 48/43
total scans. Every nonzero erase/gray action, all 16 distinct target sequences
and the three ending hold phases are retained. Spatial band/direction behavior,
per-phase scan timing, native quality-image profiles and Fast B/W cleanup do
not change. Neutral-gap compression is confined to animated GL profiles.

The new Slow LUT is frozen against the previously working Fast hash:
`64d3ed230f72d0418452332e1439c90e45332b1b637082ce689cbddfc9a9eaa4`.
The speed test verifies that byte match, exact skipped-neutral positions,
all 256 transitions' driving-action order, 16 target sequences and ending holds.
The cached spatial tests exercise all new profiles in both axes/directions.
Source hashes confirm board shutdown, LCD GPIO parking, spatial conversion,
driver mode selection and HAL sleep are unchanged. The existing old-cleanup
LUT frozen-hash test remains in place.

All EPDiy host suites pass, including prepared spatial pixels in both axes and
directions, pad parking and the new speed checks. The Metalio build passes
(52.578 seconds). Build log:
`/tmp/inx-metalio-animation-rebase-build.log`. App:
`/tmp/inx-metalio-animation-rebase.bin` (6086560 bytes), SHA256
`81a396da500203b2830c45b525abb021953de9ef84831c6f91a0fedee129ce63`.
App-only flash at `0x10000` completed and the written hash verified. Flash log:
`/tmp/inx-metalio-animation-rebase-flash.log`. Live capture is running in
`/tmp/inx-metalio-animation-rebase-live.log`. The known clean-retention build is retained at
`/tmp/inx-metalio-pad-before-power.bin` for rollback if needed.

The first speed revision's Fast setting completes eight animated page updates
at 1474–1475 ms including shutdown, without driver faults, but the user requests
more speed. The next revision keeps Slow exactly as the old Fast and removes
the full eleven-phase neutral GL gap for both Normal and Fast. Fast shortens
its initial DU erase to four phases (Normal/Slow retain eight). Local phase
counts become 45/34/30. Speed flags select 10/6/4 sweep bands, reducing the
staggering overhead to nine/five/three scans, for 54/39/33 scans total.

Every gray drawing action and all three ending holds remain intact. The Fast
erase is intentionally shorter, so previous-page clearing must be checked
visually. The ordinary strong B/W Fast cleanup and all idle/power-off code remain
unchanged. Spatial host tests cover each profile's actual band count on both
axes/directions, comparing all prepared pixels against scalar waveform actions.
Driver tests verify the speed flags reach the spatial render request. Slow's
old-Fast hash, all 16 gray sequences, gray-action order and unchanged Fast B/W
cleanup hash are checked independently.

The EPDiy/display host suites pass except the known unrelated A4 mocks missing
`micros`/`Serial`. The speed flags are explicitly enumerated in EpdDrawMode;
the driver-call harness passes with UBSan set to halt on errors. The final
Metalio build passes (47.831 seconds). Build log:
`/tmp/inx-metalio-animation-quicker-final-build.log`. App:
`/tmp/inx-metalio-animation-quicker.bin` (6086576 bytes), SHA256
`8cfa3beb964aa42b6e1df9448c9a8eb1cf71fc0d0f172481585b7dbc64816167`.
App-only USB flash is in progress.

The user reports excessive text ghosting on the shorter-erase/wider-band trial
and explicitly requests the previous faster animation version. That trial is
reverted. The exact first animation-rebase app has been reflashed:
`/tmp/inx-metalio-animation-rebase.bin`, SHA256
`81a396da500203b2830c45b525abb021953de9ef84831c6f91a0fedee129ce63`.
Its hash is verified before flash. Slow/Normal/Fast return to 45/39/34 local
phases (54/48/43 scans), eight erase phases and the original ten sweep bands.
All actual erase/gray pulses and ending holds are retained at every speed.
The larger speed-trial flags, band-count changes and shortened erase are
removed from source; shutdown and GPIO parking remain unchanged.

App-only rollback at `0x10000` completed and the written hash verified. Log:
`/tmp/inx-metalio-animation-rollback-flash.log`. Restored speed/pixel equivalence,
original cleanup hash, source provenance and strict driver-call checks pass.
The restored board shutdown, LCD pad parking, spatial helper, driver and HAL
source hashes match the working baseline saved before the animation changes.
The startup capture records successful boot GC16 at 1041 ms with all shutdown
readbacks matching the previous state, then USB disconnects before an animated
page submission. Log: `/tmp/inx-metalio-animation-rollback-live.log`. The flashed
app is byte-identical to the earlier first-rebase artifact already measured at
1474–1475 ms for Fast. No further speed changes are made.

## Native AA and selected animation on mixed/spacer image pages

The supplied EPUB's prologue is `I_am_Malala__The_Story_of_the_G_split_005.html`;
its only image is `images/00021.jpg`, a 53-by-1-pixel spacer. A non-PNG image
can select the medium-image pass even when it does not need grayscale itself
(including High/Ultra mode when no image qualifies for the HQ pass). That path
used a two-plane text fallback and passed a boolean instead of the selected
animation style: Left to Right (2) became true (1), selecting the wrong axis.
This explains the page-specific behavior without changing the user's EPUB.

Both normal and prepared Metalio turns now compose these mixed/medium pages
using native Gray16 text, retain the selected style/reverse/speed, and submit
one page run. Tiny spacers, B/W artwork and PNGs remain on the stored B/W base;
they do not force a decode/grayscale pass. Images that need Medium tones are
composed and reduced to four tones only inside their rectangles, including
cache hits. Image quantization is rotation/clipping aware and never touches
text outside the image. High/Ultra native composition retains its existing
quality/full-page behavior. Incomplete composition restores the existing
fallback buffers. Remaining legacy fallbacks pass the actual style rather than
a boolean.

Regression checks cover spacer-only and mixed-image pages on both normal and
prepared routes; every style, speed and backward turn; cached and decoded JPEG
and PNG paths; AA/annotation/search pixels; a single page submission; all four
rotations, image-only quantization and orientation mapping; and failed decode/
allocation/submission fallback. Manual retained-frame and board shutdown checks
also pass. The working animation tables, driver waveform selection, bus parking
and discharge handling are unchanged.

The final Metalio app build succeeds (`/tmp/inx-metalio-mixed-page-aa-final-build.log`).
App artifact: `/tmp/inx-metalio-mixed-page-aa.bin`, 6,086,976 bytes, SHA-256
`d04ebef4d596a1b20799daaad54f54373355970d195a431380a6a36c4fc5e619`.
Both native-page regression suites pass after the orientation coverage was added.

App-only installation at `0x10000` completed and the written hash verified;
flash log: `/tmp/inx-metalio-mixed-page-aa-flash.log`. The user confirmed both Left to Right
animation and text AA are correct on the supplied prologue. Serial capture
`/tmp/inx-metalio-mixed-page-aa-live.log` records native spatial AA at speed 2
and successful single-page `hq_images=0 window=0 shown=1` submissions on both
forward and backward turns. No panic/assert/backtrace appears in this capture.

## Strong cleanup for animated and None text AA

The user reports retained text in both AA presentations. Animated AA used an
eight-phase white erase, left white-to-white undriven and explicitly masked
white-to-white actions in spatial conversion. None used differential full GL,
which could omit unchanged rows/columns and did not rebase to a clean white
state before drawing gray.

Both now include the existing conditioned DU20 white transition inside their
single GL16 run. Every old gray receives the proven white transition, including
ten white-to-white pulses. Spatial conversion honors those waveform actions;
None uses full coverage without a dirty mask. Animated gray drawing pulses and
three ending holds remain byte-identical; its local phases become 57/51/46
(Slow/Normal/Fast), twelve more than before. None preserves the full vendor GL
from-white gray actions, removes only its neutral lead-in and appends three
neutral release frames, for 53 phases. No additional GC16/black reset or second
submission is added. Ordinary Fast conditioning and all PMIC/LCD pad parking,
rail discharge and sleep behavior remain unchanged.

Mixed/spacer pages explicitly identify native AA even when animation is None,
while HQ image composition retains its existing behavior. Both legacy image/AA
fallback routes also select the non-spatial AA mode instead of turning AA mode
off. The pending Statistics close-button fix is included in this app build.

Host checks cover all old/target levels and speeds, complete cleanup prefix,
all 16 distinct gray targets and neutral release holds. Reconstructing the old
eight-phase prefix plus the preserved gray suffix still matches the frozen
pre-change animation hash. Full-panel spatial output matches scalar waveform
actions in both axes/directions, including white-to-white; adapter tests verify
one GL16 run and matching baseline on success, no appended GC16 on failure,
and boot-only cleanup. Native mixed-page/None and retained-frame tests pass.
The SDK suites pass except the existing unrelated A4 harness, which lacks
Serial/micros stubs. Details: `/tmp/inx-aa-cleanup-host-tests.log`.
Physical cleanup and retention still require a Metalio device check.

Final app build passes (`/tmp/inx-metalio-aa-cleanup-final-build.log`,
50.098 seconds). Artifact `/tmp/inx-metalio-aa-cleanup.bin`: 6,086,384 bytes,
SHA-256 `7c940eb0a1a796739ad560f482fbe35813bc60073df1e9c118c3ac69d89e2f36`.

App-only installation at `0x10000` completed and its written hash verified.
Flash log: `/tmp/inx-metalio-aa-cleanup-flash.log`. A single serial capture is
running in `/tmp/inx-metalio-aa-cleanup-live.log` for animated/None comparison.

Startup capture records the expected single boot GC16 (1041 ms, result 0),
then successful book loading/statistics persistence with no panic/assert or
backtrace. No post-boot AA turns were captured before closing the serial port;
physical animated/None cleanup confirmation is pending.

## Concurrent AA cleanup without the initial white stage

The user confirms that DU20 rebasing cleans better, but it is too slow and
asks to remove the initial white transition. AA now applies the existing
conditioned DU20 transitions only to target white/black endpoint pixels,
concurrently with the existing trimmed GL transitions for native gray pixels.
Gray transitions use the actual retained old level instead of assuming the
entire page was first erased white. Unchanged black is never pushed white;
white-to-white still receives all ten conditioning pulses.

The separate 20-phase all-white erase is removed. Slow/Normal retain their
existing 11/5 neutral pacing frames; Fast/None start immediately. Local phase
counts are 48/42/37/37 and animated totals with nine stagger scans are 57/51/46,
compared with 66/60/55 previously. None drops from 53 to 37. All profiles retain
at least three neutral closing frames. None uses the same 16-level gray curve
as animated AA, without spatial staggering. Ordinary Fast, HQ images, boot/
manual GC16 and PMIC/bus shutdown are unchanged. This changes the AA transition
composition, not the source vendor waveform tables.

ASan/UBSan checks cover every actual old/target transition in each profile,
all ten white-to-white pulses, stable black never receiving the former white
prepass, distinct gray levels, release holds and identical Fast/None tables.
The unmodified source tables still reconstruct the frozen original animation
hash. Prepared spatial output matches scalar waveform actions in every axis/
direction, including unchanged white. The vendor-call test verifies one GL16
submission and unchanged boot/recovery behavior.

Metalio build passes (`/tmp/inx-metalio-aa-direct-build.log`, 47.178 seconds).
App artifact `/tmp/inx-metalio-aa-direct.bin`: 6,086,464 bytes, SHA-256
`956b9cfcb037a9445b02124cbdc2a41cf2db8fb696c0130bf0b5497f85542797`.
All EPDiy host suites pass; log `/tmp/inx-aa-direct-host-tests.log` records
the remaining closure, conditioning, provenance, S31, idle-pad and clear tests.
USB installation and physical speed/cleanup comparison are pending.

App-only USB installation at `0x10000` completed and the written hash verified.
Log: `/tmp/inx-metalio-aa-direct-flash.log`. A single serial capture is running
in `/tmp/inx-metalio-aa-direct-live.log` for physical speed/cleanup comparison.

The 120-second capture completed and released USB. It records 18 successful
GL16 turns at 1795–1807 ms including driver shutdown, with no display
panic/assert/backtrace. Ordinary Fast also completes normally. No None-mode
commit was captured. Visual initial-white/speed/cleanup confirmation is pending;
these logs verify submissions, not physical image appearance.

After the capture, the user confirms: faster page turns, no initial white
stage, and good cleanup when comparing Fast animation and None. This supplies
the physical validation missing from the serial log.

## Retention trial: final white pulse aligned with gray drawing

After initially confirming speed/cleanup, the user reports faint idle graying
again in AA. Fast and AA already call the same board power-off function; the
previous capture records identical TPS controls/readbacks for both: STV is
explicitly low, VCOM/PWRUP/WAKEUP controls are zero, PG is zero, down-sequence
wait is 201 ms, and LCD pads are parked. Those are software/register checks,
not measurements or proof of physical rail voltages.

One waveform difference is that AA's white-ending DU conditioning stops at
local phase 18 while native-gray actions continue through phase 33. The trial
moves only that final white pulse from 18 to 33, directly before the same three
neutral closing phases. Every earlier white pulse, every black and native-gray
action, immediate text onset, pulse count and total scan count remain unchanged.
There is no added scan, full-screen white stage, GC16 run or shutdown change.
This is a bounded retention hypothesis, not an established cause of the drift.

ASan/UBSan tests cover all old/target pairs: white histories keep their exact
white-driving dose and first pulses, their last pulse reaches the final drive
phase, native gray/black actions and all speed lengths are unchanged, and
release holds remain neutral. Prepared output still matches the scalar table
in both axes/directions. Source provenance and unchanged Fast waveform hashes
are checked alongside the existing power/sleep tests.

The final Metalio build passes (47.568 seconds), log
`/tmp/inx-metalio-aa-endpoint-settle-final-build.log`. Artifact
`/tmp/inx-metalio-aa-endpoint-settle.bin`: 6,086,544 bytes, SHA-256
`d7132c59c2678b106045934b69b9931e8e0bedd8c334a0b074ff5e4aef0b1fb9`.
All EPDiy host checks plus vendor-call and board shutdown/sleep tests pass;
log `/tmp/inx-aa-endpoint-settle-host-tests.log`. Physical retention is pending.

App-only installation at `0x10000` completed and the written hash verified.
Flash log: `/tmp/inx-metalio-aa-endpoint-settle-flash.log`. A single five-minute
serial capture is running in `/tmp/inx-metalio-aa-endpoint-settle-live.log`.
The user has been asked to compare repeated animated/None turns followed by
two full minutes idle in each mode. Retention remains unconfirmed.

The user reports that animated AA still drifts. The capture ended when USB
disconnected after repeated successful AA updates at 1797–1807 ms; no software
fault was reported. This trial did not resolve animated retention.

## Animated-only retention trial: synchronize the final white pulse

The user selects "Animated AA still drifts" after the previous trial. The
spatial scheduler adds zero to nine phases of delay per band; even with the
local white pulse at phase 33, early bands therefore finish white earlier
than the last band. None has no such staggered finish.

Spatial conversion now moves only each band's existing final white-target
action to the common last-drive scan (waveform's final active phase plus nine).
For Fast animation this is scan 42, followed by the existing three neutral
scans. Earlier white cleanup and every black/gray drawing action retain their
original band-local timing. White drive counts and action order are unchanged.
No extra scan, white prepass, GC16 run, pulse or power-handling change is added.
Non-spatial None and ordinary Fast are untouched. Whether this resolves the
physical drift remains unconfirmed until the next idle check.

The host test directly collects production spatial LUT output for every band,
all 256 old/target pairs and all speeds. It verifies original action counts,
exact black/gray timing, simultaneous final white actions across all histories,
and neutral release scans. Prepared panel-size pixels match an independent
scalar schedule in both axes/directions, including repeated/reversed frames.
The AA table, Fast frozen hashes, provenance, S31, clear and idle-pad suites
also pass; log `/tmp/inx-aa-spatial-finish-host-tests.log`.

Metalio build passes (48.546 seconds):
`/tmp/inx-metalio-aa-spatial-finish-build.log`. App
`/tmp/inx-metalio-aa-spatial-finish.bin`: 6,086,864 bytes, SHA-256
`f1e086956b96c3354dfe4e485afaa8819f8e94f006ae178c1e25b5b924a57844`.
USB installation and physical animated-AA retention check are pending.

App-only installation at `0x10000` completed and the written hash verified;
log `/tmp/inx-metalio-aa-spatial-finish-flash.log`. A single three-minute serial
capture is running in `/tmp/inx-metalio-aa-spatial-finish-live.log` while the
user checks repeated Fast animated turns followed by two minutes idle.

The user confirms that animated AA stays clear white for two full minutes
after repeated Fast animated turns. Serial records 13 successful GL16
updates at 1847–1861 ms with no panic/assert/backtrace or stream fault.
The capture is closed and the USB port released. The synchronized spatial
white finish is retained; None and ordinary Fast are unchanged.

## Combine the visible wipe, AA settle and cleanup finish

The user describes three visible stages: a wipe, then AA settling, then a
cleanup flash. Previously endpoint DU text drawing finished around local phase
17, while native-gray actions continued through 33; unchanged paper received
early conditioning and then waited for its synchronized final pulse.

Animated endpoint DU20 driving is now right-aligned by 15 phases so the main
text and changed-paper cleanup finish in the same native-AA window. Native
gray actions are unchanged. Unchanged white background uses its complete
existing conditioning sequence at the final-band timebase, overlapping that
window uniformly across bands rather than leaving a long gap before the final
white pulse. Changed-to-white histories retain the animated cleanup and the
same synchronized final pulse. The drift fix's common final white action and
three neutral release scans are retained. Every action count/order is retained,
all speed/scan lengths are unchanged, and no new draw/GC16/white prepass is
added. None and ordinary Fast keep their existing behavior.

Host checks verify all old/target histories and speeds, complete endpoint dose
and order, delayed endpoint onset overlapping native AA, identical native-gray
actions, and unchanged None timing. Production spatial LUT checks verify all
bands' white-background schedule agrees, final paper actions remain simultaneous,
and per-pixel counts/order and neutral release scans remain correct. Prepared
pixels match the scalar schedule in both axes/directions. All EPDiy closure,
conditioning, provenance, S31, clear and idle-pad suites pass; log
`/tmp/inx-aa-combined-wipe-host-tests.log`.

Final Metalio build passes (24.359 seconds):
`/tmp/inx-metalio-aa-combined-wipe-final-build.log`. Artifact
`/tmp/inx-metalio-aa-combined-wipe.bin`: 6,086,976 bytes, SHA-256
`66b74827629ecd78dd5394eb9b4f064d9347a0654c0c23e9fcf9c2326025b6b0`.
Whether the three stages now appear as one continuous wipe, and whether idle
retention remains clear, require the physical check on this installed trial.
The prior confirmed drift-free app remains `/tmp/inx-metalio-aa-spatial-finish.bin`.

App-only installation at `0x10000` completed and the written hash verified;
log `/tmp/inx-metalio-aa-combined-wipe-flash.log`. A single three-minute capture
is running in `/tmp/inx-metalio-aa-combined-wipe-live.log` for physical visible-
transition and idle-retention checks. No visual result is assumed from host
checks or successful driver submissions.

The user reports improvement from three visible stages to two, but the one-
transition goal is not yet met. Capture records 8 successful GL16 updates
at 2018–2032 ms. Serial capture is closed before any further flash.
The remaining visual stage is being identified; idle retention has not yet
been physically confirmed for this particular scheduling change.

## Remove the remaining DU-timed new-text reveal

The user clarifies the remaining two stages as a text animation followed by
the AA-text animation, rather than a paper cleanup flash. Capture confirms
one GL16 submission per turn, so this is waveform timing within one run.
Inspection finds new solid-black strokes still used the DU endpoint curve
(18 black drives starting at local phase 15), while gray edge pixels used GL.

For animated new-black pixels only (target 0, old level not 0), the table now
uses the original trimmed native GL transition, matching the curve family
used for AA edges. A white-to-black new stroke therefore uses the vendor's
13 black drives at phases 21–33. Retained black keeps its existing five black
conditioning pulses and is not cleared white by the vendor black-to-black
cycle. Paper conditioning, every mid-gray curve, uniform white-background
schedule, synchronized final white action, neutral release holds and total
scan counts remain unchanged. None and ordinary Fast are unchanged. No gray
calibration values or source vendor tables are replaced.

Host checks cover exact vendor GL action/dose/order for every new-black
history, unchanged retained-black/paper dose, identical gray curves, stable
None timing, all spatial pixel schedules and the common white finish. The
remaining EPDiy suites pass; `/tmp/inx-aa-native-ink-wipe-host-tests.log`.
Metalio build passes (24.242 seconds):
`/tmp/inx-metalio-aa-native-ink-wipe-build.log`. App
`/tmp/inx-metalio-aa-native-ink-wipe.bin`: 6,087,008 bytes, SHA-256
`909b4caab550e67e3540ae112cf21cb097682ca7fdce1ef1098d68684e8bfc22`.
The one-visible-transition and idle-retention result require the device check.

App-only installation completed and its written hash verified; log
`/tmp/inx-metalio-aa-native-ink-wipe-flash.log`. The user still reports two
text animations. Capture `/tmp/inx-metalio-aa-native-ink-wipe-live.log` records
9 successful GL16 submissions at 2018–2032 ms. Page-timing and button
logs correlate normal and prepared turns with one native AA submission per
page, including one held-button repeat to a subsequent page; no duplicate
base/AA hardware submission is present within those page turns.

The one-visible-transition goal is unresolved. A short video of a single page
turn is needed to correlate the remaining visible fronts with internal phase
timing before further gray-curve changes. Serial capture is closed. No new
calibration curve has been introduced or declared validated. The current
native-ink trial remains installed; the confirmed drift-free app remains saved
at `/tmp/inx-metalio-aa-spatial-finish.bin` for rollback.

## Wider spatial spacing to avoid multiple full-page text fronts

The user corrects the last trial: three visible animations remain. No physical
one-wipe improvement is claimed for the native-ink trial. The next trial keeps
that table's exact drive sequence but doubles the delay between spatial bands
to two phases. Total stagger becomes 18 phases. The first band completes its
new black/AA drawing before the last band begins new black text; the previous
nine-phase span allowed all bands to expose intermediate text before the first
band finished AA. This is a scheduling hypothesis for the reported multiple
visible fronts, requiring physical verification.

The synchronized final white action, uniform white-background conditioning,
all per-pixel actions/counts/order, native gray curve and three neutral release
scans remain retained. None, ordinary Fast and shutdown are unchanged. Animated
totals become 66/60/55 scans for Slow/Normal/Fast, adding nine scans and some
animation duration. No extra hardware submission or GC16 is added.

ASan/UBSan checks verify first-band completion precedes last-band new-black
onset, all production spatial LUT actions across every old/target pair/band,
unchanged doses and order, common final white drive, and neutral final scans.
Prepared pixels match the scalar schedule for both axes/directions and repeated/
reversed phase progression. All EPDiy waveform, provenance, packing, idle-pad
and clear suites pass; `/tmp/inx-aa-moving-front-host-tests.log`.
Metalio build passes (25.414 seconds): `/tmp/inx-metalio-aa-moving-front-build.log`.
App `/tmp/inx-metalio-aa-moving-front.bin`: 6,086,976 bytes, SHA-256
`2f9184131bc978239c72092244efec5191a3c46cb3c4f636b93b7dbdc921703a`.

App-only USB installation at `0x10000` completed and its written hash verified;
log `/tmp/inx-metalio-aa-moving-front-flash.log`. One serial capture is open in
`/tmp/inx-metalio-aa-moving-front-live.log`. Physical one-transition verification
is pending; no optical result is inferred from passing host checks.

## Rejected wider-spacing trial and rollback

The user reports the wider-spacing trial is very slow and still shows three
animations. It is rejected. No single-transition success is claimed. The
combined-window, native-ink and wider-spacing experiments are removed from
working source by restoring the user's already-staged stable EPDiy files;
the stage/index itself is preserved. Rejected source/tests are saved in
`/tmp/inx-aa-rejected-animation-trials`. SDK test documentation is restored
to the staged stable version too. Earlier trial sections above are history,
not the current implementation.

Rollback installs the exact app previously confirmed clear for two minutes:
`/tmp/inx-metalio-aa-spatial-finish.bin`, SHA-256
`f1e086956b96c3354dfe4e485afaa8819f8e94f006ae178c1e25b5b924a57844`.
Its hash was checked before flashing. Current source retains one-phase band
spacing, the stable DU endpoint curve and synchronized final white pulse.
The multiple-visible-transitions request remains unresolved. Further gray-
curve or timing trials are paused rather than treating successful driver
submissions as a successful optical result.

App-only rollback completed, written hash verified and device reset. Log:
`/tmp/inx-metalio-aa-single-wipe-rollback-flash.log`. Restored waveform, spatial
output and provenance checks pass. No serial port is left open.

## Single-window animated AA waveform trial

The user explicitly requires one visible animation after the rejected timing
trials. The new change addresses the waveform's darken-then-pullback staging:
animated AA now redistributes every transition's existing black and white
pulses across one common 34-phase pulse-density drawing window, rather than
presenting a dark intermediate glyph followed by a white correction stage.
The number of each drive polarity for every old/target pair is exactly the
same as the confirmed stable AA table. Target-dependent interleave offsets
preserve distinct sequences where two targets have identical pulse totals.
This reorders driving and does not establish optical/calibration equivalence;
tone, cleanup, visibility and retention require device validation.

None, source vendor tables, ordinary Fast, HQ and board power handling remain
unchanged. One-phase band spacing is restored. Local phases are 48/42/37 for
Slow/Normal/Fast (57/51/46 scans including stagger), with the synchronized final
white action and three neutral release scans. White-to-white retains ten
conditioning pulses. No full-page white prepass or second submission is added.
Tests verify cumulative pulse density, exact black/white totals for all 256
transitions, all 16 distinct from-white targets, unchanged None actions,
common final paper drive and neutral holds. Spatial cached pixels match the
independent scalar action schedule in both axes/directions. Source gray tables
still reconstruct the frozen vendor-derived animation hash. Other EPDiy
suites are logged in `/tmp/inx-aa-interleaved-host-tests.log`.

Metalio build passes (26.239 seconds), log
`/tmp/inx-metalio-aa-interleaved-build.log`. Artifact
`/tmp/inx-metalio-aa-interleaved.bin`: 6,087,056 bytes, SHA-256
`1529e7f5c4daf0a93c6dd62f629f32575d2e4eade415397cec72491dc2e69614`.

App-only installation at `0x10000` completed and the written hash verified;
log `/tmp/inx-metalio-aa-interleaved-flash.log`. Serial capture is running in
`/tmp/inx-metalio-aa-interleaved-live.log`. A physical one-visible-animation
and tone/cleanup check is pending.

The user reports the interleaved waveform has better animation but unacceptable
text appearance. It is not accepted as a solution. Pulse-count equivalence did
not preserve optical gray, as anticipated in the validation limits.

## Restore native AA edge curves, retain endpoint animation change

Only animated intermediate-gray targets 1..14 return to the original stable
ordered sequences, byte-for-byte for every old level and phase. Black/white
endpoints retain the single-window pulse-density trial, and synchronized final
white conditioning and release holds remain. None, HQ, ordinary Fast and board
shutdown are unchanged. Tests now explicitly compare every gray drive action
against the source GL sequence, while separately checking binary endpoint
pulse density/dose. Physical text, motion, cleanup and retention remain pending.
Other EPDiy suites pass: `/tmp/inx-aa-native-gray-restore-host-tests.log`.

Build passes (25.004 seconds), `/tmp/inx-metalio-aa-native-gray-restore-build.log`.
App `/tmp/inx-metalio-aa-native-gray-restore.bin`: 6,087,072 bytes, SHA-256
`30ce0b87649ef3b13bf16eed82877dd819dbc097f3c7ec868b9d2c3b544038ec`.

App-only flash completed and written hash verified;
`/tmp/inx-metalio-aa-native-gray-restore-flash.log`. One serial capture is
running in `/tmp/inx-metalio-aa-native-gray-restore-live.log`. Physical text
quality and transition count are pending.

The user confirms text looks correct with native gray sequences restored, but
multiple visible transitions returned. Therefore the request remains unresolved.
Capture records 4 successful GL16 submissions at 1935–1948 ms; it is closed.
The current correct-text trial remains installed. Changing only endpoint timing
does not remove the native gray darken/pullback fronts; reordering intermediate-
gray drive previously damaged the text. A close-up photo of the current text
has been requested as the physical reference needed to calibrate a one-transition
gray waveform. No successful calibration or optical equivalence is claimed.

## Direct one-polarity animated AA

The user rejects pausing the one-animation task for a photo and explicitly
reiterates the single-animation goal. Animated AA now changes each gray pixel
using only one drive polarity toward its target. It cannot show a black
overshoot followed by a separate white correction. A common 20-phase window
uses an 18-drive black/white span with 16 distinct target doses; intermediate
transitions use the difference between old/target doses. Unchanged gray is held.
Target white retains exactly the stable conditioned white pulse count for each
old level, including ten white-to-white pulses; retained black keeps its five
conditioning pulses. These one-way sequences differ optically from source GL
and have not been calibrated; no text-quality equivalence is assumed.

The same one-phase spatial bands, synchronized final white action and three
neutral release scans remain. Animated local phases are 34/28/23 for Slow/
Normal/Fast, and total scans 43/37/32. None remains its exact stable 37-phase
sequence, and ordinary Fast, HQ and board shutdown are unchanged. No source
vendor table or persistent user setting is edited.

ASan/UBSan checks verify one polarity for every animated old/target pair,
proper direction, unchanged-gray hold, exact endpoint conditioning doses,
16 distinct target patterns, cumulative drive scheduling and release holds.
Spatial prepared pixels match scalar actions across all bands, axes/directions
and repeated/reversed frames. Other EPDiy suites pass; log
`/tmp/inx-aa-direct-oneway-host-tests.log`. Physical one-animation, text,
cleanup and retention checks are required before this is accepted.

Metalio build passes (23.947 seconds):
`/tmp/inx-metalio-aa-direct-oneway-build.log`. App
`/tmp/inx-metalio-aa-direct-oneway.bin`: 6,087,088 bytes, SHA-256
`ecfcb8422637273a9ab0270449ede3666c98b06bd3fd861a6479a709b7dbfb0c`.

App-only installation completed with written hash verified;
`/tmp/inx-metalio-aa-direct-oneway-flash.log`. One capture is running in
`/tmp/inx-metalio-aa-direct-oneway-live.log`. User has been asked to verify
one visible animation and text appearance on the installed trial.

The user confirms the direct one-way build produces one animation, but AA edges
look rough or uneven. This is the first physically confirmed single-transition
result. It remains installed until the edge-tone follow-up completes; the
transition structure is retained.

## Direct AA edge-tone transfer adjustment

The linear direct dose is replaced for intermediate gray targets by the original
trimmed GL from-white net-drive curve. Its ink-dose vector is
`0,3,5,6,7,8,8,9,9,10,10,10,11,11,12,18`, with stable black endpoints retained.
This compresses mid-tones relative to the linear 18-drive ramp, rather than
returning to native GL's black-overshoot/white-correction stages. Shared-dose
codes have different pulse placement in the 19 interior slots and a common last
drive, retaining distinguishable input-code sequences; this does not assert
16 measured distinct optical shades. Every pixel remains one polarity only.
Endpoint black/white pulse timing, synchronized white finish, scan counts,
None/HQ/Fast-BW and board shutdown remain unchanged.

Checks cover the specified edge transfer for every history, held unchanged
gray, monotonic direction, exact binary timing, cumulative drive counts,
distinct input-code patterns and release holds. Spatial preparation remains
scalar-equivalent; other EPDiy suites are logged in
`/tmp/inx-aa-direct-edge-tones-host-tests.log`. This is an optical tone trial;
physical edge quality and retention are still unconfirmed.

Final build passes (23.971 seconds), log
`/tmp/inx-metalio-aa-direct-edge-tones-final-build.log`. App
`/tmp/inx-metalio-aa-direct-edge-tones.bin`: 6,087,248 bytes, SHA-256
`8ecba8b1e18a77ca30185cfee0ba918d320bd40b2a98bde92de0767ab1972153`.

App-only installation completed with written hash verified;
`/tmp/inx-metalio-aa-direct-edge-tones-flash.log`. Serial capture is running
in `/tmp/inx-metalio-aa-direct-edge-tones-live.log` for physical edge-tone
comparison while preserving the user-confirmed single-animation structure.

The user reports AA edges remain rough on the net-drive transfer follow-up.
It is not accepted as a text-quality fix; one-animation structure is retained.

## Continuous direct-gray intervals

Intermediate-gray drive changes from a fragmented pulse train to one continuous
one-polarity interval ending at the common local final phase. Strictly ordered
ink doses `0,2,3,4,5,6,7,8,9,10,11,12,13,14,16,18` retain distinct coverage
patterns without duplicated intermediate dose values. Binary endpoint timing,
white-conditioning dose, synchronized final white pulse, one-phase bands and
three neutral holds remain unchanged, as do scan counts and None/HQ/Fast-BW.
No overshoot/pullback or second AA submission is reintroduced. Optical tone
accuracy and edge improvement remain trial results requiring device feedback.

Tests verify each intermediate transition is exactly one contiguous block,
proper polarity, held unchanged gray, expected dose and distinguishable target
patterns; endpoints retain their exact prior scheduling. Spatial pixels match
scalar output across histories, axes/directions and repeats/reversal. Other
EPDiy checks pass in `/tmp/inx-aa-contiguous-gray-host-tests.log`.
Metalio build passes (24.029 seconds): `/tmp/inx-metalio-aa-contiguous-gray-build.log`.
App `/tmp/inx-metalio-aa-contiguous-gray.bin`: 6,087,216 bytes, SHA-256
`7fadf17a8a4a969a3248b506f4462692ef4e5003ba1cc174cbb7c8124052d352`.

App-only installation completed with written hash verified;
`/tmp/inx-metalio-aa-contiguous-gray-flash.log`. One serial capture is running
in `/tmp/inx-metalio-aa-contiguous-gray-live.log`. Physical edge quality and
continued single-animation behavior are pending user feedback.

## Restore native multi-stage AA; optimize preparation speed

The user accepts that correct text may require multiple transitions and asks
for speed instead. All direct/interleaved gray waveform trials are removed
from working source and tests by restoring the already-staged confirmed
native-AA waveform/test files. The stage/index is preserved; rejected direct
trials are saved in `/tmp/inx-aa-rejected-direct-gray`. The current implementation
again uses the original gray curves, original drive order/counts, 37-phase
Fast table, ten bands and synchronized final white pulse that stayed clear
for two minutes. It does not attempt to force one visible transition.

The optimization is in spatial conversion, not panel driving. Per-band pair
presence masks avoid reconverting output when LUT actions change only for
old/target pairs absent from that page. Pages below 20% non-background density
also use a per-draw PSRAM index of non-0xFF pixels: fill unchanged paper, then
apply indexed ink, batching updates to the same packed output byte. Denser
pages retain the existing converter with presence filtering. Metadata allocation
failure retains the unfiltered original path; ink-index allocation failure
retains dense conversion with presence masks. Index allocations are released
only after all feeders stop. The new context field/preparation branches are
S31-guarded, with no added context storage on other targets.

Host benchmarks with observable outputs find indexed conversion beneficial
at 0–10% density, near parity at 20%, slower at 30–40%; selection is capped
below 20% accordingly. Those CPU/cache results do not predict Metalio PSRAM
performance. Log: `/tmp/inx-aa-indexed-speed-host-benchmark.log`.

ASan/UBSan comparisons verify original dense, presence-filtered dense and
indexed output byte-for-byte on dense, sparse and all-white pages, every speed,
both axes/directions, all animation frames including release, plus existing
panel-size repeated/reversed-frame checks. Native waveform, frozen Fast cleanup,
provenance, S31 packing, LCD idle-pad and recovery suites pass; log
`/tmp/inx-aa-indexed-speed-host-tests.log`. No waveform pulse, phase timing,
scan count, band spacing, or board power/sleep change is introduced by this
speed optimization. Physical speed/text/retention validation is pending.

Release build passes (24.826 seconds), log
`/tmp/inx-metalio-aa-indexed-speed-release-build.log`. App
`/tmp/inx-metalio-aa-indexed-speed.bin`: 6,087,520 bytes, SHA-256
`0e647174c6ca234c98e6fd9721615c042f24c37677db7af923e98c57d05fe870`.

App-only USB flash completed with written hash verified;
`/tmp/inx-metalio-aa-indexed-speed-flash.log`. A single capture is running in
`/tmp/inx-metalio-aa-indexed-speed-live.log` for native text/speed comparison.

## Restore the previously confirmed two-transition native-AA build

The user now requests reducing visible animation to two transitions. Restore
the exact saved combined-wipe app they previously described as "only 2" and
"better", with native GL gray curves rather than the rejected single-transition
direct gray values. Artifact `/tmp/inx-metalio-aa-combined-wipe.bin`, SHA-256
`66b74827629ecd78dd5394eb9b4f064d9347a0654c0c23e9fcf9c2326025b6b0`, was checked
before the app-only flash. Its historical native GL timings were 2018–2032 ms;
no new speed claim is made.

Working source matches that schedule: original vendor intermediate-gray actions,
binary DU endpoint actions shifted 15 local phases to overlap AA, unchanged
white conditioning on the final-band timebase, common final white pulse and
three neutral release scans. None/Fast-BW/HQ/board shutdown are unchanged.
The user's staged stable version/index is preserved. The interrupted preparation-
speed experiment is absent from current working source, which was already back
to the staged stable source when this turn began. Direct-gray and wider-spacing
experiments are not retained. Native waveform, spatial equivalence and vendor
provenance checks pass for the restored two-stage schedule.

App-only restoration completed and the written hash verified;
`/tmp/inx-metalio-aa-two-transition-flash.log`. All EPDiy host suites pass,
including `/tmp/inx-aa-two-transition-host-tests.log`. This is byte-identical
to the saved build previously reported as two visible transitions; no new
optical result or speed improvement is claimed for the restore.

Startup capture `/tmp/inx-metalio-aa-two-transition-live.log` records
successful boot GC16 (1040 ms, result 0), with no panic/assert/backtrace.
Serial capture is closed and the USB port released.

## Speed the accepted two-transition animation's first stage

The user accepts the restored two-transition native-AA build and asks to speed
its first visible stage. Keep its exact waveform, endpoint overlap, native gray
curves, drive order/counts, phase pacing, ten-band schedule, common final white
pulse and shutdown behavior. Optimize only spatial packing: unchanged-white
four-pixel words use one repeated action lookup; wholly white 16-pixel blocks
reuse that packed action rather than performing sixteen gray-pair lookups.
The fast path uses the current waveform's white-to-white action, including
conditioning pulses; it never assumes white is undriven. No extra allocation,
calibration value, data cache or user setting is introduced.

Host tests compare every prepared output pixel with the independent scalar
waveform schedule on dense, text-like and entirely white inputs, all speeds,
both axes/directions and release scans. Panel-size repeat/reverse tests,
native waveform checks, frozen Fast cleanup, provenance, S31 packing, idle-pad
and recovery suites pass. Remaining-suite log:
`/tmp/inx-aa-white-span-speed-host-tests.log`.

An observable-output CPU benchmark compares the original four-word unrolled
packer, the new word/block paths and a block-only variant. The shortcut helps
25–100% white-word test inputs on this host but can cost time on entirely dense
input. These figures are advisory and not a prediction of S31 PSRAM timing;
`/tmp/inx-aa-white-span-speed-host-benchmark.log`. Device timings decide whether
to retain this change. Physical text/cleanup retention is also checked.

Metalio build passes (102.386 seconds), log
`/tmp/inx-metalio-aa-white-span-speed-build.log`. App
`/tmp/inx-metalio-aa-white-span-speed.bin`: 6,087,280 bytes, SHA-256
`65505401a2f2b6b56e26ae4742abde8acd62e44724cacfd776c497b0f3531323`.

App-only flash completed with written hash verified;
`/tmp/inx-metalio-aa-white-span-speed-flash.log`. The completed serial capture
`/tmp/inx-metalio-aa-white-span-speed-live.log` records four successful Fast
animated-AA updates: 1587, 1576, 1608 and 1633 ms (mean 1601 ms), compared with
2018–2032 ms for the accepted two-transition baseline: approximately 21% less
driver time on these pages. Boot GC16 succeeds in 1041 ms. No stream fault,
assert, panic or backtrace is recorded. Capture is closed and the serial port
released. These are whole-update timings, not a separate measurement of the
first visible stage; the user's visual check of speed, text and retention is
still pending. Retain the packing optimization on the basis of this measured
improvement without changing the accepted waveform or shutdown.

## Revert white-span acceleration after reported minor gray drift

The user reports minor gray drift on the 1.58–1.63 second packing-speed build.
This optical failure overrides the successful scalar equivalence, host tests and
serial results. Packing changes shortened actual phase cadence even though drive
values/counts were identical; timing sensitivity is a possible cause, not a
confirmed electrical diagnosis. Remove only the white-word/block shortcuts and
restore the accepted two-transition packer. Retain the waveform, common white
finish, release scans and board shutdown. Keep the expanded sparse/all-white
regression coverage. Do not add an extra clear or an unmeasured delay.

The scalar spatial equivalence, native-AA profile and 81-file provenance tests
pass; `/tmp/inx-aa-white-span-revert-tests.log`. Root, SDK and EPDiy whitespace
checks also pass. Restored the exact saved 6,086,976-byte combined-wipe app,
SHA-256 `66b74827629ecd78dd5394eb9b4f064d9347a0654c0c23e9fcf9c2326025b6b0`.
App-only USB flash verified the written hash and rebooted successfully;
`/tmp/inx-metalio-aa-white-span-revert-flash.log`. Gray retention still needs the
user's repeat-turn/idle check; neither rollback nor successful flashing proves
that physical result. The first-stage speed request remains unresolved because
the packing acceleration failed that retention check.

Completed startup/page-turn capture
`/tmp/inx-metalio-aa-white-span-revert-live.log` records successful AA updates
at 2032 and 2033 ms, confirming return to the original cadence, with no stream
fault/assert/panic/backtrace. Serial capture is closed and the port released.

## Early-wipe speed trial with original finishing path

The user reports that reverting full-run white shortcuts removes the minor gray
drift, but the original animation is too slow. Apply shortcuts only before the
first native gray-from-white lightening action. The actual tables place this at
local scan 24 for Fast, 29 Normal and 35 Slow. For Fast, the first shared
unchanged-white conditioning action is also global scan 24. From that boundary
through native tone formation, the common final white pulse and neutral release,
use the original scalar conversion. This preserves the original finishing work,
without adding a cleanup pass or guessing a millisecond delay. Only S31 selects
the early path; other targets retain the original converter. Keep every waveform
action/count, band schedule and shutdown unchanged. This is a retention trial;
successful host equivalence does not establish physical white retention.

Host validation passes: both packers independently and the phase-dependent
selection match scalar expected output on dense, text-like and white pages,
all speeds and both axes/directions. No shared white-conditioning pulse occurs
in the accelerated prefix. Native-AA waveform, ordinary Fast frozen tables,
S31 packing, pad parking, provenance and recovery suites pass. Logs:
`/tmp/inx-aa-early-packing-tests.log` and
`/tmp/inx-aa-early-packing-other-tests.log`. Metalio build passes in 210.535 s;
`/tmp/inx-metalio-aa-early-packing-build.log`. App
`/tmp/inx-metalio-aa-early-packing.bin`: 6,088,000 bytes, SHA-256
`868184689d6d17ba936103f35941c7ca5fab9d5612f6deca7843fbadb1763e6d`.
The S31 early-packer code grows the accepted app by 1024 bytes; no new buffers
or context fields are added. Non-S31 selection is compile-time zero.

App-only flash completed with written hash verified;
`/tmp/inx-metalio-aa-early-packing-flash.log`. A single serial connection is
capturing startup/page-turn timing in
`/tmp/inx-metalio-aa-early-packing-live.log`. The user is asked to compare the
first wipe and watch white retention for two minutes after repeated turns.

The 90-second capture completed and released USB. Boot GC16 succeeds in 1041 ms,
with no stream fault/assert/panic/backtrace. No animated page turns occurred in
that capture, so no page-turn speed comparison can be reported for this trial.
The user's timing/retention check remains pending. No physical success is claimed.

## Non-animated AA intermittently stops with mixed old/new text

The user reports intermittent incomplete non-animated AA transitions. Unlike
animated AA, the None path was still doing pair-LUT conversion while the LCD
stream drained. This is a potential starvation path, not a captured root cause:
USB was absent when investigating. Move only non-animated text AA onto explicitly
prepared full-screen GL rows. Reuse the existing packed-frame storage and copying
feeders, with no spatial staggering or extra scans. Validate full-screen/difference
GL inputs and report allocation failure instead of silently reverting to live
conversion. Preserve the original 37 native phases, waveform tones, unchanged
conditioning, successful-only back-buffer update and shutdown. Do not append a
GC16 clear/retry. Existing animated speed/retention work is preserved.

USB returned during the build, enabling a single 60-second capture of the old
None path: `/tmp/inx-metalio-aa-none-before-live.log`. It reproduced the failure:
`stream fault reason=2 phase=2/37 line=679/688 owner=1 ready=0 q0=88/84 q1=83/83
prefill=192 eof_gap=137us eof_work=30us`, followed by GL16 `result=0x400` after
301 ms. Earlier successful None updates measured 867–872 ms. This confirms an
LCD feeder underrun/aborted waveform in the reported path, rather than merely
insufficient cleaning. The failed phase's source row was not queued when needed.
Capture completed and released the port before flashing.

All EPDiy and adapter suites pass, including the new full-panel preparation
check: `/tmp/inx-aa-none-prepared-tests.log`. Root/SDK/core whitespace checks pass.
The Metalio build passes in 49.383 seconds;
`/tmp/inx-metalio-aa-none-prepared-build.log`. App
`/tmp/inx-metalio-aa-none-prepared.bin`: 6,088,272 bytes, SHA-256
`fa00666a33e8e04126e64342e04329170ab3ad7652be71e9e50578e843ac8761`.
Compared with the early-packing app, this S31-only path adds 272 bytes of flash
and a temporary 207,936-byte packed phase buffer during a None-AA draw, released
after scan/feeder completion. Other draws do not request this allocation.

App-only flash verified its written hash and rebooted;
`/tmp/inx-metalio-aa-none-prepared-flash.log`. The optional render branch was then
moved wholly inside the S31/LCD compile guard to avoid adding a flag check on
other targets. Rebuild passes in
`/tmp/inx-metalio-aa-none-prepared-guard-build.log`. Comparing all six app segments
against the flashed artifact shows identical code/data except the 32-byte ELF
hash in the app descriptor (first segment offsets 144–175). No second flash is
needed for this guard-only change; installed executable code/data are identical.
Single-connection verification capture is running in
`/tmp/inx-metalio-aa-none-prepared-live.log`; physical result remains pending.

The 120-second prepared-None trial capture completed and released USB. Five None
updates succeeded at 1583, 1583, 1612, 1607 and 1605 ms with no underrun/assert/
panic. The user reports controls becoming slow/unresponsive, including while
idle. Later in the capture another page turn and Ai/Home action were handled,
so a permanent global deadlock is not demonstrated; do not dismiss the user's
input failure. Full-frame preparation nearly doubles the prior 867–872 ms None
latency and is rejected.

Remove full-frame None preparation. Instead select the existing S31 1KB phase
builder/lookup with a temporary 1024-byte internal-RAM table for None AA only.
The previous shared 64KB pair table was in PSRAM, so live random LUT reads
contended with other external-memory work. Keeping the small existing table
on-chip avoids that traffic without adding a full-panel preparation pause.
Restore the shared lookup pointer and free the temporary table only after both
feeders acknowledge completion/cancellation. No new waveform phases, tones,
cleanup, pacing delay or shutdown change is introduced. This is a new trial:
serial and input verification must establish its throughput/responsiveness.

The new `test_none_internal_lut.py` passes under ASan/UBSan: production native
1KB builder and S31 aligned/wrapper lookup match all 37 None phases on full-panel
all-pair and mixed-margin inputs without modifying the source. Only 1024 bytes
are allocated for the tested LUT, catching accidental 64KB writes. All adapter,
spatial/native AA, original Fast table, idle-pad, provenance and recovery suites
pass; `/tmp/inx-aa-none-internal-tests.log`. Root/SDK/core whitespace checks pass.
Metalio build passes in 47.896 s;
`/tmp/inx-metalio-aa-none-internal-build.log`. App
`/tmp/inx-metalio-aa-none-internal.bin`: 6,088,240 bytes, SHA-256
`c000b21e5dfd38812f9acf734adc3aea6cd0e5fc766b9179a24dbe30989bad8e`.
None requests a temporary 1KB of internal RAM instead of the rejected ~203KB
phase frame. Allocation failure returns before scanning, with no unsafe fallback.
All new allocation/selection/restoration code is S31/LCD guarded; no new context
field is added.

The user reports mixed text again on the internal-1KB trial. Capture
`/tmp/inx-metalio-aa-none-internal-live.log` confirms repeated phase-1/37 underruns
at line 447/688, owner 1, ending with `result=0x400` after 285–286 ms. The internal
streaming trial is removed, not retained as a fix.

Replace it with parallel whole-phase preparation using the existing two feeder
cores and a 256-byte compact internal action lookup. Workers process alternating
rows into the packed phase frame. The controller waits for both preparation
acknowledgements, then sends normal scan jobs, whose DMA feeders only copy rows.
Use notification value 2 for preparation and normal value 1 for scan jobs;
completion is acknowledged through the existing per-worker semaphores. On prep
timeout, cancel and wait for both owners before any storage is freed. No context
field or third task is added. Preserve 37 native None phases, exact tones/actions,
unchanged conditioning, 192-row scan prefill and existing bus/power-off. Unlike
the rejected sequential preparation, there is no 64KB pair-table expansion or
full-panel conversion in the controller task. Latency and input behavior remain
to be measured on the real device.

Final parallel preparation uses disjoint whole cache-line-aligned row blocks,
not alternating individual rows: Metalio's 304-byte packed row stride requires
four-row blocks. The packed frame is 64-byte aligned. The concurrent host test
tracks every output cache line and rejects cross-core writers to the same line.
All 37 phases/all old-target pairs and margin patterns match scalar output;
preparation barriers, cancellation and both timeout acknowledgements pass under
ASan/UBSan. Expanded test log `/tmp/inx-aa-none-parallel-test.log`; remaining
adapter/core suites `/tmp/inx-aa-none-parallel-tests.log`. Final vendor provenance
and root/SDK/core whitespace checks pass. Final Metalio build passes in 47.232 s;
`/tmp/inx-metalio-aa-none-parallel-final-build.log`. App
`/tmp/inx-metalio-aa-none-parallel.bin`: 6,089,376 bytes, SHA-256
`3277d9cf97829d419aaa9ab0af451d1a7b2c3ed3e59e476f25ff46abe627a371`.
The path uses 256 bytes internal RAM and a temporary 207,936-byte packed frame;
no additional task or render-context field is added.

Parallel app-only flash completed with written hash verified;
`/tmp/inx-metalio-aa-none-parallel-flash.log`. Completed 120-second single-port
capture `/tmp/inx-metalio-aa-none-parallel-live.log` records ten successful native
None-AA updates at 1293–1294 ms (mean 1293.7 ms), with no underrun, timeout,
assertion, panic or backtrace. This is ~19% less driver time than the rejected
sequential preparation (1583–1612 ms), but slower than the unreliable original
streaming path (867–872 ms). Do not present it as matching that original speed.
Serial capture is closed and USB released. The user has been asked whether page
completion and input responsiveness are now correct; no answer yet. Physical
success and idle gray retention are not established by the successful captures.

## Withdraw the non-animated AA experiments

The user rejects the parallel trial as too slow and buggy. Serial success alone
was insufficient to establish an acceptable fix. Remove all changes introduced
for this None-AA investigation: preparation flags/allocation, two-job worker
protocol, preparation barrier and internal-LUT trials. Restore the pre-None
source and exact early-packing firmware that was installed before these trials.
Preserve the preceding animation work, waveform/power state, user index and
unrelated reader changes. Copy the rejected implementation/test under
`/tmp/inx-aa-none-rejected-source` for diagnosis; it is not active source.
The rollback restores the previous behavior and latency, not a resolution of the
original intermittent None-AA underrun. That original defect remains open.

Rollback artifact verified before flashing:
`/tmp/inx-metalio-aa-early-packing.bin`, 6,088,000 bytes, SHA-256
`868184689d6d17ba936103f35941c7ca5fab9d5612f6deca7843fbadb1763e6d`.
Restored adapter/vendor provenance checks and root/SDK/core whitespace checks
pass. App-only rollback flash is logged in
`/tmp/inx-metalio-aa-none-rollback-flash.log`.

App-only rollback completed with written hash verified and device rebooted.
A fresh build of the restored source passes in 47.912 seconds;
`/tmp/inx-metalio-aa-none-rollback-build.log`. Its output matches the restored app byte for byte.
The build directory therefore also contains the restored implementation. No
serial capture is left open. The None-AA slowdown experiments are withdrawn;
the original intermittent underrun remains unresolved.

## Continue the actual None-AA underrun repair: balance feeder load

The user correctly rejects stopping at rollback. Re-examine the captured fault:
one per-core queue is empty while the other still has committed rows. Fixed
odd/even ownership prevents the faster core helping the core burdened by LCD
interrupt work. Keep the proven bounded 192-row prefill fixed at 96 rows/core;
thereafter claim the next row through the existing atomic counter. Publish the
owner before its FIFO commit, and initialize unclaimed owners to 255 so the ISR
cannot consume from stale parity. Every producer's row claims remain monotonic,
so each FIFO head still matches the global scan row. Restrict this scheduling
flag to S31 full-screen non-animated AA. No phase-frame preparation, buffer/task
allocation, waveform/scan/phase-count/pacing or power change is introduced.
A post-power-off diagnostic reports per-core row ownership for verification.

The production queue/ISR discrete-event test reproduces asymmetric fixed-owner
underruns and validates shared claims without wrong/duplicate/reordered rows.
It tests extreme prefill skew for deadlocks and confirms genuine aggregate
under-capacity still fails. The modeled row costs are synthetic test scenarios;
they do not prove a hardware throughput result. This design removes the observed
load imbalance without the rejected additional preparation latency.

The extended scheduler test covers a 19×19 grid of post-start per-core costs;
where fixed ownership completes, shared ownership must also complete. All rows
are checked through actual queue and ISR routines. Adapter, native/spatial AA,
Fast waveform, pad parking, S31 packing, provenance and recovery suites pass;
`/tmp/inx-aa-balanced-feed-tests.log`. Extended queue test:
`/tmp/inx-aa-balanced-feed-test.log`. Root/SDK/core whitespace checks pass.
Metalio build passes in 208.293 s;
`/tmp/inx-metalio-aa-balanced-feed-build.log`. App
`/tmp/inx-metalio-aa-balanced-feed.bin`: 6,088,416 bytes, SHA-256
`2592afc9ec163b0bab45cae7c3505224f967f6e2a5cd60c83097b2416aa431cc`.
This adds 416 bytes to the pre-experiment app, using existing queues, counters
and row metadata without new allocation, task or context field.

App-only flash verified its written hash and rebooted;
`/tmp/inx-metalio-aa-balanced-feed-flash.log`. Completed single-port capture
`/tmp/inx-metalio-aa-balanced-feed-live.log` records ten balanced native None-AA
updates at 868–878 ms. Pair each timing with its preceding METALIO-FEED line;
the separate HQ cover GL16 update at 1037 ms is not a None-AA timing. Core 0
supplies 374–381 rows and core 1 supplies 307–314 (total 688), demonstrating
real redistribution from the previous fixed 344/344 split. No underrun, timeout,
assertion, panic or backtrace is recorded. The original ~0.87-second update time
is preserved, unlike the rejected preparation builds. Captured activity spans
two books and next-chapter prefetch. USB capture is closed without another reset.
User confirmation of clean completion and responsive controls is still pending;
serial success does not establish the physical result.

The scheduler test also compiles without the S31 flag under strict unused-argument
warnings, confirming other LCD targets retain fixed ownership. The helper's
configuration-dependent argument is annotated unused on the same source line;
this has no runtime effect. Rebuild passes in
`/tmp/inx-metalio-aa-balanced-feed-config-build.log`; all app code/data segments
are unchanged except possible ELF-hash metadata. No additional flash/reset is
performed. The fast balanced build remains installed; physical clean-page/input
confirmation is pending, so the issue is not marked resolved.

## Native 4-bit italic f cuts into the preceding character

The user reports italic f clipping the preceding letter. The native text path
writes every glyph-bitmap pixel absolutely, including paper and light coverage.
A negative left bearing therefore overwrites already-rasterized neighboring
text. A simple MAX against the initial native page is incorrect because that
page was seeded with B/W text: it would retain black placeholders at AA edges.
Add a text-only per-pixel seen mask. The first glyph write replaces its B/W
placeholder; later writes to that pixel combine coverage with MAX. All coverage
levels and font bearings/advances are preserved. Image and explicit-white pixel
writes retain absolute semantics. Every native-AA reader entry opts into the
text layer; image-only entry does not allocate it. Metadata is reset per page
and freed with the renderer/geometry change. Cost when text AA is used: one
103,968-byte PSRAM bitmask and one Metalio-only pointer; no display waveform,
scan, queue or animation changes.

The host regression reproduces the old e/f cutoff using production renderChar
and checks the fixed result against an independent glyph-coverage union. It
covers embedded/streamed glyphs, oversized streamed row fallback, odd glyph
widths, every rotation/coverage pair, original advances, page reset, absolute
painting and safe mask-allocation failure. Image-window and combined-page suites
pass. The separate landscape TOC geometry suite fails identically against the
pre-change staged renderer (`/tmp/inx-native-text-landscape-baseline.log`), so
that pre-existing unrelated height assertion is not altered here.

Metalio build passes in 129.217 s; `/tmp/inx-native-text-overlap-build.log`.
App `/tmp/inx-native-text-overlap.bin`: 6,088,800 bytes, SHA-256
`168c8563339bda8ee032eec44010237ec409a765045407540fa2bb7d492ab01a`.
The overlap, image-window and combined-page tests pass under ASan/UBSan;
logs `/tmp/inx-native-text-overlap-test.log`, `/tmp/inx-native-text-image-test.log`
and `/tmp/inx-native-text-pipeline-test.log`. Root whitespace checks pass. The
current USB inventory has no Metalio port; the user has been asked to wake and
reconnect it. This image is built but not yet installed or physically verified.

## Animated AA slight gray drift after early-prefix acceleration

The user reports slight gray drift with text-AA animation. The early-only
packing shortcut still shortened the first spatial scan intervals; preserving
only later finishing conversion did not establish retention. Remove all
remaining animated white-word shortcuts and the early-selection helper. The
spatial header now hashes to Git blob
`cfb005f5cac37c28bd2c4db6285526b42871a9b9`, exactly matching the original scalar
packer restored after the first acceleration caused gray drift. Preserve the
accepted two-transition native waveform, synchronized final-white scan and
neutral release. No added GC16, extra cleanup/drive scans, guessed delay or
shutdown change. Animated cadence returns to the slower unaccelerated baseline;
no speed improvement is claimed. Keep the independent None-AA queue balancing
and the pending native-italic overlap fix in the same build.

All EPDiy, balanced feeder, native/spatial waveform, italic-overlap and image
pipeline host checks pass; `/tmp/inx-aa-animated-retention-tests.log`.
Root/SDK/core whitespace checks pass. USB reappeared during compilation, so a
single prior-build capture is running in
`/tmp/inx-aa-animated-retention-before-live.log` before the combined app flash.
Physical retention still requires a repeated-turn/idle check after installation.

The prior-build capture completed with only the boot spatial-AA submission and
boot GC16 visible; it provides no animation-turn timing comparison. The combined
Metalio build passes in 205.031 s;
`/tmp/inx-aa-animated-retention-build.log`. App
`/tmp/inx-aa-animated-retention.bin`: 6,087,776 bytes, SHA-256
`c5cddd51fb2ae452b548a5c8178a2cdc5c973f0e6e1a96097167e446c56bbbe5`.
This app includes the preserved None-AA balancing and the previously uninstalled
italic-glyph compositing repair. App-only flash log:
`/tmp/inx-aa-animated-retention-flash.log`.

Combined app-only flash completed with written hash verified and reboot;
`/tmp/inx-aa-animated-retention-flash.log`. This supersedes the italic-fix entry's
previous "not installed" status: the glyph repair is now installed in this app.
The completed 180-second capture
`/tmp/inx-aa-animated-retention-live.log` records successful boot GC16 at 1037 ms
and no underrun/timeout/assert/panic/backtrace, but no native-AA page submissions.
It therefore does not verify animated turn timing or physical gray retention.
Serial capture is closed. The user has been asked to perform ten Fast animated
turns followed by two minutes idle, and separately to check italic f overlap.
Both physical answers remain pending; do not mark retention or glyph appearance
verified on the device yet. The acknowledged cost is restoring unaccelerated
animation cadence; the independent fast None-AA feeder fix is retained.

## Restore animated speed and test scan-boundary output blanking

The user rejects the animation slowdown. The scalar rollback is withdrawn;
restore the fast white-word/block packer, retaining native waveform actions,
conditioning values, two-transition schedule and current None-AA/glyph fixes.
Inspect the LCD electrical control lifetime: lcd_do_update enabled XOE for the
whole cycle, including preparation gaps between scans. The vendor I2S end-frame
path disables output at frame boundaries. This is an observed backend difference,
not proof that it caused the reported drift.

Trial Metalio spatial-only frame output blanking: after epd_set_mode(1), configure
blanking and drive XOE low through a GPIO-only board hook. Actual full/window
scan start enables XOE immediately before LCD start. Frame finish stops LCD and
GDMA, then disables XOE before publishing completion to the controller task.
Abort follows the same ordering. After epd_set_mode(0), disable blanking without
re-enabling the pin. No ISR I2C, task APIs, allocations, guessed sleeps or extra
waveform scans. Rails, 201ms discharge/parking, all native gray tables and the
common final-white/release scans are unchanged. None/Fast/HQ-only modes keep the
original output handling. Code is guarded by the Metalio board flag so unrelated
LCD builds do not gain a board hook dependency. This is an electrical-boundary
trial needing hardware verification, not an established solution.

The production GPIO/scan-end test passes: output gating, late-IRQ idempotence,
completion ordering and aborts; both physical start sites checked. All waveform,
queue, adapter, board shutdown, native italic and image-pipeline suites pass;
`/tmp/inx-aa-frame-output-tests.log`. Root/SDK/core whitespace checks pass.
Metalio build passes in 48.714 s; `/tmp/inx-aa-frame-blanking-build.log`.
App `/tmp/inx-aa-frame-output.bin`: 6,088,176 bytes, SHA-256
`3ffa9748211fdd457bc5ecc2fcd5aea5080ff47615c91af44d9b44be214e90a7`.
No new frame allocation, buffer, task or render-context field. Ordinary modes
remain covered by their existing host checks; hardware speed/retention and
optical text appearance are still pending. App-only flash log:
`/tmp/inx-aa-frame-output-flash.log`.

Frame-blanking app flash verified. The completed capture
`/tmp/inx-aa-frame-output-live.log` records ten successful spatial AA updates
at roughly 1.50–1.66 s (the initial nine average 1596.7 ms). The board hook and
frame-finish routine are in IRAM; disassembly resolves the hook to a ROM GPIO
output write. The user still rejects the latency. This capture also contains
I2C ESP_ERR_INVALID_STATE errors after manual refresh and ends after a page-turn
commit without a completion record; do not describe the entire run as fault-free
or establish retention/input stability from it. No physical gray-retention
answer was provided.

Continue speed work by splitting spatial phase packing across both existing
feeder tasks. LUT changes are built in the controller; only cached changed bands
are packed, with each worker owning a contiguous range aligned to 64-byte output
cache lines. The existing phase frame becomes 64-byte aligned. Both prep owners
must acknowledge before scan jobs start; DMA still only copies rows. Abort on
prep timeout cancels and waits for both owners before releasing storage. Preserve
the native waveform, output blanking, fast packing, None queue balance and italic
fix. No third task, second frame buffer, guessed delays or waveform trimming.
Physical speed/retention still require validation.

All spatial concurrent/scalar output, prep-job barrier/timeout, frame output,
queue, waveform, board shutdown, glyph and image suites pass;
`/tmp/inx-aa-spatial-workers-tests.log`. Root/SDK/core whitespace checks pass.
Metalio build passes in 47.558 s;
`/tmp/inx-aa-spatial-workers-build.log`. App
`/tmp/inx-aa-spatial-workers.bin`: 6,088,480 bytes, SHA-256
`c5093a33af3ef43bd4f3e856535510638221c0eb8a57d53c8dc3319278a09575`.
The changed-band value occupies previous alignment padding; render_context
remains 252 bytes on S31. Existing packed phase storage is reused, now 64-byte
aligned. App-only flash log `/tmp/inx-aa-spatial-workers-flash.log`.

App-only parallel-spatial flash completed with written hash verified and reboot;
`/tmp/inx-aa-spatial-workers-flash.log`. Serial log
`/tmp/inx-aa-spatial-workers-live.log` records 9 successful animated
GL16 turns at 1234–1301 ms (mean 1281.3 ms).
The user confirms: "Speed is good; text stays clean and white" after the
Fast-animation/repeated-turn/two-minute-idle check. Keep this implementation.
That observed check supports speed, text and short idle retention on this device;
it is not a general long-term guarantee. The task serial capture is closed
without another device reset. No more waveform/animation experiments are added.
Separate I2C invalid-state errors remain present in the capture; they are not
claimed repaired by the animation change.

## Longer test reports gray drift on all screens, including library Fast

The user reports that the current build still drifts gray on all screens and
confirms library browsing/idle reproduces it. This overrides the prior short
"stays clean and white" acceptance; do not label overall retention fixed.
Keep the speed/glyph/None fixes. Do not change another waveform on an assumption
that AA is the only cause. Current code scopes frame-output blanking to animated
spatial GL; plain Fast still uses the frozen conditioned DU20 table and shared
pad/PMIC shutdown. New capture `/tmp/inx-fast-aa-isolation-live.log` records five
successful animated turns at 1256–1275 ms, followed by Home composition, but no
plain-Fast completion at that point. The user's library observation is valid;
this capture does not yet establish the exact failing boundary or causal mode.

Add diagnostic-only draw request/lock/power-on boundary events, plus idle-state
snapshots at 15/60/180 seconds after a completed draw. The idle poll takes the
display lock with zero timeout; PMIC ENABLE/PG, TCA inputs/output/config registers
and GPIO output latch/direction bits are read without writing pins, rails or
frames. A new draw resets the age. This can reveal unexpected retained controls,
new requests or a blocked refresh without rolling animation speed back. Snapshot
readbacks are not actual voltages and cannot prove optical retention.

The production idle-poll/snapshot test verifies deadlines, display-lock scope,
read-only operation, restart schedule and read failures; board sleep and adapter
suites pass. Logs `/tmp/inx-fast-gray-idle-diagnostics-test.log`,
`/tmp/inx-fast-gray-isolation-adapter-tests.log`,
`/tmp/inx-fast-gray-isolation-board-tests.log`. Metalio build passes in 48.009 s;
`/tmp/inx-fast-gray-isolation-build.log`. App
`/tmp/inx-fast-gray-isolation.bin`: 6,089,568 bytes, SHA-256
`6ee0b24a5a0ecd3e77300be70acdea315b2c89e21ba843b5d5cf7d6a28725fd4`.
Prior serial connection was closed before app-only flash;
`/tmp/inx-fast-gray-isolation-flash.log`. This is a diagnostic, not a new claimed
retention fix; waveform values, scan scheduling and shutdown are unchanged.

Diagnostic app-only flash verified its written hash. Capture
`/tmp/inx-fast-gray-isolation-live.log` records 13 plain Fast-DU20Clean requests
with aa=0, 590–610 ms, normal immediate shutdown readbacks and no scan faults.
It then enters sleep before an idle snapshot. A second single-port capture
`/tmp/inx-fast-gray-isolation-idle2-live.log` includes more library Fast draws,
a normal light-sleep wake/restart, and idle snapshots showing TCA latch=0x1420,
config=0xe3c0, requested=000, monitored panel output latch bits=0. The TPS does
not acknowledge at those delayed idle checks; its zero placeholder register
values are not successful reads or measured voltages. Output-latch state does
not establish analog rail discharge/optical retention.

The user reports no gray after the isolated three-minute library test, and
"Library still stays white" after the requested AA-to-library sequence. These
controlled outcomes do not invalidate the prior intermittent all-screen report.
They do not isolate a root cause; no corrective waveform/rail change is made.
The actual second capture contains only 15-second idle snapshots because new
updates/wake reset the age; do not claim logged 60/180-second snapshots.

Remove sleeping-TPS I2C probes from the diagnostics: only read its registers
if WAKEUP is already requested, otherwise read the expander/GPIO state without
waking it. The idle host suite now verifies three reads while asleep versus five
while awake and still forbids writes. This avoids provoking asleep-chip NACKs;
it is not a display-drift fix. Keep fast animation, balanced None-AA, glyph fix
and all current waveform/shutdown behavior.

Asleep-probe adjustment rebuild passes in 49.134 s;
`/tmp/inx-fast-gray-isolation-final-build.log`. App
`/tmp/inx-fast-gray-isolation-final.bin`: 6,089,584 bytes, SHA-256
`18727e9fa450ebccd9a6db959d03795ed88dc2c5248f26412a7e6f8d044d3d55`.
The updated idle host check passes along with adapter handoff/submission,
board shutdown and whitespace checks. App-only flash:
`/tmp/inx-fast-gray-isolation-final-flash.log`. Display rendering/scan timings,
waveforms, power sequence, optical gray values and user settings remain as in
the fast parallel-spatial app. Do not claim a new gray-drift repair from this
diagnostic-only change.

Final diagnostic-only app flash completed with written hash verified and reboot.
The 35-second verification capture
`/tmp/inx-fast-gray-isolation-final-live.log` records boot GC16 success (1041 ms)
and a 15-second idle snapshot: TCA reads succeed, latch=0x1420, config=0xe3c0,
monitored GPIO output latches all low, requested=000. TPS asleep probes are now
skipped; the displayed zero TPS register placeholders are unavailable readings,
not proof of zero physical voltage. No I2C error/scan fault/panic is recorded in
that short verification. Capture is closed and port released. The previous
reported intermittent drift remains open despite the two user-confirmed clean
three-minute comparisons; diagnostic installation is not a claimed optical fix.

## The Butterfly Garden opening illustrations render black

The user's uploaded EPUB contains a JPEG cover and then two palette GIF
illustrations: images/00002.gif (628×457) and images/00003.gif (628×872).
The source files decode normally; stb grayscale extrema are 3–254 and 2–254,
with means 244.74/245.36. They are mostly white-background artwork, not black
source images. The native Metalio compose/quality eligibility checks excluded
GIF, even though GIF already uses the shared stb decoder and supports native
capture. The combined AA/image path therefore rejected GIF native composition.
The effect on the physical display remains unverified because this patch has
not yet been installed on Metalio.

Extend both native eligibility checks to GIF, using the existing decoder's
16-level capture. Keep JPEG's direct streaming optimization exclusive to JPEG;
GIF follows the generic validated capture/copy path, preserving offsets/packing.
No display driver, waveform, refresh speed, gray calibration or book contents
are changed. Previously unsupported GIFs had no native Gray16 caches, so native
composition bypasses old legacy-plane entries without deleting unrelated caches.

The regression compiles actual stb decode, production grayscale scaler and
native capture emitter. Both supplied GIFs retain white and dark image content
at original size/downscale/cropped placement with valid packed bounds and no
partial-frame drawing; `/tmp/inx-butterfly-gif-native-test.log`. The composition
suite now covers GIF normal/prepared pages, cache hit/miss and Medium/Ultra AA;
`/tmp/inx-butterfly-gif-pipeline-test.log`. Copyrighted book assets are not added
to the repository; optional fixture extraction exists only in a temporary folder.
Physical image verification is still required after installing the app.

Metalio build passes in 103.428 s; `/tmp/inx-butterfly-gif-build.log`.
App `/tmp/inx-butterfly-gif.bin`: 6,089,584 bytes, SHA-256
`60da67d65ebabad9cf1efcfc0367bf477c8efb44dff3bcb4c1bef39a8023b987`.
Synthetic GIF capture, image-window, glyph overlap and combined pipeline suites
pass; the optional book test passes on both actual GIF assets. Running the new
pipeline regression against the pre-change staged ImageRender.cpp fails at the
GIF submission assertion (`/tmp/inx-butterfly-old-gif-pipeline.log`), establishing
that the new test catches the missing eligibility route. The unrelated EEGO
watchdog test cannot compile because EegoImageWorkBudget.h is absent in the
current tree; neither that test nor its production callback code is changed by
this patch. Root whitespace checks pass.

USB is currently absent. The user has been asked to wake/reconnect for the
already-authorized app-only flash. This app is ready but not yet installed;
no physical success is claimed. User index/staged changes are preserved.

Follow-up after the user reported no improvement: confirmed the GIF app above
was never flashed (USB remained absent). Expanded gif_native.py beyond the
previous decoded-buffer test: it now runs actual GifRender, StbImageDecode,
FsFile callbacks, decode-task body, renderProgressiveJpegFull, ImageRender::render
and composeNativeGrayscale together. Both original GIFs pass byte/pixel checks
for Medium/Ultra, original/downscaled/cropped placement, replacing an initially
black image rectangle and leaving outside pixels unchanged; ASan/UBSan enabled.
Task execution is synchronous on the host and cache storage is stubbed; this
is not physical display verification. Log: /tmp/inx-butterfly-full-gif-test.log.
The production C++ diff remains the two GIF eligibility additions above; no
new waveform or driver changes were introduced.

The first GIF eligibility build was subsequently flashed and hash-verified.
Hardware capture /tmp/inx-butterfly-full-live.log showed the actual remaining
failure: the source GIF opens with its expected 46,330-byte size, but native
composition returns immediately with shown=0 and window capture reports
decoded=0/captured=0. The legacy display cache is then replayed; its shown=1
means waveform submission, not successful decoding. User confirmed both
illustrations remained black. Thus the eligibility-only patch was insufficient.

Metalio's stb worker requested a contiguous 48 KiB internal stack. Change this
worker to xTaskCreatePinnedToCoreWithCaps using PSRAM and matching
vTaskDeleteWithCaps, keeping other boards' allocation unchanged. Use a private
static binary semaphore on Metalio instead of the caller's shared task
notification, so display notifications cannot release a stack-local decode job
early. Add explicit worker-allocation, stb failure-reason and successful decoded
size logging. No waveform changes. Regression rejects internal-stack creation,
requires the PSRAM API/private completion/caps deletion, and tests failed
creation. Both actual GIFs and a synthetic palette GIF pass. With the previous
JpegRender.cpp, this same constrained-allocation test fails at GifRender::render
(/tmp/inx-butterfly-stb-before-test.log).

Build /tmp/inx-butterfly-stb-build.log passes in 101.939 s. App:
/tmp/inx-butterfly-stb.bin, 6,090,288 bytes; SHA-256
5b6f39a434d2e62e37a01fcceee7b305208a67bc81d402a0b538edcddab90f53.
Second app installed and flash hash verified: /tmp/inx-butterfly-stb-flash.log.
On-device capture /tmp/inx-butterfly-stb-live.log now confirms:
- 00002.gif decodes 628x457, components=4, 841 ms; native composition shown=1.
- 00003.gif decodes 628x872, components=4, 1695 ms; native composition shown=1.
- Both submit the combined AA/image page successfully; revisiting the first
  image also succeeds through the new native cache.
No assert/Guru/Backtrace appears in this capture. The user explicitly confirmed
"Both display correctly" on this installed build. Serial capture is closed.
Changes remain uncommitted and the user's existing index is preserved.


## Fast gray drift recurs after repeated updates: scan output boundary

The user reports gray drift again after multiple Fast refreshes. This overrides
previous clean short observations; do not label overall retention fixed.
The currently installed GIF/decoder app remains the baseline. A single serial
capture /tmp/inx-fast-gray-recurrence-live.log records repeated plain Fast
updates at 590–599 ms, result=0, with completed power-down and low requested
TPS control/GPIO latch bits at the delayed idle checks. These readbacks do not
measure panel voltages or establish optical white retention.

Code inspection finds the Metalio scan-boundary XOE blanking introduced for
spatial animated GL is disabled for ordinary Fast, full GC16 and non-spatial GL.
Those paths leave output enabled between stopped scans, through feeder drain
and before PMIC shutdown begins. The existing I2S frame-end path disables
output each frame. Extend the LCD hook to every Metalio lcd_do_update cycle: it
blanks during prep/prefill, enables immediately before physical LCD start and
blanks after LCD/GDMA stop before completion publication. Final phase output
is therefore already disabled before the task starts PMIC reads/shutdown.
No ISR I2C, new delays/scans, waveform values, phase counts, animation timing,
GPIO-parking order or discharge waits change. This is a targeted output-boundary
trial, not a confirmed optical root cause.

The expanded test executes the production mode-selection prefix and ISR/hook
functions for Fast/GC16/GL16/spatial GL, repeated scans, abort and late IRQs. It
fails on the old Fast selection (/tmp/inx-fast-all-mode-blanking-before-test.log)
and passes with the fix. All 14 EPDiy host suites, the three EPDiy display-adapter
suites and the two board suites pass; individual logs /tmp/inx-fast-blanking-*.log.
The source manifest hash is updated only for render_lcd.c. The original Fast
cleanup, animation and native gray tables remain frozen by their passing tests.

Build passes in 24.923 s: /tmp/inx-fast-all-mode-blanking-build.log.
App /tmp/inx-fast-all-mode-blanking.bin: 6090288 bytes; SHA-256
c301e380b2184425e1c5065552f4cc901b478fceec7fbe13568d2d5cdda34f42.
Baseline idle comparison is still in progress; the new app is not installed yet.

The app installation initially lost USB repeatedly during long ROM and RAM
flasher transfers, leaving no bootable app. Raw boot output confirmed invalid
app magic; bootloader/partitions were not modified. Reconnection did not make
long transfers reliable. Recovery split the exact app into 24 sector-aligned
256 KiB sections (short final section), wrote each with Espressif's S31 RAM
flasher and verified its hash before proceeding. All 24 sections succeeded.
Then verify-flash checked all 6,090,288 bytes against the original app in one
operation: "Verification successful (digest matched)." The device was reset
afterward. Log: /tmp/inx-fast-all-mode-blanking-full-verify.log; section logs
/tmp/inx-fast-blanking-chunk-*.log and
/tmp/inx-fast-blanking-recovery-first-chunk.log.

Single-connection capture /tmp/inx-fast-all-mode-blanking-live.log is running.
The user has been asked for 20 Fast library updates and three minutes idle;
physical retention and Fast appearance are pending. No commit/push of this
trial has been made. Previous GIF decoder/image fixes remain in the app.


## Scan blanking rejected; isolate panel-logic switch without teardown

The user reports "Gray returns while idle" on the all-mode scan-blanking app.
The capture records successful Fast shutdowns and low GPIO/TPS requests, so
blanking is not sufficient. Revert render_lcd.c, its mode test and manifest to
the committed baseline. Animated blanking remains unchanged.

Rechecked TI TPS65185 sections 8.3.1/8.4: WAKEUP low completes the configured
discharge before sleep, so no speculative WAKEUP-delay change is made. Section
8.3.6 says the V3P3 logic switch is disabled/discharged in sleep. Immediate
post-shutdown readback on this device repeatedly remains ENABLE=0x20. The
earlier logic-cut trial also tore down LCD resources and reconnected pads only
after HV power-good, and failed on restart. It did not isolate logic cutoff.

New board-only trial: after the existing complete discharge and pad parking,
read ENABLE/PG. Clear only V3P3_EN when all HV/VCOM enable and monitored PG bits
are zero. Failed reads or live-HV state leave the switch alone. An already
sleeping/unresponsive TPS receives no write. On restart, keep the bus parked
through standby, explicitly restore V3P3, reconnect retained LCD/RMT routes,
then start HV. Peripherals are never deinitialized between draws; full sleep
keeps its existing teardown. No pulse-table, refresh-count, animation-speed or
VCOM calibration change. This is an isolated logic-supply trial, not a claimed
optical root cause.

Production board harness checks 25 cycles, full discharge/all-low before
cutoff, logic/pads-before-HV restoration, failed read/write/live-rail guards,
sleep-only teardown and repeat power-off. Log:
/tmp/inx-fast-logic-off-board-test.log. Driver submission/handoff, idle
diagnostics, unchanged Fast conditioning, animation, pad parking and original
animated frame-output tests pass. The epdiy submodule has no local changes.

Logic-only build passes in 102.515 s: /tmp/inx-fast-logic-off-build.log. App
/tmp/inx-fast-logic-off.bin: 6,090,576 bytes, SHA-256
b38a6c03525259407c4553d89ab7210706ac52d9d005298d666e9cd47ae1e7b4.
Installation uses short verified app sections after the earlier USB issue;
no bootloader, partition or SD changes. Hardware restart and retention are
still pending at this point.

All 24 short app writes succeeded, and whole-app verify-flash reports digest
matched: /tmp/inx-fast-logic-off-full-verify.log. The first live capture
/tmp/inx-fast-logic-off-live.log shows boot GC16 and subsequent spatial GL16
refreshes successfully powering up after shutdown. Each logged shutdown now
reads ENABLE=0x00, PG=0x00, controls=0x0000, rather than the previous ENABLE=0x20.
This verifies the new requested logic-off state and successful restart on this
device, not the optical outcome. Repeated Fast/three-minute idle feedback is
pending.


## AA-off comparison and animated final-white ordering trial

On the logic-off app the user still reports slight gray and emphasizes Fast
refresh graying. The requested AA-off/manual-refresh/text-only comparison is
answered "AA off stays white". Treat both observations as valid: ordinary
Fast must remain under investigation, and AA-enabled state/its preceding
history needs comparison. Do not declare either overall drift resolved or
AA definitively causal from this report. Native AA mode reset and B/W/gray
framebuffer conversion/history were inspected; no software handoff mismatch
was identified. No driver history is falsified/rebased.

The animated schedule currently moves the existing final white-target pulse
to the same global scan as the last gray drive (lastDrive+9). New Metalio-only
trial moves this pulse to lastDrive+10 and adds one cycle so the existing three
neutral release scans remain intact. It is a finish-order hypothesis, not
proof of optical cause. All earlier white actions/pulse counts/order and every
gray/black action keep their timing. Native gray calibration, local animation
speed profiles, packing, DU20 B/W Fast and non-animated AA remain unchanged.
No added full clear or whole-page white prepass. Non-Metalio schedules remain
on +9. Panel-logic shutdown remains the preceding installed trial.

The spatial host suite compares every target/old pair, all bands, both axes/
directions, all three profiles, parallel/scalar packed output and total pulse
counts/order. It independently requires final white after all gray/black drive
and three neutral release scans. The old +9 schedule fails the same output
comparison (/tmp/inx-aa-old-white-finish-test.log); new code passes
(/tmp/inx-aa-after-gray-finish-test.log). All 19 EPDiy/adapter/board suites pass;
individual logs /tmp/inx-aa-after-gray-*.log. Source manifest hashes updated
for render.c and output_common/spatial_wipe.h only.

Build passes in 24.087 s: /tmp/inx-aa-after-gray-finish-build.log.
App /tmp/inx-aa-after-gray-finish.bin: 6,090,576 bytes, SHA-256
c33fee9bc181870eeaed7599747b07b524aff3afb149115fc7eb5291303d3fdc.
App installation is underway through short verified sections. No commit/push.

The first installation attempts could not synchronize before any erase/write.
The preceding capture ends in Quick Wake light sleep. After the user's wake
confirmation, the retained /dev/cu.usbmodem1101 still returned zero bytes and
ROM synchronization received no data. Asked for physical USB reconnect while
awake. The logic-off app remains installed; the AA finish-order trial is not
yet installed and no physical success is claimed.


## User steers back to plain Fast: isolate unchanged-white reinforcement

The user reports "looks like fast refresh is the actual issue". The earlier
AA-off white result does not rule out intermittent plain Fast drift. Withdraw
the uninstalled AA finish-order trial: spatial_wipe.h, render.c, its test and
manifest were restored to committed baseline. Saved its patch only in
/tmp/inx-uninstalled-aa-finish.patch; do not install its app. No AA timing
change remains in the working source.

Prepare a Fast-only diagnostic relative to the currently installed logic-off
app. That baseline has ENABLE=0x00 and successful restart but no established
long-duration optical fix. Current preferred DU20 drives unchanged white ten
times per update. Test this one variable in a separate lazily allocated Metalio
PSRAM copy of the frozen preferred table: clear only (old=15,target=15) actions
for all twenty phases. All other 255 transitions, including every changed-pixel
cleanup and unchanged-black reinforcement, stay byte-identical. AA continues
using the immutable preferred reference, not the diagnostic copy. This is not
a claimed cause/fix or a permanent cleanup preference change. No GC16 prepass,
extra render, new pulse, gray calibration, phase count or power policy change
is introduced relative to the installed logic-off app.

Driver selects my_waveform_fast_no_white_repeat() for ordinary Fast and logs
Fast-DU20NoWhiteRepeat. Allocation failure returns the original profile, whose
actual selection is logged Fast-DU20Clean. On non-Metalio builds the function
aliases the original without allocation. The dedicated test compares every
action, checks reference immutability after AA initialization, both device
flags, cached allocation and failed-allocation fallback. The adapter checks
one DU submission and the actual selected pointer, boot-only GC16, unchanged
AA/image dispatch and recovery boundaries. USB is absent; requested wake and
direct reconnect while the build/tests proceed.

Fast-only build passes in 50.728 s: /tmp/inx-fast-white-repeat-build.log.
App /tmp/inx-fast-white-repeat.bin: 6,090,784 bytes; SHA-256
2aaab86ffd1f82900447f470327dc05256afcdddf1ac38bc6dcb1a963dccc8f7.
All 20 EPDiy/adapter/board suites pass, logs /tmp/inx-fast-white-repeat-*.log.
After the user confirmed direct USB reconnection, all 24 short app sections
were written and hash verified. Whole-image verify-flash reports digest
matched: /tmp/inx-fast-white-repeat-full-verify.log. No bootloader/partition
or SD write was used. Single serial capture /tmp/inx-fast-white-repeat-live.log
is recording. User asked for a library manual refresh, at least 20 plain Fast
updates and three minutes idle, with both retention and cleanup feedback.
Physical results are pending. Changes remain uncommitted/unpushed.


## Zero-repeat stays white but cleanup weak: four-pulse paper finish

User feedback on the installed no-repeat control: "Stays white; cleanup is too
weak". This supports the unchanged-white reinforcement tradeoff on this run;
it is not an indefinite retention guarantee or proof that all prior graying
shares this cause. The control capture contains 41 successful plain Fast
completions, 591–616 ms; its recorded idle checks reach 60 seconds after a draw.
I2C invalid-response/state errors remain in the capture, so it is not described
as entirely error-free. No scan failure/panic was observed.

Next Fast-only trial restores four unchanged-white actions at existing phases
12/14/16/18, instead of the old ten or the control's zero. It adds no phase or
extra full refresh. Every other old/target transition remains byte-identical
to preferred cleanup, including changed text/gray to white and black drive.
The API is renamed my_waveform_fast_paper_finish; the actual selected profile
is logged Fast-DU20Paper4 (or the original Fast-DU20Clean on allocation failure).
AA retains its original source/reference and schedule. Board logic-off remains
the installed baseline. These are binary paper-cleanup actions, not changes to
16-level gray calibration or source gray curves.

The detailed test verifies exactly four actions at their specified phases,
all other 255 transitions/20 phases unchanged, immutable AA reference, both
device flags and allocation/cache/failure behavior. All 20 relevant suites pass.
Build /tmp/inx-fast-paper4-build.log passes in 47.595 s. App
/tmp/inx-fast-paper4.bin: 6,090,784 bytes; SHA-256
0c67fa3e205f3774f25292bc3c7758b2272f33f9c795d15970e843109f6b9fa1.
Installation in progress through short verified app sections. Physical cleanup
and idle feedback pending; no commit/push. The zero-repeat app remains saved
for comparison/rollback.

All 24 four-pulse app sections were written and individually verified.
Whole-app verify-flash reports digest matched:
/tmp/inx-fast-paper4-full-verify.log. Single serial capture
/tmp/inx-fast-paper4-live.log records actual Fast-DU20Paper4 selection, repeated
successful power-up/DU completion and ENABLE=0x00/PG=0x00 on shutdown.
User asked for at least 20 library Fast updates and three minutes idle, comparing
cleanup and white stability. Feedback is pending. I2C response/state errors
remain present; no claim is made to have fixed those.

Final user feedback on the four-pulse build: "Cleanup is good and it stays
white". Keep the installed four-pulse Fast version. This confirms the user's
observed cleanup/retention comparison; do not claim indefinite retention or a
logged three-minute idle interval unless the capture actually contains one.
Final capture records 36 Fast-DU20Paper4 completions, timing range
(591, 603) ms, statuses ['0x0']. No captured scan fault, assertion,
Guru Meditation or result=0x400. Existing I2C errors are not claimed repaired.
The serial capture was closed without another device reset. No more waveform
trials are added. Working-tree and index changes remain uncommitted/unpushed;
the user staged files during this task and that index is preserved.


## Audio player progress refresh cadence

The user reports continuous Fast updates make the audio player display buggy,
then explicitly requests progress every five seconds and Half refresh on every
ten updates. Mp3ReaderActivity now shares a 5000-ms progress poll between its
main screen and visible TOC. The counter advances only when actual progress
is drawn: nine Fast draws then one Half, reset on player entry. An unchanged
elapsed second does not repaint/count (including paused playback). Full progress
redraws for chapter changes also follow the counter, while user controls render
immediately. The background mini-player uses the same five-second interval and
shared progress cleanup counter; pause/resume stays immediate and paused idle
mini updates stop. Playback tasks, speed and save-progress cadence are unchanged.

New host test compiles the production poll, progress renderer and counter, plus
the mini refresh predicate. It covers 4999/5000 ms boundaries, clock wrap, three
ten-update cycles, unchanged position, controls, chapter fallback, visible TOC
percentages and paused/busy mini behavior. Existing background ownership test
needed stale fake fields/methods updated to the already-existing drawer-only
viewport contract; no corresponding product change was made. All ten relevant
audio/navigation/accounting/ownership checks pass. Metalio build passes in
50.709 s: /tmp/inx-audio-progress-refresh-build.log. App
/tmp/inx-audio-progress-refresh.bin: 6,091,088 bytes; SHA-256
77cd8190f4e76fe20b86e5cca476eba2d343080feec1aa6bc7d756459f178093.
App installation is underway through short verified sections. The accepted
four-pulse Fast driver and existing user index changes are preserved. No
commit/push of this player change. Hardware cadence verification is pending.

Audio progress app installation completed: all 24 sections hash-verified, then
whole-app verify-flash digest matched:
/tmp/inx-audio-progress-refresh-full-verify.log. User opened an M4B and confirmed
"Yes, timing and controls are correct". In the single live capture
/tmp/inx-audio-progress-refresh-live.log, the first ten progress requests after
the playback screen are at 28105, 33109, 38118, 43119, 48122, 53121, 58130,
63139, 68139 and 73140 ms. First nine are Fast; the tenth is full=1 from the
requested HalDisplay::HALF_REFRESH, completing its driver GC16 at 74268 ms.
Request spacing is 4999–5009 ms; the next update returns to Fast. No captured
scan fault/panic follows playback start. Existing I2C errors elsewhere in the
capture are not claimed fixed. The capture was closed without another reset.
The accepted player scheduling change is installed, and all changes remain
uncommitted/unpushed with the user's index preserved.

## Audio-player bounded progress and simultaneous AA playback

The user reports a roughly one-second whole-screen gray pulse at irregular
intervals, including between scheduled progress draws. The original 180-second
capture ended before their "gray now" marker, so that marker is not correlated
to a particular refresh or TPS event. The extended capture restarted the device
into its saved EPUB; it later entered Quick Wake. No physical cause is inferred
from those logs. Existing intermittent I2C failures remain a separate observation.

The timer-only draw was still submitted as whole-panel Fast, and Metalio's HAL
ignored every displayWindow rectangle. EpdiyDriver now implements the existing
native epd_hl_update_window API: patch only the requested BW pixels into the
retained native front image, preserve gray pixels outside it, and scan the dirty
window with the accepted Fast waveform. Abandoned staged gray bases are discarded
in favor of the completed back image. Boot, explicit resync and unknown glass
retain whole-image fallback; a failed Fast does not append GC16. The dual-buffer
facade copies only window bits into its completed baseline, including odd edges,
so the next sync cannot restore stale timer values or publish outside edits.

The player returns the actual timer/track clearing rectangle from its existing
drawing code and uses it for nine ordinary updates; the tenth remains a full
Half refresh. A visible volume popup retains whole-panel Fast coverage. Background
mini-player and volume windows now use the real Metalio window path as well.
The accepted DU20Paper4 waveform, AA curves, speed and shutdown are unchanged.

While this was being checked, the user reported broken audio during animated-AA
page turns. The two EPDiy feeders run at configMAX_PRIORITIES-1 on cores 0/1;
AudioDecode/AudioOutput were pinned to those same cores at priorities 3/4. The
feeders' zero-delay yields do not schedule those lower-priority tasks. On Metalio
Plus only, both audio tasks now share the feeders' priority. They block normally
on PCM space/I2S; one-millisecond equal-priority time slicing is enabled in the
actual S31 framework (configUSE_TIME_SLICING=1, CONFIG_FREERTOS_HZ=1000). Other
boards keep priorities 3/4. No waveform cadence or audio speed is changed.

New run_epdiy_window.py exercises production driver/facade code with both buffer
modes: odd edges, native gray preservation, repeated updates, facade history,
invalid/unchanged windows, abandoned staging, startup/resync and failed-scan
fallbacks. Vendor draw-call checks include bounded DU selection and cleanup
policies. Existing policy/handoff/submission/Pro facade/rotation checks pass.
The audio scheduling test compiles actual task startup for both profiles and
models eligibility under sustained priority-24 work; it is not a hardware DMA
or optical test. Existing PCM loops, speed, cadence, background ownership,
volume, TOC, chapter accounting and lock/idle tests pass.

Metalio build /tmp/inx-audio-window-scheduling-build.log succeeds. App:
/tmp/inx-audio-window-scheduling.bin, 6,092,416 bytes, SHA-256
8777be3c081a37cfa3ce4774876b3a429bafcef8d63cffccff5437bcfd6faeb5.
Installation is in progress using individually verified app sections; hardware
playback/page-turn continuity, display underruns and gray-pulse checks are still
pending. User-staged changes are preserved; no commit/push.

Installation completed: all 24 app sections hash-verified, followed by whole-app
verify-flash "Verification successful (digest matched)" in
/tmp/inx-audio-window-scheduling-full-verify.log. Timestamped single serial
capture /tmp/inx-audio-window-scheduling-live.log confirms AudioOutput and
AudioDecode both at priority 24 with 96 PCM slots, background audio active while
animated-AA pages complete successfully. Early overlapping AA waveform times
are 1309 and 1323 ms, versus 1252 ms before audio started. No scan error or panic
was observed in that comparison. Playback continuity is not inferred from serial
success: the user explicitly confirmed "Audio stays continuous; pages look
correct" and "No gray pulse" on this installed build. This is their observed
trial result, not a guarantee of indefinite retention. The serial connection
was closed without another reset. No commit/push; staged changes are preserved.

The same capture later exposed four whole-panel Fast failures while audio was
active: result=0x400 and stream reason=2, at 60346/62256/64353/67414 ms. Every
missing row belonged to core 0 (lines 664/434/504/436); core 1's queue still had
prepared rows. This supersedes any overall no-error interpretation of the early
AA comparison above. The user then reported Fast had become laggy. No actual
bounded timer window was exercised in that capture (window-submission count 0),
so no claim is made that its hardware cadence was validated by this run.

The correction retains priority 24 only for AudioOutput, whose short I2S writes
must run during scans. AudioDecode returns to its original priority 3 and uses
the existing 96-slot PCM reserve, avoiding the newly introduced competition with
core 0's Fast feeder. The scheduling regression now requires exactly this split
and preserves other boards' 4/3 priorities. Waveforms, frame periods, scan queues,
AA animation speed and power-down remain unchanged. A follow-up build and device
comparison are in progress; the first combined build is not the final version.

Output-only peer build succeeds in 49.192 s:
/tmp/inx-audio-output-peer-build.log. App /tmp/inx-audio-output-peer.bin is
6,092,416 bytes, SHA-256
80ead3a86f148f1b22864ab73e8fe948d4f047a2214e3575e27dea95e3d8b8fd.
Production startup/scheduling, PCM output during the decoder-stall regression and
five-second/tenth-Half progress checks pass with output priority 24 and decoder
priority 3. This build is being installed; hardware Fast/AA concurrency comparison
is pending. No change to the engine/queue/waveform accompanies this correction.

The output-only peer app is installed: all 24 sections verified, and whole-app
verify-flash digest matched in /tmp/inx-audio-output-peer-full-verify.log. Live
capture /tmp/inx-audio-output-peer-live.log confirms output_priority=24,
decode_priority=3 and 96 PCM slots. At capture close, 24 Fast draws
after audio started completed in 593–595 ms and seven gray/AA draws in 1265–1328 ms,
with no failed scan result, line-buffer underrun, assertion or panic in the run.
This removes the four core-0 underruns seen with the decoder-boost trial.
The user confirms "Fast is responsive; audio stays continuous" and "No gray
pulse" on the corrected app. These are the user's observed results; indefinite
retention is not established. No timer window submissions were captured, so the
bounded-progress path remains host-checked rather than separately demonstrated
by this serial run. The capture was closed without resetting the device.
Changes remain uncommitted/unpushed, including the user's existing staged edits.

## Main-page volume popup after bounded updates

The user reports missing popup UI on Home/Library while volume still changes.
Pre-fix recording /tmp/inx-inx-volume-popup-before.log confirms actual volume
changes and overlay=volume dispatch. The driver submits native windows
x=336 y=34 w=544 h=103 at 24582/25699/26395 ms and returns success after
455–456 ms, yet the user sees no popup. This is a failed optical result despite
successful scan return codes; neither input routing nor the audio setting is
missing. The previous hardware trial did not exercise any native window.

Window pixel merging and facade baseline synchronization are retained, but the
Metalio draw now uses epd_hl_update_screen with MODE_DU for these requests. Its
existing dirty-line/column/unchanged-pixel masks drive only the changed window
pixels through the established full-height gate scan, avoiding the short
cropped-start path. The surrounding retained native grayscale image remains
unchanged. Full-panel Fast, AA, power shutdown, audio output/decode priorities
24/3 and progress cadence are untouched. Vendor-call regression now requires
dirty-masked full-height DU for window requests and has no cropped-window API
stub, so accidental reintroduction fails compilation. Window conversion/history,
grayscale submission, volume repetition, progress scheduling and audio task
startup regressions pass. A Metalio build and installation are underway; visible
popup appearance, updates and dismissal still require device confirmation.

Popup scan build succeeds in 48.723 s:
/tmp/inx-volume-popup-scan-build.log. App /tmp/inx-volume-popup-scan.bin is
6,092,016 bytes, SHA-256
51c1cdaf079349b3ea896f661292200eeabe247b9a5c8190950330b516c98587.
App sections are being hash-verified; a visible-device check is pending.

All 24 popup-scan app sections were hash-verified, followed by successful
whole-app digest verification in /tmp/inx-volume-popup-scan-full-verify.log.
Post-install recording /tmp/inx-volume-popup-scan-live.log captured successful
boot GC16 and subsequent GL16, then USB disconnected before a popup draw could
be logged. No post-install masked-window success is inferred from this capture.
The user independently tested the installed app and confirmed: "Popup appears,
updates, and disappears cleanly"; they also reconnected the device afterward.
The visible popup regression is resolved in that device check. The already-
accepted audio priorities, Fast waveform/cleanup and AA path remain unchanged.
Capture had already closed on disconnect; no further serial open/reset or flash
was done after successful visual confirmation. All changes remain uncommitted
and unpushed, with the user's staged changes preserved.

## Mini-player close without a blank transition

The user reports a white flash when exiting the light-drawer mini-player.
closeMini() previously called stop(), which cleared the framebuffer, requested
a page redraw and immediately displayed that frame, before closeMini restored
and displayed the drawer. On ordinary pages the redraw callback only schedules
rendering, so the first submitted frame could be blank white.

BackgroundAudio::stop now takes an optional redraw flag, default true to retain
existing callers' behavior. closeMini uses stop(false), then preserves its
existing orientation/input restoration and final drawer/page/reader repaint
ownership. Only the completed replacement is submitted in the drawer case.
Playback teardown, audio/display scheduling, waveforms and power handling are
unchanged. New mini_close.py compiles actual stop and close handlers against a
frame recorder: it requires one completed drawer frame and no clear, with one
playback teardown, restored orientation/input, cleared inset/overlay/actions,
reader/page callback ownership and unchanged ordinary-stop repaint behavior.
That test, background session/viewport and progress cadence regressions pass.
A Metalio build and app installation are underway; optical confirmation pending.

Mini-close Metalio build passes in 60.392 s: /tmp/inx-mini-close-build.log.
App /tmp/inx-mini-close.bin: 6,092,048 bytes; SHA-256
fdb477bc5e08a949b3d9f32d546052e196298a395ca1b12e3516a314f7aae985.
The app is being installed through individually verified short sections.
User-staged files remain preserved; no commit/push.

Mini-close app installation completed: all 24 sections hash-verified, followed
by whole-app digest matched in /tmp/inx-mini-close-full-verify.log. No additional
serial open/reset was performed after installation; this is a visible-transition
check, and the user has been asked to close the mini-player in the light drawer.
Optical feedback is pending; no retention/waveform changes or claims accompany
this UI fix. Working-tree and staged changes remain uncommitted/unpushed.

Final device feedback: "White flash is gone; drawer looks correct". Keep the
installed single-drawer-redraw close path. This confirms the user's visible
mini-player close check; no additional firmware trial was added. No commit/push.
