# Metalio internal heap

Run `python3 test/metalio_heap/run.py`,
`python3 test/audiobook_controls/display_contention.py`, and
`python3 test/audiobook_controls/buffered_playback.py` from the application root.
Run `python3 libs/display/epdiy/test/host/test_queue_lease.py` from the SDK root.

Metalio ordinary application allocations prefer PSRAM. Its 16 KB Arduino
application loop and two 6 KB audio worker stacks use PSRAM; task sizes,
priorities and affinities remain unchanged. The persistent loop is never deleted;
audio workers use the matching WithCaps deletion API. Driver/system tasks keep
their existing memory policy. A missing/full PSRAM pool falls back to normal
Arduino loop creation.

The display's two existing 104-row queues lease 63,232 bytes of internal DMA
capable storage during a waveform. Their pointer metadata remains in PSRAM.
Both queues must allocate before either feeder is notified; any partial failure
rolls back without starting LCD. The rows are freed only after callbacks detach,
output is off and all started feeders acknowledge. A stuck cancellation join
aborts while retaining live memory. There are no per-scan allocations.

The small spatial AA action LUT/band map remain in fast SRAM. Front/back/diff
framebuffers, conversion LUT, spatial packed frame and display worker stacks
remain in PSRAM. Waveforms, phase cadence, scan queue depth/prefill and panel
shutdown are unchanged.

The host checks run production task creation/queue code, allocation failure,
repeated lease/release, ring wrap and cleanup. Hardware checks must record free
internal heap at Home with the SD card mounted, during background audio, and
after stopping playback; verify repeated Fast/AA updates, settings persistence,
no gray drift and continuous audio. Build-time remaining SRAM is not a runtime
free-heap measurement.

For long M4B books, also run `python3 test/m4b_metadata/compact_index.py`.
The selected audio track's sample-size index is compacted in place to uint16
only after validating every value fits; oversized entries retain the original
uint32 representation. Frame-offset lookups handle either format. A failed
shrink keeps the original allocation with valid packed data. The ASan/UBSan
regression checks size boundaries, allocation failure, seek order, cleanup and
all packet offsets/sizes in the locally provided Dark Age audiobook when present.
This reclaims 5,267,936 bytes for its 2,633,968 samples; it does not alter the file.

Final Metalio hardware capture (SD mounted): fresh Home 205,964 bytes internal
free, Dark Age active 186,344 bytes, and after explicit player X/close 204,832
bytes. Repeated animated-AA turns complete 46/46 scans. A separate full-quality
non-spatial image path still exhibits the pre-existing audio-load underrun;
these heap changes do not establish a fix for that path.
