#!/usr/bin/env python3
from pathlib import Path
import subprocess,tempfile
ROOT=Path(__file__).resolve().parents[2]
with tempfile.TemporaryDirectory(prefix='inx-web-download-') as d:
 exe=Path(d)/'download'
 subprocess.run(['c++','-std=c++17','-O2','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
  '-I'+str(ROOT/'src'),str(ROOT/'test/web_transfer/download.cpp'),'-o',str(exe)],check=True)
 subprocess.run([str(exe)],check=True)
