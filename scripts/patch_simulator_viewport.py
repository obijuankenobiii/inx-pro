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
