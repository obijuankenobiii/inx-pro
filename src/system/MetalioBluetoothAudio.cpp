#include "MetalioBluetoothAudio.h"
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
#include "MetalioBluetoothAudioProtocol.h"
#include "TaskWatchdogCompat.h"
#include <MetalioAudio.h>
#include <Preferences.h>
#include <SDCardManager.h>
#include <driver/uart.h>
#include "util/SdIoMutex.h"

namespace bluetooth_audio {
namespace {
Protocol protocol([](const char* command) {
  const int sent = uart_write_bytes(UART_NUM_1, command, std::strlen(command));
  INX_SERIAL.printf("[BT_AUDIO][TX] %s", command);
  return sent == static_cast<int>(std::strlen(command));
});
Device peers[Protocol::capacity]{};
unsigned peerCount = 0, persistedRevision = 0;
bool loaded = false, active = false, started = false, playbackActive = false;
std::atomic<bool> playbackReady{false};
bool pendingScan = false;
bool devicePageActive = false;
bool saveConnection = true;
Device pendingDevice{};
bool legacyLoaded = false, legacyAvailable = false;
constexpr char kSettingsPath[] = "/.system/bluetooth-audio.bin";
constexpr char kSettingsTemporaryPath[] = "/.system/bluetooth-audio.bin.tmp";
constexpr char kSettingsBackupPath[] = "/.system/bluetooth-audio.bin.bak";

bool persist() {
  SdIoMutex::Lock lock;
  if (!SdMan.exists("/.system") && !SdMan.mkdir("/.system")) return false;
  if (!SdMan.recoverWrittenFile(kSettingsPath)) return false;
  SdMan.remove(kSettingsTemporaryPath);
  FsFile file;
  if (!SdMan.openFileForWrite("BT-AUDIO", kSettingsTemporaryPath, file)) return false;
  const uint8_t header[] = {'B', 'T', 'A', 1, static_cast<uint8_t>(active), static_cast<uint8_t>(peerCount)};
  bool ok = file.write(header, sizeof(header)) == sizeof(header);
  for (unsigned i = 0; ok && i < peerCount; ++i) {
    ok = file.write(peers[i].address, sizeof(peers[i].address)) == sizeof(peers[i].address) &&
         file.write(peers[i].name, sizeof(peers[i].name)) == sizeof(peers[i].name);
  }
  if (ok) ok = file.sync();
  const bool closed = file.close();
  ok = ok && closed;
  if (ok) ok = SdIoMutex::publishFile(kSettingsTemporaryPath, kSettingsPath);
  if (!ok) SdMan.remove(kSettingsTemporaryPath);
  return ok;
}

bool loadSavedSettings() {
  SdIoMutex::Lock lock;
  if (!SdMan.recoverWrittenFile(kSettingsPath)) return false;
  FsFile file;
  if (!SdMan.openFileForRead("BT-AUDIO", kSettingsPath, file)) return false;
  uint8_t header[6]{};
  bool ok = file.read(header, sizeof(header)) == sizeof(header) &&
            header[0] == 'B' && header[1] == 'T' && header[2] == 'A' && header[3] == 1 &&
            header[4] <= 1 && header[5] <= Protocol::capacity &&
            file.size() == sizeof(header) + header[5] * (sizeof(Device::address) + sizeof(Device::name));
  Device stored[Protocol::capacity]{};
  for (unsigned i = 0; ok && i < header[5]; ++i) {
    ok = file.read(stored[i].address, sizeof(stored[i].address)) == sizeof(stored[i].address) &&
         file.read(stored[i].name, sizeof(stored[i].name)) == sizeof(stored[i].name);
  }
  const bool closed = file.close();
  if (!ok || !closed) return false;
  active = header[4] != 0;
  peerCount = 0;
  for (unsigned i = 0; i < header[5]; ++i) {
    stored[i].address[12] = 0;
    stored[i].name[63] = 0;
    if (Protocol::validAddress(stored[i].address)) peers[peerCount++] = stored[i];
  }
  return true;
}
void startMode(bool external) {
  auto& bus = freeink::metalio::audioBus();
  if (!freeink::metalio::boardAudioReady()) {
    protocol.status = "Audio hardware unavailable";
    ++protocol.revision;
    return;
  }
  if (!bus.uartControlled) {
    if (bus.tx) {
      protocol.status = "Stop audio playback first";
      ++protocol.revision;
      return;
    }


    bus.uart.end();
    uart_config_t config{};
    config.baud_rate = 115200;
    config.data_bits = UART_DATA_8_BITS;
    config.parity = UART_PARITY_DISABLE;
    config.stop_bits = UART_STOP_BITS_1;
    config.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    config.rx_flow_ctrl_thresh = 0;
    config.rx_glitch_filt_thresh = 0;
    config.source_clk = UART_SCLK_DEFAULT;
    config.flags.allow_pd = 0;
    esp_err_t err = uart_driver_install(UART_NUM_1, 4096, 1024, 0, nullptr, 0);
    const bool installed = err == ESP_OK;
    if (installed) err = uart_param_config(UART_NUM_1, &config);
    if (err == ESP_OK) err = uart_set_pin(UART_NUM_1, freeink::metalio::AUDIO_UART_TX,
                                        freeink::metalio::AUDIO_UART_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    INX_SERIAL.printf("[BT_AUDIO] UART1 TX=39 RX=38 init=%d\n", static_cast<int>(err));
    if (err != ESP_OK) {
      if (installed) uart_driver_delete(UART_NUM_1);
      protocol.status = "Audio UART initialization failed";
      ++protocol.revision;
      return;
    }
    bus.uartControlled = true;
  }
  uart_flush_input(UART_NUM_1);
  bus.modeReady.store(false);
  playbackReady.store(false);
  if (external) bus.externalOutput.store(true);
  freeink::metalio::boardRefreshAmplifier();
  if (!started) protocol.boot(external, millis());
  else protocol.mode(external, millis());
  started = true;
}
}
void loadLegacyPreferencesAtBoot() {
  if (legacyLoaded) return;
  legacyLoaded = true;
  Preferences prefs;
  if (prefs.begin("inx-bt-audio", true)) {
    legacyAvailable = true;
    active = prefs.getBool("enabled", false);
    const size_t bytes = prefs.getBytesLength("devices");
    if (bytes <= sizeof(peers) && bytes % sizeof(Device) == 0) {
      if (prefs.getBytes("devices", peers, bytes) == bytes) {
        for (unsigned i = 0; i < bytes / sizeof(Device); ++i) {
          peers[i].address[12] = 0;
          peers[i].name[63] = 0;
          if (Protocol::validAddress(peers[i].address)) peers[peerCount++] = peers[i];
        }
      }
    }
    prefs.end();
  }
}
void begin() {
  if (loaded) return;
  loaded = true;
  const bool restored = loadSavedSettings();
  bool saved = true;
  if (!restored && legacyAvailable) {
    SdIoMutex::Lock lock;
    // An unreadable/newer file must not be overwritten by an old NVS copy.
    if (!SdMan.exists(kSettingsPath) && !SdMan.exists(kSettingsBackupPath)) saved = persist();
  }
  if (active) startMode(true);
  if (!saved) { protocol.status = "Audio settings could not be saved"; ++protocol.revision; }
}
void poll() {
  if (!started) return;
  auto& bus = freeink::metalio::audioBus();

  char bytes[1024];
  const int received = uart_read_bytes(UART_NUM_1, bytes, sizeof(bytes), 0);
  if (received > 0) {
    INX_SERIAL.printf("[BT_AUDIO][RX] %.*s\n", received, bytes);
    for (int i = 0; i < received; ++i) protocol.byte(bytes[i]);
  }
  protocol.tick(millis());
  const bool previousReady = bus.modeReady.exchange(protocol.ready);
  bool previousExternal = bus.externalOutput.load();
  if (protocol.ready) previousExternal = bus.externalOutput.exchange(protocol.external);
  if (previousReady != protocol.ready || (protocol.ready && previousExternal != protocol.external))
    freeink::metalio::boardRefreshAmplifier();
  playbackReady.store(protocol.ready && protocol.work == Protocol::Work::Idle);
  if (persistedRevision != protocol.connectionRevision) {
    persistedRevision = protocol.connectionRevision;
    unsigned i = 0;
    while (i < peerCount && std::strcmp(peers[i].address, protocol.target.address)) ++i;
    if (saveConnection && i < Protocol::capacity) {
      if (i == peerCount) ++peerCount;
      peers[i] = protocol.target;
      if (!persist()) { protocol.status = "Connected; saving failed"; ++protocol.revision; }
    }
  }
  if (!protocol.ready && protocol.work == Protocol::Work::Idle) {
    pendingScan = false;
    pendingDevice = {};
  }
  if (protocol.ready && protocol.work == Protocol::Work::Idle) {
    if (devicePageActive && !protocol.external) {
      startMode(true);
    } else if (pendingScan) {
      if (!protocol.external) startMode(true);
      else {
        pendingScan = false;
        protocol.scan(millis());
      }
    } else if (pendingDevice.address[0]) {
      if (!protocol.external) startMode(true);
      else {
        const auto device = pendingDevice;
        pendingDevice = {};
        protocol.connect(device, millis());
      }
    } else if (!devicePageActive && protocol.external && playbackActive && !protocol.connected[0]) {
      INX_SERIAL.printf("[BT_AUDIO][ROUTE] speaker: no connected audio device\n");
      startMode(false);
    }
  }
}
void setDevicePageActive(bool value) {
  if (devicePageActive == value) return;
  devicePageActive = value;
  if (!value) return;
  begin();
  if (!active) setEnabled(true);
  else if (!started || (protocol.work == Protocol::Work::Idle && (!protocol.ready || !protocol.external)))
    startMode(true);
}
bool preparePlaybackOutput() {
  begin();
  poll();
  playbackActive = false;
  pendingScan = false;
  pendingDevice = {};

  if (active && protocol.ready && protocol.external && protocol.connected[0] &&
      protocol.work == Protocol::Work::Idle) {
    playbackActive = true;
    playbackReady.store(true);
    INX_SERIAL.printf("[BT_AUDIO][ROUTE] bluetooth: %s\n", protocol.connected);
    return true;
  }
  if (!started || !protocol.ready || protocol.external || protocol.work != Protocol::Work::Idle) startMode(false);
  const uint32_t startedAt = millis();
  while (started && protocol.work != Protocol::Work::Idle && uint32_t(millis() - startedAt) < 12000u) {
    poll();
    inxTaskWdtReset();
    delay(10);
  }
  const bool ready = protocol.ready && !protocol.external && protocol.work == Protocol::Work::Idle;
  playbackActive = ready;
  playbackReady.store(ready);
  if (ready) INX_SERIAL.printf("[BT_AUDIO][ROUTE] speaker: no connected audio device\n");
  return ready;
}
bool setPlaybackOutput(const bool bluetooth) {
  begin();
  if (bluetooth && (!active || !protocol.connected[0])) return false;
  if (!started || !protocol.ready || protocol.external != bluetooth) startMode(bluetooth);
  const uint32_t startedAt = millis();
  while (started && (protocol.work != Protocol::Work::Idle || !protocol.ready || protocol.external != bluetooth) &&
         uint32_t(millis() - startedAt) < 12000u) {
    poll();
    inxTaskWdtReset();
    delay(10);
  }
  const bool ready = protocol.ready && protocol.work == Protocol::Work::Idle && protocol.external == bluetooth &&
                     (!bluetooth || protocol.connected[0]);
  playbackReady.store(ready);
  if (ready) INX_SERIAL.printf("[BT_AUDIO][ROUTE] %s\n", bluetooth ? "bluetooth" : "speaker");
  return ready;
}
bool bluetoothOutput() { return started && protocol.ready && protocol.external && protocol.connected[0]; }
void finishPlayback() { playbackActive = false; playbackReady.store(false); }
bool playbackOutputReady() { return playbackReady.load(); }
bool enabled() { begin(); return active; }
void setEnabled(bool value) {
  begin();
  active = value;
  const bool saved = persist();
  pendingScan = false;
  pendingDevice = {};
  startMode(value);
  if (!saved) { protocol.status = "Audio settings could not be saved"; ++protocol.revision; }
}
bool canScan() {
  return !pendingScan && !pendingDevice.address[0] &&
         protocol.work != Protocol::Work::Scan && protocol.work != Protocol::Work::Connect;
}
bool scan() {
  begin();
  if (!canScan()) return false;
  if (!active) setEnabled(true);
  if (protocol.external && protocol.ready) return protocol.scan(millis());
  pendingScan = true;
  if (protocol.work == Protocol::Work::Idle) startMode(true);
  if (!started || (!protocol.ready && protocol.work == Protocol::Work::Idle)) {
    pendingScan = false;
    return false;
  }
  return true;
}
bool connect(const Device& device) {
  begin();
  if (peerCount == Protocol::capacity) {
    bool saved = false;
    for (const auto& peer : peers) if (std::strcmp(peer.address, device.address) == 0) saved = true;
    if (!saved) { protocol.status = "Saved list full; remove a device"; ++protocol.revision; return false; }
  }
  if (!Protocol::validAddress(device.address) || !canScan()) return false;
  if (!active) setEnabled(true);
  saveConnection = true;
  if (protocol.external && protocol.ready) return protocol.connect(device, millis());
  pendingDevice = device;
  if (protocol.work == Protocol::Work::Idle) startMode(true);
  if (!started || (!protocol.ready && protocol.work == Protocol::Work::Idle)) {
    pendingDevice = {};
    return false;
  }
  return true;
}
bool isSaved(const char* address) {
  begin();
  if (!address) return false;
  for (unsigned i = 0; i < peerCount; ++i)
    if (std::strcmp(peers[i].address, address) == 0) return true;
  return false;
}
bool forget(const char* address) {
  begin();
  if (!address) return false;
  for (unsigned i = 0; i < peerCount; ++i) {
    if (std::strcmp(peers[i].address, address)) continue;
    const Device removed = peers[i];
    for (unsigned j = i + 1; j < peerCount; ++j) peers[j - 1] = peers[j];
    --peerCount;
    if (!persist()) {
      for (unsigned j = peerCount; j > i; --j) peers[j] = peers[j - 1];
      peers[i] = removed;
      ++peerCount;
      protocol.status = "Device removal could not be saved";
      ++protocol.revision;
      return false;
    }
    if (std::strcmp(pendingDevice.address, removed.address) == 0) pendingDevice = {};
    if (std::strcmp(protocol.target.address, removed.address) == 0) saveConnection = false;
    ++protocol.revision;
    return true;
  }
  return false;
}
const char* status() { return active && protocol.ready && !protocol.external ? "Speaker" : protocol.status; }
const char* connectedAddress() { return protocol.connected; }
bool busy() { return protocol.work != Protocol::Work::Idle; }
unsigned revision() { return protocol.revision; }
unsigned foundCount() { return protocol.count; }
unsigned savedCount() { begin(); return peerCount; }
const Device& found(unsigned i) { return protocol.devices[i < protocol.count ? i : 0]; }
const Device& saved(unsigned i) { return peers[i < peerCount ? i : 0]; }
}
#endif
