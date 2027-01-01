#!/usr/bin/env python3
"""Exercise fork and resolved-package checks against real temporary Git repos."""
import contextlib
import importlib.util
import io
import json
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location('sources', ROOT / 'scripts/verify_build_sources.py')
sources = importlib.util.module_from_spec(spec)
spec.loader.exec_module(sources)
pio = shutil.which('pio') or shutil.which('platformio')
CONFIG = dict(json.loads(subprocess.check_output([pio, 'project', 'config', '--json-output'], cwd=ROOT, text=True)))


def git(path, *args):
    return sources.git(path, *args)


class BuildSources(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='release-sources-')
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.sdk = self.root / sources.SDK
        self.epdiy = self.sdk / sources.EPDIY
        for parent, path, name in [(self.root, sources.SDK, 'freeink-sdk'), (self.sdk, sources.EPDIY, 'epdiy')]:
            checkout = parent / path
            checkout.mkdir(parents=True)
            git(checkout, 'init', '-q')
            git(checkout, '-c', 'user.name=Build Test', '-c', 'user.email=test@example.invalid',
                '-c', 'commit.gpgsign=false', 'commit', '-q', '--no-verify', '--allow-empty', '-m', 'fixture')
            url = f'https://github.com/obijuankenobiii/{name}.git'
            git(checkout, 'remote', 'add', 'origin', url)
            git(parent, 'config', '-f', '.gitmodules', f'submodule.{path}.url', url)
        for directory in ['libs/hardware/BoardConfig', 'libs/display/FreeInkDisplay']:
            (self.sdk / directory).mkdir(parents=True)

    def verify(self, environment='metalio', resolved=False, dependencies=None):
        options = dict(CONFIG[f'env:{environment}'])
        if dependencies is not None:
            options['lib_deps'] = dependencies
        with contextlib.redirect_stdout(io.StringIO()):
            sources.verify_libraries(self.root, environment, options, resolved)

    def links(self):
        library = self.root / '.pio/libdeps/metalio'
        library.mkdir(parents=True)
        for name, path in [('BoardConfig', 'libs/hardware/BoardConfig'),
                           ('EInkDisplay', 'libs/display/FreeInkDisplay'), ('epdiy', sources.EPDIY)]:
            (library / (name + '.pio-link')).write_text(json.dumps({
                'cwd': str(self.root), 'spec': {'uri': 'symlink://freeink-sdk/' + path}}))
        return library

    def test_own_repositories(self):
        for parent, path, name in [(self.root, sources.SDK, 'freeink-sdk'), (self.sdk, sources.EPDIY, 'epdiy')]:
            with contextlib.redirect_stdout(io.StringIO()):
                sha = sources.verify_repository(parent, path, name)
            self.assertEqual(sha, git(parent / path, 'rev-parse', 'HEAD'))

    def test_reject_upstream_configuration(self):
        git(self.sdk, 'config', '-f', '.gitmodules', f'submodule.{sources.EPDIY}.url', 'https://github.com/vroland/epdiy.git')
        with self.assertRaises(ValueError):
            sources.verify_repository(self.sdk, sources.EPDIY, 'epdiy')

    def test_reject_upstream_checkout(self):
        git(self.sdk, 'remote', 'set-url', 'origin', 'https://github.com/Free-Ink/freeink-sdk.git')
        with self.assertRaises(ValueError):
            sources.verify_repository(self.root, sources.SDK, 'freeink-sdk')

    def test_all_effective_environments(self):
        for environment in sources.ENVIRONMENTS:
            self.verify(environment)

    def test_reject_registry_replacement(self):
        deps = list(dict(CONFIG['env:metalio'])['lib_deps'])
        deps = [item for item in deps if not item.startswith('epdiy=')]
        self.assertNotIn('vroland/epdiy@2.1.3', deps)
        with self.assertRaises(ValueError):
            self.verify(dependencies=deps + ['vroland/epdiy@2.1.3'])

    def test_reject_extra_remote_dependency(self):
        deps = list(dict(CONFIG['env:metalio'])['lib_deps'])
        for extra in ['https://github.com/vroland/epdiy.git', 'vroland/epdiy@2.1.3',
                      'epdiy@2.1.3', 'https://github.com/Free-Ink/freeink-sdk.git']:
            with self.subTest(extra=extra), self.assertRaises(ValueError):
                self.verify(dependencies=deps + [extra])

    def test_resolved_packages(self):
        self.links()
        self.verify(resolved=True)

    def test_reject_wrong_resolved_source(self):
        library = self.links()
        (library / 'epdiy.pio-link').write_text(json.dumps({
            'cwd': str(self.root), 'spec': {'uri': 'symlink://freeink-sdk/libs/display/FreeInkDisplay'}}))
        with self.assertRaises(ValueError):
            self.verify(resolved=True)

    def test_reject_shadow_package(self):
        library = self.links()
        (library / 'epdiy').mkdir()
        with self.assertRaises(ValueError):
            self.verify(resolved=True)

    def test_reject_missing_package(self):
        with self.assertRaises(ValueError):
            self.verify(resolved=True)


if __name__ == '__main__':
    unittest.main()
