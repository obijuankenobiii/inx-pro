#pragma once

#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
#include <cstdint>

namespace bluetooth_audio {
struct Device {
  char address[13] = {};
  char name[64] = {};
};
void begin();
void poll();
// Call on the UI/control task before acquiring the audiobook's I2S owner.
bool preparePlaybackOutput();
void finishPlayback();
// Lock-free playback-task gate: pause decoding while the module changes mode.
bool playbackOutputReady();
bool enabled();
void setEnabled(bool enabled);
bool scan();
bool connect(const Device& device);
bool forget(const char* address);
const char* status();
const char* connectedAddress();
bool busy();
unsigned revision();
unsigned foundCount();
unsigned savedCount();
const Device& found(unsigned index);
const Device& saved(unsigned index);
}
#endif
