#include "system/MetalioBluetoothAudio.h"
#include <MetalioAudio.h>
#include <Preferences.h>
#include <driver/uart.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
namespace audio = bluetooth_audio;
static void receive(const char* text) { uartInput += text; audio::poll(); }
static void bootReady() {
  fakeNow += 700; audio::poll();
  assert(uartCommands.substr(uartCommands.size()-11) == "AT+GVER=1\r\n");
  receive("AT+GVER=V1.08\r\n");
  fakeNow += 700; audio::poll();
  receive("SET MODE 1\r\n");
  fakeNow += 700; audio::poll();
  receive("SET MODE 2\r\n");
}
int main(int argc, char** argv) {
  if (argc > 1 && (std::string(argv[1]) == "speaker" || std::string(argv[1]) == "enabled-unconnected")) {
    using namespace freeink::metalio;
    autoAck = true;
    const bool bluetoothEnabled = std::string(argv[1]) == "enabled-unconnected";
    storedEnabled = bluetoothEnabled;
    audio::begin();
    if (bluetoothEnabled) { // settle enabled transmit mode without a peer
      for (unsigned i=0; i<250; ++i) { audio::poll(); fakeNow += 10; }
      assert(audioBus().externalOutput.load());
    }
    assert(audio::preparePlaybackOutput());
    assert(audio::enabled() == bluetoothEnabled); // fallback preserves preference
    assert(audio::playbackOutputReady() && !audioBus().externalOutput.load());
    int speaker = 0;
    assert(acquireAudio(&speaker, false) && startAudio(&speaker, false));
    assert(boardSetAmplifier(true) && ampEnabled);
    // Muting a route transition retains the stream's amp request; only a
    // confirmed local mode restores it. This also exercises repeated changes.
    audioBus().modeReady.store(false); boardRefreshAmplifier(); assert(!ampEnabled);
    audioBus().modeReady.store(true); boardRefreshAmplifier(); assert(ampEnabled);
    audioBus().externalOutput.store(true); boardRefreshAmplifier(); assert(!ampEnabled);
    audioBus().externalOutput.store(false); boardRefreshAmplifier(); assert(ampEnabled);
    boardSetAmplifier(false);
    releaseAudio(&speaker, false); audio::finishPlayback();
    assert(!audio::playbackOutputReady() && !ampEnabled);
    if (bluetoothEnabled) {
      // The user can scan again after fallback: restore TX before inquiry.
      assert(audio::scan());
      for (unsigned i=0; i<100; ++i) { audio::poll(); fakeNow += 10; }
      assert(uartCommands.substr(uartCommands.size()-14) == "AT+INQUIRING\r\n");
      receive("INQUIRING START\r\nINQ COMPLETE\r\n");
    }
    puts("Audiobook speaker fallback with Bluetooth off/unconnected and safe amplifier handoff passed");
    return 0;
  }
  if (argc > 1) {
    storedEnabled = true;
    audio::Device peer{};
    std::snprintf(peer.address, sizeof(peer.address), "123456ABCDEF");
    std::snprintf(peer.name, sizeof(peer.name), "Saved headphones");
    const auto* bytes = reinterpret_cast<const uint8_t*>(&peer);
    storedDevices.assign(bytes, bytes + sizeof(peer));
    if (std::string(argv[1]) == "invalid") storedDevices[0] = 'Z';
    audio::begin();
    assert(audio::enabled() && uartCommands.empty());
    assert(audio::savedCount() == (std::string(argv[1]) == "invalid" ? 0 : 1));
    bootReady();
    if (audio::savedCount()) {
      assert(audio::connect(audio::saved(0)));
      assert(!audio::connectedAddress()[0]);
      receive("CONNECT SUCCESS\r\n");
      assert(std::string(audio::connectedAddress()) == "123456ABCDEF");
    }
    puts("Audio saved-device restore and validated reconnection passed");
    return 0;
  }
  audio::begin();
  assert(!audio::enabled() && uartBegins == 0);
  audio::setEnabled(true);
  assert(audio::enabled() && audio::busy());
  assert(uartCommands.empty());
  assert(!audio::scan());
  bootReady();
  assert(uartCommands == "AT+GVER=1\r\nAT+RX=2\r\nAT+MODE=1\r\nAT+TX=1\r\nAT+MODE=2\r\n");
  assert(audio::scan());
  receive("INQUIRING START\r\nAT+BT:123456ABCDEFHeadphones\r\nINQ COMPLETE\r\n");
  assert(audio::foundCount() == 1);
  assert(audio::connect(audio::found(0)));
  assert(audio::savedCount() == 0 && !audio::connectedAddress()[0]);
  receive("CONNECT SUCCESS\r\n");
  assert(audio::savedCount() == 1 && storedDevices.size() == sizeof(audio::Device));
  assert(std::string(audio::connectedAddress()) == "123456ABCDEF");
  assert(!audio::forget(audio::connectedAddress()));
  // Real SDK I2S lifecycle must neither reset mode 2 nor shut its control UART.
  using namespace freeink::metalio;
  int speaker = 0;
  const auto commands = uartCommands;
  assert(audio::preparePlaybackOutput() && audio::playbackOutputReady());
  assert(uartCommands == commands); // connected peer is preserved, no mode reset
  const auto begins = uartBegins, ends = uartEnds;
  assert(acquireAudio(&speaker, false));
  assert(startAudio(&speaker, false));
  assert(txFake.enabled && rxFake.enabled);
  assert(boardSetAmplifier(true) && !ampEnabled);
  releaseAudio(&speaker, false);
  assert(uartCommands == commands && uartBegins == begins && uartEnds == ends);
  assert(acquireAudio(&speaker, false));
  releaseAudio(&speaker, false);
  assert(uartCommands == commands && uartEnds == ends);
  // Losing the music link during playback pauses the decoder gate, confirms
  // local mode, and restores the existing stream's amplifier request.
  assert(acquireAudio(&speaker, false) && startAudio(&speaker, false));
  assert(boardSetAmplifier(true) && !ampEnabled);
  const int routeAllocations = allocations;
  autoAck = true;
  receive("A2DP DISCONNECTED\r\n");
  assert(!audio::connectedAddress()[0] && !audio::playbackOutputReady());
  assert(!ampEnabled && audio::enabled());
  for (unsigned i=0; i<100; ++i) { fakeNow += 10; audio::poll(); }
  assert(audio::playbackOutputReady() && !audioBus().externalOutput.load() && ampEnabled);
  assert(allocations == routeAllocations && txFake.enabled && rxFake.enabled);
  boardSetAmplifier(false); releaseAudio(&speaker, false);
  autoAck = false;
  audio::finishPlayback();
  audio::setEnabled(false);
  fakeNow += 700; audio::poll(); receive("SET MODE 1\r\n");
  assert(!audio::enabled() && !audio::connectedAddress()[0]);
  assert(boardSetAmplifier(true) && ampEnabled);
  assert(acquireAudio(&speaker, false)); releaseAudio(&speaker, false);
  assert(uartCommands.substr(uartCommands.size() - 20) == "AT+RX=2\r\nAT+MODE=1\r\n");
  assert(audio::forget("123456ABCDEF") && audio::savedCount() == 0 && storedDevices.empty());
  assert(!audio::forget("123456ABCDEF"));
  puts("Audio saved-device confirmation, routing, amplifier isolation and UART ownership passed");
}
