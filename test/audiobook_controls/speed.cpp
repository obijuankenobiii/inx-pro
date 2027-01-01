#include <AudioManager.h>
#include <MetalioAudio.h>
#include <PlaybackSpeed.h>
#include <cassert>
#include <cstdio>
#include <vector>
int main() {
  uint8_t speed=PlaybackSpeed::kDefault;
  for (uint8_t expected : {6,7,8,9,10,5}) { speed=PlaybackSpeed::next(speed); assert(speed==expected); }
  assert(PlaybackSpeed::sourceRate(44100,6)==52920);
  assert(PlaybackSpeed::sourceRate(48000,10)==96000);
  PlaybackSpeed::TapControl taps;
  assert(taps.tap(0,5)==6);
  assert(taps.tap(200,6)==5); // Double tap resets to 1x.
  assert(taps.tap(600,5)==6);
  assert(taps.tap(1000,6)==7); // Separate taps keep 0.2x increments.
  assert(taps.tap(1100,7)==5);
  PlaybackSpeed::TapControl wrap;
  assert(wrap.tap(UINT32_MAX-100,8)==9);
  assert(wrap.tap(50,9)==5); // millis() rollover doesn't break reset.
  assert(PlaybackSpeed::sourceRate(44100,255)==88200);
  AudioManager speaker;
  assert(speaker.begin());
  // A tenth of a second of stereo PCM. Exercise the production SDK resampler,
  // including its I2S writes, at every selectable speed (no rate mocks).
  std::vector<int16_t> samples(4410*2);
  for (unsigned i=0;i<4410;++i) { samples[2*i]=1000; samples[2*i+1]=-1000; }
  for (uint8_t fifths=5;fifths<=10;++fifths) {
    speaker.stop(); writtenSlots.clear();
    const auto rate=PlaybackSpeed::sourceRate(44100,fifths);
    assert(speaker.writePcm(samples.data(),samples.size(),2,rate,1000));
    const size_t expected=uint64_t(4410)*freeink::metalio::AUDIO_RATE/rate;
    assert(writtenSlots.size()/2==expected+128); // initial silent DMA priming
    assert(writtenSlots[256]>0 && writtenSlots[257]<0); // preserve stereo polarity
    std::printf("%u.%ux: %zu output frames (expected %zu)\n",fifths/5,(fifths%5)*2,writtenSlots.size()/2-128,expected);
  }
  // Changing speed during a stream uses the new rate without another silence
  // block or tearing down its I2S channel.
  writtenSlots.clear();
  assert(speaker.writePcm(samples.data(),samples.size(),2,44100,1000));
  const auto first=writtenSlots.size();
  assert(speaker.writePcm(samples.data(),samples.size(),2,88200,1000));
  assert((writtenSlots.size()-first)/2==800);
  speaker.powerDown();
  puts("Playback-speed cycle, live rate changes and actual PCM duration passed");
}
