#pragma once

#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
#include <cstdint>

namespace bluetooth_audio {
struct Device {
  char address[13] = {};
  char name[64] = {};
};
/** Read old NVS settings on the existing startup stack, before creating loopTask. */
void loadLegacyPreferencesAtBoot();
void begin();
void poll();
void setDevicePageActive(bool active);

bool preparePlaybackOutput();
bool setPlaybackOutput(bool bluetooth);
bool bluetoothOutput();
void finishPlayback();

bool playbackOutputReady();
bool enabled();
void setEnabled(bool enabled);
bool scan();
bool canScan();
bool connect(const Device& device);
bool forget(const char* address);
bool isSaved(const char* address);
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
