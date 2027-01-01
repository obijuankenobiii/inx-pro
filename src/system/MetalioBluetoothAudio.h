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

bool preparePlaybackOutput();
bool setPlaybackOutput(bool bluetooth);
bool bluetoothOutput();
void finishPlayback();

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
