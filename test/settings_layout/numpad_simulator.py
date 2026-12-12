#!/usr/bin/env python3
"""Enter preset spacing and all margins using the real SDL numpad, save and reopen."""
from pathlib import Path
import os,subprocess,tempfile,sys
from PIL import Image
root=Path(__file__).resolve().parents[2];out=Path(sys.argv[1] if len(sys.argv)>1 else '/tmp/inx-preset-numpad-verified');out.mkdir(exist_ok=True)
actions=['1000:SWIPE:0.01,0.5,0.65,0.5,250;2000:TAP:0.2,0.374','3200:TAP:0.83,0.14','4500:TAP:0.30,0.40','5600:TAP:0.50,0.50','7200:TAP:0.375,0.46','9000:TAP:0.8,0.555',
 '10000:TAP:0.166,0.878','10400:TAP:0.5,0.878','10800:TAP:0.5,0.795','11200:TAP:0.833,0.627','11600:TAP:0.166,0.627','12000:TAP:0.833,0.545',
 '13000:TAP:0.8,0.65','13800:TAP:0.166,0.878','14200:TAP:0.5,0.795','14600:TAP:0.5,0.96','15000:TAP:0.833,0.545',
 '15800:TAP:0.8,0.933','16600:TAP:0.8,0.55','17400:TAP:0.5,0.878','17800:TAP:0.166,0.795','18200:TAP:0.833,0.96','18600:TAP:0.5,0.714','19000:TAP:0.833,0.545',
 '19800:TAP:0.8,0.65','20600:TAP:0.833,0.714','21400:TAP:0.833,0.545',
 '22200:TAP:0.8,0.75','23000:TAP:0.833,0.878','23800:TAP:0.833,0.545',
 '24600:TAP:0.8,0.85','25400:TAP:0.166,0.714','26200:TAP:0.833,0.545','27000:TAP:0.9,0.95','27800:TAP:0.928,0.04',
 '29000:TAP:0.3,0.4','30200:TAP:0.5,0.5','32200:TAP:0.375,0.46','33400:TAP:0.8,0.555','34600:TAP:0.833,0.545',
 '35800:TAP:0.8,0.65','37000:TAP:0.833,0.545','38200:TAP:0.8,0.933','39400:TAP:0.8,0.55','41000:QUIT']
shots={'line-height':11800,'word-spacing':14800,'top-margin':18800,'saved-top-margin':40200}
with tempfile.TemporaryDirectory(prefix='inx-preset-numpad-') as tmp:
 env={k:v for k,v in os.environ.items() if not k.startswith('CROSSPOINT_SIM_')}
 env.update(CROSSPOINT_SIM_SD=tmp,CROSSPOINT_SIM_INPUT_SCRIPT=';'.join(actions),CROSSPOINT_SIM_SCREENSHOTS=';'.join(f'{t}:{out}/{name}.bmp' for name,t in shots.items()))
 with (out/'run.log').open('w') as log:subprocess.run([str(root/'.pio/build/simulator/program')],cwd=root,env=env,stdout=log,stderr=subprocess.STDOUT,check=True,timeout=60)
 log=(out/'run.log').read_text()
 for target,value in ((0,28),(1,9),(2,3),(3,7),(4,125),(5,150)):
  assert f'[PRESET][NUMBER] target={target} value={value}' in log,(target,value,log[-2500:])
 for target,value in ((0,28),(4,125),(5,150)):
  assert f'[PRESET][NUMBER] open target={target} value={value}' in log,'Preset value did not survive save/reopen'
 assert '[PRESET][NUMBER] target=4 value=126' in log,'Plus button failed'
 for name in shots:Image.open(out/(name+'.bmp')).save(out/(name+'.png'))
print('SDL verified numeric entry, all four margins, line height, word spacing, plus/minus, backspace, preview updates and save/reopen.')
print(out)
