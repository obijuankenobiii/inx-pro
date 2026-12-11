#!/usr/bin/env python3
from pathlib import Path
import subprocess
import tempfile
root=Path(__file__).resolve().parents[2]
sdk=root/'freeink-sdk/libs/hardware'
with tempfile.TemporaryDirectory(prefix='inx-audiobook-speed-') as temp:
    binary=Path(temp)/'speed'
    subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-Wno-unused-parameter',
        '-Wno-unused-private-field','-fsanitize=address,undefined','-DFREEINK_DEVICE_METALIO_EINK4=1',
        '-I'+str(sdk/'AudioManager/test/host/stubs'),'-I'+str(sdk/'InputManager/test/host/metalio_stubs'),
        '-I'+str(sdk/'BoardConfig/include'),'-I'+str(sdk/'AudioManager/include'),'-I'+str(root/'lib/Audio'),
        str(Path(__file__).with_name('speed.cpp')),str(sdk/'AudioManager/src/AudioManager.cpp'),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
