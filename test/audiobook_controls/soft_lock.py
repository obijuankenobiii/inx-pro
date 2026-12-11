#!/usr/bin/env python3
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix='inx-softlock-') as temp:
    binary=Path(temp)/'test'
    subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
        '-I'+str(root/'lib/Audio'),str(Path(__file__).with_suffix('.cpp')),'-o',str(binary)],check=True)
    subprocess.run([str(binary)],check=True)
