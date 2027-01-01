"""Make NimBLE-Arduino's NPL compile against the ESP32-S31 Arduino SDK.

The S31 SDK supplies the Bluetooth controller/NPL integration itself.  The
NimBLE-Arduino copy still contains the NRF-style ISR callback signatures, so
the dependency needs the same small ESP-IDF compatibility split used by the
SDK headers.  This runs before compilation and is deliberately idempotent.
"""

from pathlib import Path

Import("env")


if env.subst("$PIOENV") != "metalio":
    Return()


root = Path(env.subst("$PROJECT_LIBDEPS_DIR")) / env.subst("$PIOENV") / "NimBLE-Arduino" / "src"


def disable_source(relative_path):
    source = root / relative_path
    disabled = source.with_suffix(source.suffix + ".metalio-disabled")
    if source.exists():
        source.rename(disabled)
        print(f"[NIMBLE-S31] disabled {source.relative_to(root)}")


# The S31 Arduino framework provides the complete NimBLE C/NPL implementation
# in libble_app.  NimBLE-Arduino still supplies the C++ API wrappers, but its
# bundled C implementation must not be compiled a second time (it uses the
# older S3 HCI/NPL ABI and also duplicates the SDK's symbols).
for source in root.rglob("*.c"):
    disable_source(source.relative_to(root))


def patch(path, replacements):
    path = root / path
    if not path.exists():
        print(f"[NIMBLE-S31] missing: {path}")
        return

    text = path.read_text()
    original = text
    for before, after in replacements:
        if before in text:
            text = text.replace(before, after)
    if text != original:
        path.write_text(text)
        print(f"[NIMBLE-S31] patched {path.relative_to(root)}")


patch(
    Path("nimble/porting/npl/freertos/include/nimble/npl_freertos.h"),
    [
        (
            "#ifdef ESP_PLATFORM\nvoid npl_freertos_hw_set_isr(int irqn, uint32_t addr);\n#else\nvoid npl_freertos_hw_set_isr(int irqn, void (*addr)(void));\n#endif",
            "#if defined(ESP_PLATFORM) || defined(CONFIG_IDF_TARGET_ESP32S31)\nvoid npl_freertos_hw_set_isr(int irqn, uint32_t addr);\n#else\nvoid npl_freertos_hw_set_isr(int irqn, void (*addr)(void));\n#endif",
        ),
    ],
)


patch(
    Path("nimble/porting/npl/freertos/src/npl_os_freertos.c"),
    [
        (
            "void\nnpl_freertos_hw_set_isr(int irqn, void (*addr)(void))\n{\n    switch (irqn) {\n    case RADIO_IRQn:\n        radio_isr_addr = addr;\n        break;\n    case RNG_IRQn:\n        rng_isr_addr = addr;\n        break;\n    case RTC0_IRQn:\n        rtc0_isr_addr = addr;\n        break;\n    }\n}",
            "#if defined(ESP_PLATFORM) || defined(CONFIG_IDF_TARGET_ESP32S31)\nvoid\nnpl_freertos_hw_set_isr(int irqn, uint32_t addr)\n{\n    (void)irqn;\n    (void)addr;\n}\n#else\nvoid\nnpl_freertos_hw_set_isr(int irqn, void (*addr)(void))\n{\n    switch (irqn) {\n    case RADIO_IRQn:\n        radio_isr_addr = addr;\n        break;\n    case RNG_IRQn:\n        rng_isr_addr = addr;\n        break;\n    case RTC0_IRQn:\n        rtc0_isr_addr = addr;\n        break;\n    }\n}\n#endif",
        ),
    ],
)


patch(
    Path("nimble/porting/npl/freertos/include/nimble/nimble_npl_os.h"),
    [
        (
            "#if NIMBLE_CFG_CONTROLLER\nstatic inline void\nble_npl_hw_set_isr(int irqn, void (*addr)(void))\n{\n    npl_freertos_hw_set_isr(irqn, addr);\n}\n\nstatic inline bool\nble_npl_hw_is_in_critical(void)\n{\n    return (uxGetCriticalNestingDepth() > 0);\n}\n#endif",
            "#if NIMBLE_CFG_CONTROLLER\n#if defined(ESP_PLATFORM) || defined(CONFIG_IDF_TARGET_ESP32S31)\n/* The ESP32-S31 controller owns its ISR vectors in the IDF Bluetooth stack. */\nstatic inline void\nble_npl_hw_set_isr(int irqn, uint32_t addr)\n{\n    (void)irqn;\n    (void)addr;\n}\n\nstatic inline bool\nble_npl_hw_is_in_critical(void)\n{\n    return false;\n}\n#else\nstatic inline void\nble_npl_hw_set_isr(int irqn, void (*addr)(void))\n{\n    npl_freertos_hw_set_isr(irqn, addr);\n}\n\nstatic inline bool\nble_npl_hw_is_in_critical(void)\n{\n    return (uxGetCriticalNestingDepth() > 0);\n}\n#endif\n#endif",
        ),
    ],
)


patch(
    Path("nimble/nimble/host/src/ble_hs_periodic_sync.c"),
    [
        (
            "    if((psync->lost_ev).event != NULL)\n        ble_npl_event_deinit(&psync->lost_ev);",
            "    ble_npl_event_deinit(&psync->lost_ev);",
        ),
    ],
)

print("[NIMBLE-S31] compatibility patch ready")
