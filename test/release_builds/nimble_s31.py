#!/usr/bin/env python3
"""Check clean-install NimBLE header selection and repeated PlatformIO patching."""
import contextlib
import io
from pathlib import Path
import runpy
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / 'scripts/patch_nimble_s31.py'
UPSTREAM_CONFIG = '''// Indicate that NimBLE Arduino headers are being used,
// allows for drop-in compatibility with the esp-nimble-cpp library where it is not defined.
#define USING_NIMBLE_ARDUINO_HEADERS (1)
'''


class ScriptReturn(Exception):
    pass


class NimbleS31(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='release-nimble-')
        self.addCleanup(self.temp.cleanup)
        self.directory = Path(self.temp.name)
        self.source = self.directory / 'metalio/NimBLE-Arduino/src'
        self.source.mkdir(parents=True)
        self.config = self.source / 'nimconfig.h'
        self.config.write_text(UPSTREAM_CONFIG)
        self.c_source = self.source / 'nimble/porting/npl/freertos/src/npl_os_freertos.c'
        self.c_source.parent.mkdir(parents=True)
        self.c_source.write_text('/* bundled NPL must not duplicate libble_app */\n')

    def patch(self, environment='metalio'):
        directory = self.directory

        class Env:
            def subst(self, value):
                return {'$PIOENV': environment, '$PROJECT_LIBDEPS_DIR': str(directory)}[value]

        def script_return():
            raise ScriptReturn()

        with contextlib.redirect_stdout(io.StringIO()):
            try:
                runpy.run_path(str(SCRIPT), init_globals={
                    'env': Env(), 'Import': lambda name: None, 'Return': script_return})
            except ScriptReturn:
                pass

    def compile_controller(self, s31):
        # Match NimBLEDevice::init's header-dependent controller initialization.
        # S31 puts these fields inside .ble; older ESP controllers expose them
        # directly. SDK nimble_port_init owns initialization in the S31 path.
        code = '''#include "nimconfig.h"
#define ESP_IDF_VERSION 60100
#define ESP_IDF_VERSION_VAL(a, b, c) ((a) * 10000 + (b) * 100 + (c))
struct LeConfig { int nimble_max_connections, ble_ll_rsp_dup_list_count, ble_ll_adv_dup_list_count; };
#ifdef CONFIG_IDF_TARGET_ESP32S31
struct ControllerConfig { LeConfig ble; };
#else
using ControllerConfig = LeConfig;
#endif
void init() {
#if ESP_IDF_VERSION < ESP_IDF_VERSION_VAL(5, 0, 0) || defined(USING_NIMBLE_ARDUINO_HEADERS)
    ControllerConfig bt_cfg{};
    bt_cfg.nimble_max_connections = 3;
    bt_cfg.ble_ll_rsp_dup_list_count = 100;
    bt_cfg.ble_ll_adv_dup_list_count = 100;
    (void)bt_cfg;
#endif
}
#if defined(CONFIG_IDF_TARGET_ESP32S3) && !defined(USING_NIMBLE_ARDUINO_HEADERS)
#error S3 must retain the bundled Arduino headers
#endif
'''
        unit = self.directory / 'controller.cpp'
        unit.write_text(code)
        target = 'ESP32S31' if s31 else 'ESP32S3'
        return subprocess.run(['c++', '-std=c++17', '-Wall', '-Wextra', '-Werror', '-fsyntax-only',
                               '-DCONFIG_IDF_TARGET_' + target + '=1', '-I' + str(self.source), str(unit)],
                              capture_output=True, text=True)

    def test_fresh_install_controller_abi_and_idempotence(self):
        broken = self.compile_controller(s31=True)
        self.assertNotEqual(broken.returncode, 0)
        self.assertIn('nimble_max_connections', broken.stderr)
        self.patch()
        for s31 in (True, False):
            result = self.compile_controller(s31)
            self.assertEqual(result.returncode, 0, result.stderr)
        self.assertFalse(self.c_source.exists())
        self.assertTrue(self.c_source.with_suffix('.c.metalio-disabled').exists())
        contents, modified = self.config.read_bytes(), self.config.stat().st_mtime_ns
        self.patch()
        self.assertEqual(self.config.read_bytes(), contents)
        self.assertEqual(self.config.stat().st_mtime_ns, modified)

    def test_other_environments_are_untouched(self):
        for environment in ('sticky', 'x4pro', 'murphy_m4', 'picco', 't5s3', 'eego_a4', 'simulator'):
            self.patch(environment)
            self.assertEqual(self.config.read_text(), UPSTREAM_CONFIG)
            self.assertTrue(self.c_source.exists())

    def test_missing_or_changed_dependency_fails_early(self):
        self.config.unlink()
        with self.assertRaisesRegex(RuntimeError, 'required dependency file missing'):
            self.patch()
        self.config.write_text('// Unsupported future dependency layout\n')
        with self.assertRaisesRegex(RuntimeError, 'unsupported dependency contents'):
            self.patch()


if __name__ == '__main__':
    unittest.main()
