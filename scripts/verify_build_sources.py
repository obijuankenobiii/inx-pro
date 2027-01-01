"""Reject CI builds that bypass the recorded obijuankenobiii submodules."""

import argparse
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys


ENVIRONMENTS = ('sticky', 'x4pro', 'murphy_m4', 'picco', 't5s3', 'eego_a4', 'metalio')
SDK = 'freeink-sdk'
EPDIY = 'libs/display/epdiy'
OWNER = 'obijuankenobiii'


def git(directory, *args):
    return subprocess.check_output(['git', '-C', str(directory), *args], text=True).strip()


def repository_name(url):
    match = re.fullmatch(r'(?:https://github\.com/|git@github\.com:|ssh://git@github\.com/)([^/]+/[^/]+?)(?:\.git)?/?', url)
    return match.group(1) if match else None


def verify_repository(parent, path, repository):
    expected = f'{OWNER}/{repository}'
    configured = git(parent, 'config', '-f', '.gitmodules', '--get', f'submodule.{path}.url')
    checkout = parent / path
    origin = git(checkout, 'remote', 'get-url', 'origin')
    for label, url in [('submodule URL', configured), ('checkout origin', origin)]:
        if repository_name(url) != expected:
            raise ValueError(f'{path}: {label} must use {expected}; got {url}')
    sha = git(checkout, 'rev-parse', 'HEAD')
    print(f'{expected}: {sha} ({origin})')
    return sha


def verify_libraries(root, environment, options, resolved=False):
    required = {
        'BoardConfig': f'{SDK}/libs/hardware/BoardConfig',
        'EInkDisplay': f'{SDK}/libs/display/FreeInkDisplay',
    }
    if environment == 'metalio':
        required['epdiy'] = f'{SDK}/{EPDIY}'
    dependencies = options['lib_deps']
    for name, path in required.items():
        spec = f'{name}=symlink://{path}'
        if spec not in dependencies:
            raise ValueError(f'{environment}: expected local dependency {spec}')
        for other in dependencies:
            if other.partition('=')[0].casefold() == name.casefold() and other != spec:
                raise ValueError(f'{environment}: conflicting dependency {other}')
        if not resolved:
            continue
        library_dir = root / '.pio' / 'libdeps' / environment
        link = library_dir / f'{name}.pio-link'
        if link.is_file():
            metadata = json.loads(link.read_text())
            uri = metadata['spec']['uri']
            if not uri.startswith('symlink://'):
                raise ValueError(f'{environment}: {name} resolved to {uri}')
            target = Path(metadata['cwd']) / uri.removeprefix('symlink://')
        else:
            target = library_dir / name
        if not target.exists() or target.resolve() != (root / path).resolve():
            raise ValueError(f'{environment}: {name} does not resolve to {root / path}')
        shadow = library_dir / name
        if shadow.exists() and shadow.resolve() != (root / path).resolve():
            raise ValueError(f'{environment}: another installed {name} shadows the local fork')
    # A second remote SDK/EPDiy spec can override the explicitly named symlink.
    for spec in dependencies:
        location = spec.partition('=')[2] if '=' in spec else spec
        if not location.startswith('symlink://'):
            if re.search(r'(?:^|/)(?:freeink-sdk|epdiy)(?:\.git)?(?:[#@/]|$)', location, re.IGNORECASE):
                raise ValueError(f'{environment}: remote display dependency is forbidden: {spec}')
    print(f'{environment}: local fork dependencies verified' + (' (resolved packages)' if resolved else ''))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--environment', action='append', choices=ENVIRONMENTS)
    parser.add_argument('--resolved', action='store_true', help='also verify installed PlatformIO library links')
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    sdk_sha = verify_repository(root, SDK, 'freeink-sdk')
    epdiy_sha = verify_repository(root / SDK, EPDIY, 'epdiy')
    pio = shutil.which('pio') or shutil.which('platformio')
    if not pio:
        raise ValueError('PlatformIO is required to inspect effective environment dependencies')
    config = dict(json.loads(subprocess.check_output(
        [pio, 'project', 'config', '--json-output'], cwd=root, text=True)))
    for environment in args.environment or ENVIRONMENTS:
        verify_libraries(root, environment, dict(config[f'env:{environment}']), args.resolved)
    if summary := os.environ.get('GITHUB_STEP_SUMMARY'):
        with open(summary, 'a') as output:
            output.write(f'FreeInk SDK: `{OWNER}/freeink-sdk@{sdk_sha}`  \n'
                         f'EPDiy: `{OWNER}/epdiy@{epdiy_sha}`\n')


if __name__ == '__main__':
    try:
        main()
    except (ValueError, KeyError, OSError, subprocess.CalledProcessError) as error:
        print(f'Build source verification failed: {error}', file=sys.stderr)
        sys.exit(1)
