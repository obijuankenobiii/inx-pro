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
