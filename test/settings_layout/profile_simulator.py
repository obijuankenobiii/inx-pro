from pathlib import Path
import os,subprocess,tempfile,sys,re,statistics
root=Path(__file__).resolve().parents[2];out=Path(sys.argv[1] if len(sys.argv)>1 else '/tmp/inx-preset-profile-after');out.mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(prefix='preset-profile-') as tmp:
 env={k:v for k,v in os.environ.items() if not k.startswith('CROSSPOINT_SIM_')}
 env.update(CROSSPOINT_SIM_SD=tmp,CROSSPOINT_SIM_PROFILE_PRESET='1',CROSSPOINT_SIM_INPUT_SCRIPT='1000:SWIPE:0.01,0.5,0.65,0.5,250;2000:TAP:0.2,0.374;3200:TAP:0.83,0.14;4500:TAP:0.30,0.40;5600:TAP:0.50,0.50;7200:TAP:0.375,0.46;9000:TAP:0.8,0.555;16000:QUIT')
 with (out/'run.log').open('w') as f:subprocess.run([str(root/'.pio/build/simulator/program')],cwd=root,env=env,stdout=f,stderr=subprocess.STDOUT,check=True,timeout=30)
 logs=(out/'run.log').read_text();samples=[tuple(map(int,m)) for m in re.findall(r'\[PRESET\]\[PROFILE\] t=(\d+) target=(-?\d+) draw_us=(\d+) preview_us=(\d+) display_us=(\d+)',logs)]
 idle=[s for s in samples if s[0]>10000 and s[1]==4]
 assert any(s[1]==4 for s in samples),'Numpad was not opened'
 assert len(idle)==0,f'Idle numpad still redrew {len(idle)} times'
 print('idle refreshes 10–16 seconds:',len(idle))
 navigation=[s for s in samples if 7000<s[0]<10000]
 print('navigation preview rebuild time us:',[s[3] for s in navigation])
 if idle: print('median draw/preview/display us:',[int(statistics.median(s[i] for s in idle)) for i in (2,3,4)])
 print(out)
