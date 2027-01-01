#!/usr/bin/env python3
"""Quick theme picker: actual Home hold, browse/apply persistence, edit and add flows."""
from pathlib import Path
import importlib.util,os,re,struct,subprocess,tempfile,sys
from PIL import Image
ROOT=Path(__file__).resolve().parents[2]
HOLD_MS=int(re.search(r'thresholdMs\s*=\s*(\d+)',(ROOT/'src/activity/page/components/home/ThemeHold.h').read_text())[1])
spec=importlib.util.spec_from_file_location('statistics_capture',ROOT/'test/statistics_widgets/simulator.py')
m=importlib.util.module_from_spec(spec);spec.loader.exec_module(m)
OUT=Path('/tmp/inx-quick-themes');OUT.mkdir(exist_ok=True)
def record(name,layout,widgets,styles):
 data=m.theme(styles,layout=layout);end=7+struct.unpack_from('<I',data,3)[0]
 body=bytearray(data[end:-2]);body[1:5]=bytes(widgets)
 if 1 in widgets:body[13:17]=bytes([5]*4)
 return m.string(name)+body
THEMES=bytes([38,3,1])+record('Reading',4,[17,17,17,0],[2,3,5,0])+record('Everyday',1,[3,6,0,0],[0]*4)+record('Books',5,[1,19,17,0],[0,0,5,0])+bytes([0,0])
def run(sd,name,actions,shots,themes=THEMES):
 (sd/'.system/home_themes.bin').write_bytes(themes)
 env={k:v for k,v in os.environ.items() if not k.startswith('CROSSPOINT_SIM_')}
 env.update(CROSSPOINT_SIM_SD=str(sd),CROSSPOINT_SIM_INPUT_SCRIPT=actions,
  CROSSPOINT_SIM_SCREENSHOTS=';'.join(f'{ms}:{OUT}/{name}-{label}.bmp' for ms,label in shots))
 with (OUT/(name+'.log')).open('w') as log:
  subprocess.run([str(ROOT/'.pio/build/simulator/program')],cwd=ROOT,env=env,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=45)
 for _,label in shots:
  with Image.open(OUT/f'{name}-{label}.bmp') as image:image.save(OUT/f'{name}-{label}.png')
 return (OUT/(name+'.log')).read_text()
with tempfile.TemporaryDirectory(prefix='inx-quick-theme-sd-') as d:
 sd=Path(d);m.seed(sd)
 if '--delete-only' not in sys.argv:
  log=run(sd,'switch','2500:TAP:0.5,0.5,1800;6000:SWIPE:0.15,0.5,0.7,0.5,250;8500:SWIPE:0.7,0.5,0.3,0.5,250;11000:SWIPE:0.7,0.5,0.3,0.5,250;13500:TAP:0.5,0.5;16500:QUIT',[(5200,'picker'),(7800,'reading'),(10300,'return'),(12800,'next'),(15800,'applied')])
  assert '[THEME-QUICK] shown selected=1 active=1 count=3' in log
  assert '[THEME-QUICK] shown selected=0 active=1 count=3' in log,'Right swipe at the left edge must browse, not close'
  assert '[THEME-QUICK] shown selected=2 active=1 count=3' in log
  assert (sd/'.system/home_themes.bin').read_bytes()[2]==2,'Selected theme must be saved'
  picker=log.split('[SIM] Activity: ThemePicker',1)[1].split('[SIM] Activity: Home',1)[0]
  assert picker.count('[THEME-QUICK] preview index=')==3,'Browse must reuse cached neighbor previews'
  assert '[SLIDE-PREVIEW]' not in picker,'Quick picker must use Home content instead of builder placeholders'
  with Image.open(OUT/'switch-picker.bmp') as shot:
   native=shot.convert('L').resize((480,800),Image.Resampling.NEAREST)
   card_w,card_h=map(int,re.search(r'size=(\d+)x(\d+)',picker).groups())
   left=(480-card_w)//2
   top=next(y for y in range(40,130) if all(native.getpixel((x,y))<128 for x in range(left,left+card_w)))
   assert all(native.getpixel((x,top+1))<128 for x in range(left,left+card_w)),'Center border must be two pixels'
   assert native.getpixel((left+10,top+2))>200,'Border must stop after two pixels'
   assert native.getpixel((5,top))<128 and native.getpixel((475,top))<128,'Side previews need borders too'
   assert native.crop((0,0,120,35)).getextrema()==(255,255),'Background must be plain white with no header'
   assert native.crop((363,84,407,128)).getextrema()[0]<128,'Trash icon must appear inside the card'
  log=run(sd,'edit-add','2500:TAP:0.5,0.5,1800;6000:TAP:0.4,0.935;8500:TAP:0.93,0.045;11000:TAP:0.895,0.935;13500:TAP:0.93,0.045;16000:TAP:0.895,0.935;18500:TAP:0.5,0.27;21000:TAP:0.93,0.045;24000:QUIT',
   [(7800,'customize'),(10300,'return'),(12800,'layouts'),(15300,'cancel'),(20300,'new-builder'),(23300,'added')])
  def differs(a,b):
   with Image.open(OUT/f'{a}.png') as first, Image.open(OUT/f'{b}.png') as second:
    return first.tobytes()!=second.tobytes()
  assert differs('edit-add-customize','edit-add-return'),'Customize must open the builder'
  assert differs('edit-add-layouts','edit-add-cancel'),'Add must open layout selection'
  assert log.count('shown selected=1 active=1 count=3')>=3,'Customize and cancelled Add must preserve selection'
  assert 'shown selected=3 active=3 count=4' in log,'New theme must return selected and active'
  saved=(sd/'.system/home_themes.bin').read_bytes()
  assert saved[1:3]==bytes([4,3]),'Add must persist the new theme and selection'
  log=run(sd,'close','2500:TAP:0.5,0.5,1800;6000:SWIPE:0.7,0.5,0.3,0.5,250;8500:TAP:0.105,0.935;11500:QUIT',[(7800,'picker'),(10800,'home')])
  assert '[SIM] Activity: Home' in log.split('[SIM] Activity: ThemePicker',1)[1],'Circle close must return Home'
  assert (sd/'.system/home_themes.bin').read_bytes()[2]==1,'Close must not apply the browsed theme'
  reading=bytearray(THEMES);reading[2]=0
  log=run(sd,'widget-hold','2500:TAP:0.5,0.3,800;6000:QUIT',[(5000,'popup')],reading)
  assert '[SIM] Activity: ThemePicker' not in log,'Shorter widget hold must keep its existing behavior'
  assert '[THEME-QUICK]' not in log
  log=run(sd,'live-hold','2500:TAP:0.5,0.5,5000;8500:TAP:0.105,0.935;11000:TAP:0.5,0.5,5000;18000:QUIT',
   [(4250,'before-release'),(15250,'reopened-held')])
  entries=list(re.finditer(r'\[(\d+)\] \[SIM\] Activity: ThemePicker',log))
  assert len(entries)==2,'Both five-second holds must open while still pressed'
  assert 2500+HOLD_MS<=int(entries[0][1])<2570+HOLD_MS and 11000+HOLD_MS<=int(entries[1][1])<11070+HOLD_MS,'Open must occur at the hold threshold, not release'
  first=log[entries[0].end():entries[1].start()]
  assert 'first-frame_ms=' in first
  before_first_frame=first.split('shown selected=',1)[0]
  assert before_first_frame.count('preview index=')==1,'First paint must use only the existing Home snapshot'
  assert first.count('preview index=')==3,'Missing neighbors should load after the first paint'
  assert log[entries[1].end():].count('preview index=')==1,'Reopening must reuse both neighbor snapshots'
  assert log.count(f'[HOME-THEME] live hold reached {HOLD_MS} ms')==2
 log=run(sd,'delete','2500:TAP:0.5,0.5,1800;6000:SWIPE:0.7,0.5,0.3,0.5,250;8500:TAP:0.802,0.1325;11000:TAP:0.802,0.1325;13500:TAP:0.802,0.1325;16000:QUIT',
  [(7800,'before'),(10300,'remaining'),(12800,'last')])
 with Image.open(OUT/'delete-before.bmp') as shot:
  native=shot.convert('L').resize((480,800),Image.Resampling.NEAREST)
  assert native.crop((363,84,407,128)).getextrema()[0]<128,'Trash must be visible inside the card'
  assert native.crop((416,0,480,64)).getextrema()==(255,255),'Trash must not remain outside the card'
 assert 'shown selected=1 active=1 count=2' in log,'Deleting a browsed theme must retain the active theme'
 assert 'shown selected=0 active=0 count=1' in log,'Deleting the active theme must select a remaining theme'
 saved=(sd/'.system/home_themes.bin').read_bytes()
 assert saved[1:3]==bytes([1,0]),'Deleted themes must be persisted; the final theme must remain'
 assert b'Books' not in saved and b'Everyday' not in saved,'Trash must delete the displayed theme'
 with Image.open(OUT/'delete-last.bmp') as shot:
  native=shot.convert('L').resize((480,800),Image.Resampling.NEAREST)
  assert native.crop((363,84,407,128)).getextrema()==(255,255),'Trash must hide when only one theme remains'
 log=run(sd,'delete-reloaded','2500:TAP:0.5,0.5,1800;6000:QUIT',[(5200,'picker')],saved)
 assert 'shown selected=0 active=0 count=1' in log,'Deleted themes must stay deleted after restart'
 print('Quick theme deletion: card placement, active/inactive deletion, last-theme protection and restart persistence passed; screenshots:',OUT)
 if '--delete-only' not in sys.argv:
  print('Home hold, cached previews, apply, Customize, Add/cancel/save and shorter widget hold checks passed')
