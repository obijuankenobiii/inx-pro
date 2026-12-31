#!/usr/bin/env python3
"""ASan/UBSan aggregation tests using the application's actual date conversion helpers."""
from pathlib import Path
import os
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[2]
source = (ROOT / 'src/state/Statistics.cpp').read_text()
def function(signature):
    start = source.index(signature)
    end = source.index('{', start) + 1
    depth = 1
    while depth:
        depth += (source[end] == '{') - (source[end] == '}')
        end += 1
    return source[start:end]
with tempfile.TemporaryDirectory(prefix='inx-statistics-test-') as directory:
    temp = Path(directory)
    dates = temp / 'dates.cpp'
    dates.write_text('#include <cstdint>\n' + '\n'.join(function(name) for name in [
        'int64_t civilToDay(', 'uint32_t dayToCivil(', 'int64_t readingDateToDay(', 'uint32_t readingDayToDate(']))
    exe = temp / 'data'
    for metalio in [0, 1]:
        subprocess.run([os.environ.get('CXX', 'c++'), '-std=c++17', '-Wall', '-Wextra', '-Werror',
                        f'-DFREEINK_DEVICE_METALIO_EINK4_PLUS={metalio}',
                        '-fsanitize=address,undefined', '-Isrc', str(dates), 'test/statistics_widgets/data.cpp',
                        'src/activity/page/components/widget/StatisticsChartData.cpp', '-o', str(exe)], cwd=ROOT, check=True)
        subprocess.run([str(exe)], check=True)
