"""Keep simulator pointer coordinates on the physical canvas above content insets."""
from pathlib import Path
Import("env")
if env.subst("$PIOENV") == "simulator":
    source = Path(env.subst("$PROJECT_LIBDEPS_DIR")) / "simulator" / "simulator" / "src" / "HalGPIO.cpp"
    if source.exists():
        original = source.read_text()
        updated = original.replace("renderer.getScreenHeight()", "renderer.getFullScreenHeight()")
        if updated != original:
            source.write_text(updated)
            print("[SIMULATOR] Pointer coordinates use the full display canvas")

    # The device has separate active/write buffers. The simulator's old no-op
    # exposed EPUB's prepared next page whenever a sticky control updated.
    header = source.with_name("HalDisplay.h")
    implementation = source.with_name("HalDisplay.cpp")
    if header.exists() and implementation.exists():
        original = header.read_text()
        updated = original.replace("void syncWriteBufferFromActive() const {}", "void syncWriteBufferFromActive() const;")
        if updated != original:
            header.write_text(updated)
        original = implementation.read_text()
        marker = "void HalDisplay::syncWriteBufferFromActive() const"
        if marker not in original:
            implementation.write_text(original + '\nvoid HalDisplay::syncWriteBufferFromActive() const {\n  if (grayscalePreviewState.bwBaseValid)\n    std::memcpy(getFrameBuffer(), grayscalePreviewState.bwBase.data(), BUFFER_SIZE);\n}\n')

    # Quality images use absolute GRAY2 planes. The old overlay-only preview
    # hid a cover drawn on white and recolored unrelated text outside windows.
    if implementation.exists():
        import runpy
        patcher = Path(env.subst("$PROJECT_DIR")) / "scripts" / "simulator_preview.py"
        patch = runpy.run_path(str(patcher))["patch_quality_preview"]
        original = implementation.read_text()
        updated = patch(original)
        if updated != original:
            implementation.write_text(updated)
            print("[SIMULATOR] Absolute quality grayscale preview and window bounds corrected")
