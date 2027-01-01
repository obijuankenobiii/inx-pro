# Metalio Fast: three-repository comparison

This records the **earlier partial trial**, before the complete vendor import.
It is superseded by [the complete restore](metalio-vendor-fast.md) and the pinned
81-file source manifest. The differences below describe the superseded build.

References inspected at fixed commits:

| Repository | Commit | Role |
| --- | --- | --- |
| [vroland/epdiy](https://github.com/vroland/epdiy/tree/91e415704e18b1dfd59ca03164d61a443a0f8957) | `91e4157` | Generic EPDiy high-level, LUT, render context, renderer and LCD engine |
| [CloudZao/Metalio-E-INK4-Plus](https://github.com/CloudZao/Metalio-E-INK4-Plus/tree/8c3359f45a3ce88080d84ea584dce69afa112ff4) | `8c3359f` | Metalio waveform, profile selection, panel adapter, power sequence and S31 pipeline |
| [Free-Ink/freeink-sdk](https://github.com/Free-Ink/freeink-sdk/tree/eb38ed492fd1280f591d292ed7a582ac1e466576) | `eb38ed4` | SDK facade, refresh planning and board integration |
| [SDK-pinned Free-Ink/epdiy](https://github.com/Free-Ink/epdiy/tree/76d3793abf81f0bf9a7c1818495cd76d7679314f) | `76d3793` | The actual EPDiy dependency pinned by the inspected SDK |

The SDK's `.gitmodules` points at `Free-Ink/epdiy`, branch `esp32s31`; it does
not pin the inspected HEAD of `vroland/epdiy`. The three supplied repositories
therefore cannot all serve as an identical source baseline.

## Results

| Part | Current comparison |
| --- | --- |
| Raw normal DU table | Byte-identical to CloudZao: 1,280 bytes |
| Normal DU builder | Exact function match to CloudZao |
| Fast DU builder and descriptor | Exact match to CloudZao's 14-phase `my_waveform_fast_du()` |
| Fast waveform selection | Local Fast now selects the vendor 14-phase table |
| Changed-pixel/black update | Uses CloudZao's `MODE_DU | MODE_EQUALIZE_BLACK` call |
| Fast power-session end | Calls panel power-off immediately, as CloudZao does for ordinary completed draws |
| LCD phase scheduler | **Different**: CloudZao pre-fills then starts scans against a common phase-origin deadline; local code still starts scans from feeder tasks and applies a per-phase minimum period |
| LCD queue/ISR lifecycle | **Different**: CloudZao has per-phase readiness, `prefill_done` and feeder-space signals plus scan-failure handling absent from the local lifecycle |
| DU timing configuration | Local DU uses 63-row prefill and an 85-Hz minimum-period target, but these two values do **not** make its scheduler identical to the vendor engine |
| S31 LUT implementation | **Different**: the vendor has pre-shifted 1-KB lookup handling and other GL-specific logic; local code retains its own S31 packing/LUT implementation |
| High-level update implementation | Closely related to CloudZao, with remaining full-update masks and leading-skip bookkeeping differences |
| Generic upstream renderer | **Different**: upstream has a simpler frame/feed lifecycle; it is not the Metalio-specific S31 engine |
| SDK Fast planner | **Different**: inspected FreeInk selects short DU for changes up to one quarter of the screen and GC16 for larger changes; local Fast selects vendor Fast DU after initial/resync handling |
| SDK power timer | **Different**: inspected FreeInk drops VCOM after frames and schedules rail shutdown after 30 seconds; local non-Fast paths retain the older 150-ms policy |
| Panel shutdown adapter | Basic XOE/12-us/VCOM/PWRUP/WAKEUP ordering agrees; current CloudZao uses checked, synchronized PMIC writes, so the complete adapter is **not** identical |

Core files inspected for both generic upstream and CloudZao: `highlevel.c`,
`output_common/lut.c`, `output_common/render_context.c/.h`,
`output_lcd/lcd_driver.c`, `output_lcd/render_lcd.c`, `render.c`, and `epdiy.h`.
The SDK driver, board glue, submodule definition and pinned dependency were also
read. Byte differences include comments and include paths; the functional
differences above were inspected separately rather than inferred from hashes.

The comparison did not flash firmware or modify display implementation files.
The existing 14-phase trial remains a partial port and is not yet a complete
vendor baseline for the gray-drift test.
