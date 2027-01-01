#!/usr/bin/env python3
"""Real SDL View link -> return -> repeated link -> page turn regression."""
from pathlib import Path
import os, re, subprocess, sys, tempfile, zipfile
from PIL import Image, ImageChops
ROOT=Path(__file__).resolve().parents[2]
out=Path(sys.argv[1] if len(sys.argv)>1 else '/tmp/inx-epub-link-simulator-verified')
out.mkdir(parents=True,exist_ok=True)
with tempfile.TemporaryDirectory(prefix='inx-epub-link-sd-') as directory:
 sd=Path(directory);(sd/'books').mkdir();book=sd/'books/Link test.epub'
 origin='<p><a href="destination.xhtml">Destination</a></p>'+''.join('<p>Origin reading page. Follow the internal link, then return to the original reading position without freezing.</p>' for _ in range(50))
 dest='<h1>Linked destination</h1><p>This is the linked chapter. The return button must go back to the original page.</p>'
 with zipfile.ZipFile(book,'w') as z:
  z.writestr('mimetype','application/epub+zip',compress_type=zipfile.ZIP_STORED)
  z.writestr('META-INF/container.xml','<?xml version="1.0"?><container version="1.0" xmlns="urn:oasis:names:tc:opendocument:xmlns:container"><rootfiles><rootfile full-path="OEBPS/content.opf" media-type="application/oebps-package+xml"/></rootfiles></container>')
  z.writestr('OEBPS/content.opf','<?xml version="1.0"?><package xmlns="http://www.idpf.org/2007/opf" version="3.0" unique-identifier="id"><metadata xmlns:dc="http://purl.org/dc/elements/1.1/"><dc:identifier id="id">link-regression</dc:identifier><dc:title>Link return regression</dc:title><dc:language>en</dc:language></metadata><manifest><item id="nav" href="nav.xhtml" media-type="application/xhtml+xml" properties="nav"/><item id="origin" href="origin.xhtml" media-type="application/xhtml+xml"/><item id="destination" href="destination.xhtml" media-type="application/xhtml+xml"/></manifest><spine><itemref idref="origin"/><itemref idref="destination"/></spine></package>')
  z.writestr('OEBPS/nav.xhtml','<html xmlns="http://www.w3.org/1999/xhtml" xmlns:epub="http://www.idpf.org/2007/ops"><head><title>Contents</title></head><body><nav epub:type="toc"><ol><li><a href="origin.xhtml">Origin</a></li><li><a href="destination.xhtml">Destination</a></li></ol></nav></body></html>')
  for name,body in [('origin',origin),('destination',dest)]:z.writestr('OEBPS/'+name+'.xhtml','<html xmlns="http://www.w3.org/1999/xhtml"><head><title>'+name+'</title></head><body>'+body+'</body></html>')

 env={k:v for k,v in os.environ.items() if not k.startswith('CROSSPOINT_SIM_')}
 actions=';'.join(['4000:TAP:0.2,0.065,650','5400:TAP:0.5,0.4',
                  '7200:TAP:0.89,0.93','9200:TAP:0.2,0.065,650','10600:TAP:0.5,0.4',
                  '12400:TAP:0.89,0.93','13900:SWIPE:0.85,0.5,0.15,0.5,200','15800:QUIT'])
 shots={'origin':3000,'destination':6500,'returned':8500,'second-return':13500,'page-turn':15000}
 env.update(CROSSPOINT_SIM_SD=str(sd),CROSSPOINT_SIM_OPEN_BOOK='/books/Link test.epub',
            CROSSPOINT_SIM_EPUB_SPINE='0',CROSSPOINT_SIM_EPUB_PAGE='0',CROSSPOINT_SIM_INPUT_SCRIPT=actions,
            CROSSPOINT_SIM_SCREENSHOTS=';'.join(f'{t}:{out}/{name}.bmp' for name,t in shots.items()))
 with (out/'run.log').open('w') as log:
  subprocess.run([str(ROOT/'.pio/build/simulator/program')],cwd=ROOT,env=env,
                 stdout=log,stderr=subprocess.STDOUT,timeout=30,check=True)
 log=(out/'run.log').read_text()
 assert log.count('[EPUB-LINK] navigate from=0/0 to=1')==2,'View link did not reach destination twice'
 assert log.count('[EPUB-LINK] back to=0/0')==2,'Return button did not restore origin twice'
 assert log.count('first page queued spine=0 saved_page=0')>=2,'Origin reload did not use the nonblocking cache-miss path'
 assert '[PAGE-TIMING]' in log and (re.search(r'next_spine=0 next_page=2',log) or
     '[EPUB-LINK][BUTTON] prepared-present after page=0/1' in log),'Reader did not accept page turns after return'
 for name in shots:
  image=Image.open(out/(name+'.bmp')).convert('RGB')
  assert image.convert('L').getextrema()==(0,255),name+' is blank'
  image.save(out/(name+'.png'))
 origin=Image.open(out/'origin.png').convert('RGB');returned=Image.open(out/'returned.png').convert('RGB')
 crop=(0,0,origin.width,origin.height-120)
 assert ImageChops.difference(origin.crop(crop),returned.crop(crop)).getbbox() is None,'Returning changed the original page body'
print('SDL passed: View link and back twice, uncached origin reloads, original page body restored and subsequent page turn responsive')
print(out)
