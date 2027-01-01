#!/usr/bin/env python3
"""Run the production main-loop idle blocks through a paused audio unlock."""
from pathlib import Path
import subprocess,tempfile
root=Path(__file__).resolve().parents[2]
source=(root/'src/main.cpp').read_text();loop=source[source.index('void loop() {'):]
def block(start):
 begin=loop.index(start);brace=loop.index('{',begin);depth=1;end=brace+1
 while depth:
  depth+=(loop[end]=='{')-(loop[end]=='}');end+=1
 return loop[begin:end]
modal=block('if (backgroundAudio.handleInput())')
idle=loop[loop.index('  const bool inputActivity ='):loop.index('  const bool readerPowerAction =')]
# Compile the actual timer declaration at its real place before modal dispatch.
start=loop.index('  static unsigned long lastActivityTime = millis();')
assert start < loop.index('if (backgroundAudio.handleInput())'), 'Idle clock is inaccessible to audio unlock path'
code=r'''
#include <cassert>
#include <cstdio>
unsigned long now=0;unsigned sleeps=0;
unsigned long millis(){return now;}void delay(unsigned){}void enterDeepSleep(){++sleeps;}
struct Audio {bool modal=false,playing=false;bool handleInput(){return modal;}bool keepsAwake(){return playing;}} backgroundAudio;
struct GPIO {bool wasAnyPressed(){return false;}bool wasAnyReleased(){return false;}bool wasTouchActivity(){return false;}} gpio;
struct Activity {bool preventAutoSleep(){return false;}};Activity* currentActivity=nullptr;
struct SystemSetting {enum{SLEEP_NEVER=5};};
struct Setting {unsigned sleepTimeout=0;unsigned long getSleepTimeoutMs(){return 1000;}} SETTINGS;
constexpr bool bleActivity=false;
void iteration(){
 static unsigned long lastActivityTime=millis();
'''+modal+'\n'+idle+r'''
}
int main(){
 iteration();assert(sleeps==0);
 backgroundAudio.modal=true;now=100;iteration();
 // Remain paused/locked much longer than the normal idle timeout.
 now=50000;iteration();assert(sleeps==0);
 // Unlock is consumed by the audio path; following frames have no fresh edges.
 now=50010;iteration();backgroundAudio.modal=false;
 now=50020;iteration();assert(sleeps==0);
 now=51009;iteration();assert(sleeps==0);
 now=51010;iteration();assert(sleeps==1); // Idle sleep still works after a complete fresh interval.
 backgroundAudio.playing=true;now=90000;iteration();assert(sleeps==1);
 backgroundAudio.playing=false;now=90001;iteration();assert(sleeps==1);
 puts("Production idle routing: paused lock past timeout unlocks without re-lock; normal idle sleep and playing-audio suppression still work.");
}
'''
with tempfile.TemporaryDirectory(prefix='inx-unlock-idle-') as tmp:
 cpp=Path(tmp)/'idle.cpp';cpp.write_text(code);binary=Path(tmp)/'idle'
 subprocess.run(['c++','-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(cpp),'-o',str(binary)],check=True)
 subprocess.run([str(binary)],check=True)
