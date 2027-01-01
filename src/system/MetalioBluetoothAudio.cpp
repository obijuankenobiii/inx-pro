#include "MetalioBluetoothAudio.h"
#if defined(FREEINK_DEVICE_METALIO_EINK4_PLUS) && FREEINK_DEVICE_METALIO_EINK4_PLUS
#include "MetalioBluetoothAudioProtocol.h"
#include "TaskWatchdogCompat.h"
#include <MetalioAudio.h>
#include <Preferences.h>
#include <driver/uart.h>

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
Device pendingDevice{};

bool persist() {
  Preferences prefs;
  if (!prefs.begin("inx-bt-audio", false)) return false;
  const bool enabledSaved = prefs.putBool("enabled", active) == sizeof(bool);
  const size_t bytes = peerCount * sizeof(Device);
  const bool devicesSaved = prefs.putBytes("devices", peers, bytes) == bytes;
  prefs.end();
  return enabledSaved && devicesSaved;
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
void begin() {
  if (loaded) return;
  loaded = true;
  Preferences prefs;
  if (prefs.begin("inx-bt-audio", true)) {
    active = prefs.getBool("enabled", false);
    const size_t bytes = prefs.getBytesLength("devices");
    if (bytes <= sizeof(peers) && bytes % sizeof(Device) == 0) {
      Device stored[Protocol::capacity]{};
      prefs.getBytes("devices", stored, bytes);
      for (unsigned i = 0; i < bytes / sizeof(Device); ++i) {
        stored[i].address[12] = 0;
        stored[i].name[63] = 0;
        if (Protocol::validAddress(stored[i].address)) peers[peerCount++] = stored[i];
      }
    }
    prefs.end();
  }
  if (active) startMode(true);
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
    if (i < Protocol::capacity) {
      if (i == peerCount) ++peerCount;
      peers[i] = protocol.target;
      if (!persist()) { protocol.status = "Connected; saving failed"; ++protocol.revision; }
    }
  }
  if (protocol.ready && protocol.external && protocol.work == Protocol::Work::Idle) {
    if (pendingScan) {
      pendingScan = false;
      protocol.scan(millis());
    } else if (pendingDevice.address[0]) {
      const auto device = pendingDevice;
      pendingDevice = {};
      protocol.connect(device, millis());
    } else if (playbackActive && !protocol.connected[0]) {
      INX_SERIAL.printf("[BT_AUDIO][ROUTE] speaker: no connected audio device\n");
      startMode(false);
    }
  }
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
  persist();
  pendingScan = false;
  pendingDevice = {};
  startMode(value);
}
bool scan() {
  if (!active || protocol.work != Protocol::Work::Idle) return false;
  if (protocol.external && protocol.ready) return protocol.scan(millis());
  pendingScan = true;
  startMode(true);
  return started;
}
bool connect(const Device& device) {
  if (peerCount == Protocol::capacity) {
    bool saved = false;
    for (const auto& peer : peers) if (std::strcmp(peer.address, device.address) == 0) saved = true;
    if (!saved) { protocol.status = "Saved list full; remove a device"; ++protocol.revision; return false; }
  }
  if (!active || !Protocol::validAddress(device.address) || protocol.work != Protocol::Work::Idle) return false;
  if (protocol.external && protocol.ready) return protocol.connect(device, millis());
  pendingDevice = device;
  startMode(true);
  return started;
}
bool forget(const char* address) {
  if (!address || std::strcmp(address, protocol.connected) == 0) return false;
  for (unsigned i = 0; i < peerCount; ++i) {
    if (std::strcmp(peers[i].address, address)) continue;
    for (unsigned j = i + 1; j < peerCount; ++j) peers[j - 1] = peers[j];
    --peerCount;
    persist();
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
