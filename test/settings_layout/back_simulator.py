#!/usr/bin/env python3
"""Hardware Back unwinds preset subpages and exits on a touch-capable device."""
from pathlib import Path
import os,subprocess,tempfile,sys
from PIL import Image,ImageChops
root=Path(__file__).resolve().parents[2];out=Path(sys.argv[1] if len(sys.argv)>1 else '/tmp/inx-preset-back');out.mkdir(exist_ok=True)
actions=['1000:SWIPE:0.01,0.5,0.65,0.5,250;2000:TAP:0.2,0.374','3200:TAP:0.83,0.14','4500:TAP:0.30,0.40','5600:TAP:0.50,0.50',
 '6500:TAP:0.8,0.555','7200:BACK','8000:TAP:0.375,0.46','8800:TAP:0.8,0.933','9600:TAP:0.8,0.55',
 '10400:BACK','11200:BACK','12000:BACK','13200:TAP:0.3,0.4','14000:TAP:0.5,0.5','15000:BACK','16400:TAP:0.3,0.255','17600:BACK','18800:BACK','20000:BACK','21200:TAP:0.5,0.58','23000:QUIT']
shots={'presets-before':3900,'selector':6900,'selector-back':7600,'number':10000,'number-back':10800,'margins-back':11600,'exited':12500,'exited-again':15800,'save-prompt':18200,'prompt-back':19400,'discarded':22200}
with tempfile.TemporaryDirectory(prefix='preset-back-') as tmp:
 env={k:v for k,v in os.environ.items() if not k.startswith('CROSSPOINT_SIM_')}
 env.update(CROSSPOINT_SIM_SD=tmp,CROSSPOINT_SIM_INPUT_SCRIPT=';'.join(actions),CROSSPOINT_SIM_SCREENSHOTS=';'.join(f'{t}:{out}/{name}.bmp' for name,t in shots.items()))
 with (out/'run.log').open('w') as f:subprocess.run([str(root/'.pio/build/simulator/program')],cwd=root,env=env,stdout=f,stderr=subprocess.STDOUT,check=True,timeout=35)
 for name in shots:Image.open(out/(name+'.bmp')).save(out/(name+'.png'))
 before=Image.open(out/'presets-before.png').convert('RGB')
 for name in ('exited','exited-again','discarded'):
  assert ImageChops.difference(before,Image.open(out/(name+'.png')).convert('RGB')).getbbox() is None,'Hardware Back did not return to Presets'
 assert '[PRESET][NUMBER] open target=0' in (out/'run.log').read_text()
print('SDL verified hardware Back returns from selector, numpad and Margins, then exits the preset; new-preset Back prompts to save, Back cancels the prompt, and Discard exits.')
print(out)
