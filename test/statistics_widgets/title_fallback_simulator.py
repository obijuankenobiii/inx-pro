#!/usr/bin/env python3
"""Actual SDL rendering: book.bin titles match the original statistics title pixels."""
from pathlib import Path
import importlib.util,struct,tempfile
from PIL import Image
spec=importlib.util.spec_from_file_location('statistics_capture',Path(__file__).with_name('simulator.py'))
m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
m.args.output=Path('/tmp/inx-top-books-title-fallback');m.args.output.mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(prefix='inx-title-fallback-sd-') as directory:
 sd=Path(directory);m.seed(sd)
 baseline=m.capture(sd,'titles-from-statistics',[5,5,5,0],4)
 for index,title in enumerate(['Strange Pictures','The Butterfly Garden','I Am Malala','A very long book title that must fit in the available space']):
  folder=sd/'.metadata/epub'/str(index+100)
  body=m.string(title)+m.string('Author')+m.string('')*13+struct.pack('<HH',0,0)
  (folder/'book.bin').write_bytes(struct.pack('<BIHHH',10,11+len(body),0,0,0)+body)
  stats=folder/'statistics.bin'
  if index<2:stats.unlink()
  else:
   data=stats.read_bytes();start=40+4+struct.unpack_from('<I',data,40)[0]
   end=start+4+struct.unpack_from('<I',data,start)[0]
   stats.write_bytes(data[:start]+m.string('')+data[end:])
 fallback=m.capture(sd,'titles-from-metadata',[5,5,5,0],4)
 assert Image.open(baseline).tobytes()==Image.open(fallback).tobytes(),'Metadata fallback must retain the real titles and chart pixels'
 print('SDL: missing/blank statistics titles render identically using real book.bin metadata')
