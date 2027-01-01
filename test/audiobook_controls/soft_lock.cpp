#include <AudioSoftLock.h>
#include <cassert>
#include <cstdio>
int main() {
  using E = AudioSoftLock::Event;
  AudioSoftLock s;
  assert(s.update(true,true,false,100,0,true)==E::None);
  assert(s.update(false,false,true,180,80,true)==E::ShortAction && !s.locked());
  assert(s.update(true,true,false,500,0,true)==E::None);
  assert(s.update(true,false,false,899,0,true)==E::None);
  assert(s.update(true,false,false,900,0,true)==E::Lock && s.locked());
  assert(s.update(true,false,false,1000,0,true)==E::None);
  assert(s.update(false,false,true,1100,600,true)==E::None && s.locked());
  assert(s.update(true,true,false,2000,0,true)==E::None);
  assert(s.update(false,false,true,2080,80,true)==E::Unlock && !s.locked());
  // With no mapped short action, a short power click directly locks.
  assert(s.update(false,true,true,3000,80,false)==E::Lock);
  assert(s.update(true,true,false,4000,0,false)==E::None);
  assert(s.update(true,false,false,4500,0,false)==E::None && s.locked());
  assert(s.update(false,false,true,4600,600,false)==E::Unlock);
  // Buffered hardware may deliver both edges together after a display refresh.
  assert(s.update(false,true,true,5000,600,true)==E::Lock);
  assert(s.update(false,true,true,6000,80,true)==E::Unlock);
  AudioSoftLock rollover;
  assert(rollover.update(true,true,false,UINT32_MAX-200,0,true)==E::None);
  assert(rollover.update(true,false,false,250,0,true)==E::Lock);
  assert(rollover.update(false,false,true,300,500,true)==E::None && rollover.locked());
  AudioSoftLock background;
  background.forceLock(true);
  assert(background.update(false,false,true,9000,600,true)==E::None && background.locked());
  assert(background.update(false,true,true,10000,80,true)==E::Unlock);
  puts("Soft-lock short action, long hold, release suppression, unlock, buffered edges and clock rollover passed");
}
