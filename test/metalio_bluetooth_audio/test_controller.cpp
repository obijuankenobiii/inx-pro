#include "system/MetalioBluetoothAudio.h"
#include <MetalioAudio.h>
#include <Preferences.h>
#include <SDCardManager.h>
#include <driver/uart.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
namespace audio = bluetooth_audio;
constexpr char settingsPath[] = "/.system/bluetooth-audio.bin";
constexpr char temporaryPath[] = "/.system/bluetooth-audio.bin.tmp";
static void prepareBoot() {
  bootFlashAllowed = true;
  audio::loadLegacyPreferencesAtBoot();
  audio::loadLegacyPreferencesAtBoot();
  bootFlashAllowed = false;
  assert(nvsOpens == 1 && nvsWrites == 0);
}
static void sdFixture(bool enabled, const audio::Device* peer = nullptr) {
  auto& bytes = sdFiles[settingsPath];
  bytes = {'B','T','A',1,static_cast<uint8_t>(enabled),static_cast<uint8_t>(peer != nullptr)};
  if (peer) {
    const auto* address = reinterpret_cast<const uint8_t*>(peer->address);
    const auto* name = reinterpret_cast<const uint8_t*>(peer->name);
    bytes.insert(bytes.end(), address, address + sizeof(peer->address));
    bytes.insert(bytes.end(), name, name + sizeof(peer->name));
  }
}
static void receive(const char* text) { uartInput += text; audio::poll(); }
static void bootReady() {
  fakeNow += 700; audio::poll();
  assert(uartCommands.substr(uartCommands.size()-11) == "AT+GVER=1\r\n");
  receive("AT+GVER=V1.08\r\n");
  fakeNow += 700; audio::poll();
  receive("SET MODE 2\r\n");
}
int main(int argc, char** argv) {
  if (argc > 1 && std::string(argv[1]).compare(0, 7, "manage-") == 0) {
    const std::string mode = argv[1];
    audio::Device devices[3]{};
    for (unsigned i=0; i<3; ++i) {
      std::snprintf(devices[i].address, sizeof(devices[i].address), "%012X", i + 1);
      std::snprintf(devices[i].name, sizeof(devices[i].name), "Headphones %u", i + 1);
    }
    const bool online = mode == "manage-scan" || mode == "manage-connect";
    sdFixture(online, &devices[0]);
    for (unsigned i=1; i<3; ++i) {
      const auto* bytes = reinterpret_cast<const uint8_t*>(&devices[i]);
      sdFiles[settingsPath].insert(sdFiles[settingsPath].end(), bytes, bytes + sizeof(devices[i]));
    }
    sdFiles[settingsPath][5] = 3;
    prepareBoot(); audio::begin();
    assert(audio::savedCount() == 3 && audio::isSaved(devices[1].address));
    if (online) bootReady();
    else assert(!audio::enabled() && !uartBegins && uartCommands.empty());
    if (mode == "manage-scan") assert(audio::scan());
    if (mode == "manage-connect" || mode == "manage-queued-connect") assert(audio::connect(devices[1]));
    const auto commands = uartCommands;
    const auto previous = sdFiles.at(settingsPath);
    if (mode == "manage-write-failure") {
      failPublish = true;
      assert(!audio::forget(audio::saved(1).address));
      assert(audio::savedCount() == 3 && audio::isSaved(devices[1].address));
      assert(std::string(audio::saved(1).name) == devices[1].name);
      assert(sdFiles.at(settingsPath) == previous && !sdFiles.count(temporaryPath));
      failPublish = false;
    }
    assert(audio::forget(audio::saved(1).address)); // also accepts an address in the compacted array
    assert(audio::savedCount() == 2 && !audio::isSaved(devices[1].address));
    assert(std::string(audio::saved(0).address) == devices[0].address);
    assert(std::string(audio::saved(1).address) == devices[2].address);
    assert(sdFiles.at(settingsPath)[5] == 2 && uartCommands == commands);
    if (mode == "manage-connect") {
      receive("CONNECT SUCCESS\r\n");
      assert(audio::savedCount() == 2); // a late acknowledgement must not undo removal
      assert(std::string(audio::connectedAddress()) == devices[1].address);
      assert(audio::connect(devices[1]));
      receive("CONNECT SUCCESS\r\n");
      assert(audio::savedCount() == 3 && audio::isSaved(devices[1].address));
    } else if (mode == "manage-queued-connect") {
      bootReady();
      assert(uartCommands.find("AT+CONNECT=") == std::string::npos && audio::savedCount() == 2);
    } else if (mode == "manage-scan") {
      assert(audio::busy());
      receive("INQ COMPLETE\r\n");
      assert(audio::savedCount() == 2);
    } else {
      assert(!audio::enabled() && !uartBegins && uartCommands.empty());
      assert(!audio::forget(devices[1].address) && !audio::forget(nullptr));
      assert(!audio::isSaved(nullptr));
    }
    assert(nvsWrites == 0 && !sdLockDepth);
    puts("Saved audio devices can be removed offline or while busy, with failed-save rollback and no implicit connection");
    return 0;
  }
  if (argc > 1 && std::string(argv[1]) == "device-page-mode") {
    using namespace freeink::metalio;
    prepareBoot();
    autoAck = true;
    assert(audio::preparePlaybackOutput());
    int speaker = 0;
    assert(acquireAudio(&speaker, false) && startAudio(&speaker, false));
    assert(boardSetAmplifier(true) && ampEnabled);
    const auto beforePage = uartCommands.size();
    const auto beforeAllocations = allocations;
    audio::setDevicePageActive(true);
    for (unsigned i=0; i<100; ++i) { fakeNow += 10; audio::poll(); }
    assert(audio::enabled() && audioBus().externalOutput.load() && !ampEnabled);
    const auto commands = uartCommands;
    audio::setDevicePageActive(true);
    assert(uartCommands == commands); // rendering must not reset mode or links
    assert(audio::scan());
    receive("INQ COMPLETE\r\n");
    for (unsigned i=0; i<100; ++i) { fakeNow += 10; audio::poll(); }
    assert(audioBus().externalOutput.load() && !ampEnabled && audio::canScan());
    assert(uartCommands.substr(beforePage).find("AT+RX=") == std::string::npos);
    assert(allocations == beforeAllocations && txFake.enabled && rxFake.enabled);
    audio::setDevicePageActive(false);
    for (unsigned i=0; i<100; ++i) { fakeNow += 10; audio::poll(); }
    assert(!audioBus().externalOutput.load() && ampEnabled);
    boardSetAmplifier(false); releaseAudio(&speaker, false); audio::finishPlayback();
    puts("Audio device page stays in Bluetooth mode through idle and completed scans without resetting its UART");
    return 0;
  }
  if (argc > 1 && (std::string(argv[1]) == "scan-on-open" ||
                  std::string(argv[1]) == "scan-during-startup" ||
                  std::string(argv[1]) == "scan-during-speaker-startup" ||
                  std::string(argv[1]) == "scan-startup-timeout")) {
    const std::string mode = argv[1];
    prepareBoot(); audio::begin();
    if (mode == "scan-during-startup") audio::setEnabled(true);
    if (mode == "scan-during-speaker-startup") audio::setEnabled(false);
    assert(audio::canScan() && audio::scan());
    assert(audio::enabled() && audio::busy() && !audio::canScan() && !audio::scan());
    if (mode == "scan-startup-timeout") {
      for (unsigned i=0; i<4000; ++i) { fakeNow += 10; audio::poll(); }
      assert(!audio::busy() && audio::canScan());
      assert(std::string(audio::status()) == "Audio module did not respond");
      autoAck = true;
      assert(audio::scan());
      for (unsigned i=0; i<100; ++i) { fakeNow += 10; audio::poll(); }
    } else if (mode == "scan-during-speaker-startup") {
      autoAck = true;
      for (unsigned i=0; i<300; ++i) { fakeNow += 10; audio::poll(); }
    } else {
      bootReady();
      assert(uartCommands == "AT+GVER=1\r\nAT+TX=1\r\nAT+MODE=2\r\nAT+INQUIRING\r\n");
      assert(uartCommands.find("AT+RX=") == std::string::npos);
    }
    assert(uartCommands.substr(uartCommands.size()-14) == "AT+INQUIRING\r\n");
    assert(audio::busy() && !audio::canScan() && !ampEnabled);
    receive("AT+BT:123456ABCDEFHeadphones\r\nINQ COMPLETE\r\n");
    assert(audio::foundCount() == 1 && !audio::busy() && audio::canScan());
    assert(audio::scan());
    fakeNow += 30000; audio::poll();
    assert(!audio::busy() && audio::canScan());
    assert(audio::scan());
    audio::setEnabled(false);
    assert(!audio::enabled());
    autoAck = true;
    for (unsigned i=0; i<300; ++i) { fakeNow += 10; audio::poll(); }
    assert(!audio::busy() && audio::canScan());
    assert(nvsWrites == 0 && !sdLockDepth);
    puts("Audio scan starts on open, queues through startup, and recovers after completion or timeout");
    return 0;
  }
  if (argc > 1 && (std::string(argv[1]) == "speaker" || std::string(argv[1]) == "enabled-unconnected")) {
    using namespace freeink::metalio;
    autoAck = true;
    const bool bluetoothEnabled = std::string(argv[1]) == "enabled-unconnected";
    storedEnabled = bluetoothEnabled;
    prepareBoot();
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
    const std::string mode = argv[1];
    if (mode.compare(0, 5, "fail-") == 0) {
      legacyNamespacePresent = false;
      audio::Device existing{};
      std::snprintf(existing.address, sizeof(existing.address), "123456ABCDEF");
      std::snprintf(existing.name, sizeof(existing.name), "Existing headphones");
      sdFixture(false, &existing);
      const auto previous = sdFiles.at(settingsPath);
      prepareBoot();audio::begin();
      failOpen = mode == "fail-open";
      if (mode == "fail-write") writableBytes = 20;
      failSync = mode == "fail-sync";
      failClose = mode == "fail-close";
      failPublish = mode == "fail-publish";
      audio::setEnabled(true);
      assert(audio::enabled() && sdFiles.at(settingsPath) == previous && !sdFiles.count(temporaryPath));
      assert(std::string(audio::status()).find("could not be saved") != std::string::npos);
      assert(nvsWrites == 0 && !sdLockDepth);
      puts("SD save failure keeps the previous audio settings; no flash writes or extra task stack");
      return 0;
    }
    storedEnabled = true;
    audio::Device peer{};
    std::snprintf(peer.address, sizeof(peer.address), "123456ABCDEF");
    std::snprintf(peer.name, sizeof(peer.name), "Saved headphones");
    const auto* bytes = reinterpret_cast<const uint8_t*>(&peer);
    storedDevices.assign(bytes, bytes + sizeof(peer));
    if (std::string(argv[1]) == "invalid") storedDevices[0] = 'Z';
    if (mode.compare(0, 3, "sd-") == 0) {
      audio::Device sdPeer = peer;
      std::snprintf(sdPeer.name, sizeof(sdPeer.name), "SD headphones");
      if (mode == "sd-invalid-address") sdPeer.address[0] = 'Z';
      sdFixture(mode != "sd-disabled", &sdPeer);
      sdFiles[temporaryPath] = {0,1,2};
      if (mode == "sd-corrupt") sdFiles[settingsPath].pop_back();
      if (mode == "sd-overflow") sdFiles[settingsPath][5] = 255;
      if (mode == "sd-newer") sdFiles[settingsPath][3] = 2;
      shortRead = mode == "sd-short-read";
      if (mode == "sd-backup" || mode == "sd-backup-with-destination") {
        sdFiles[std::string(settingsPath) + ".bak"] = sdFiles.at(settingsPath);
        if (mode == "sd-backup") sdFiles.erase(settingsPath);
        else sdFiles[settingsPath] = {0,1,2};
      }
    }
    const auto previous = sdFiles;
    prepareBoot();
    audio::begin();
    if (mode == "sd-disabled") {
      assert(!audio::enabled() && audio::savedCount() == 1 && !uartBegins);
      assert(std::string(audio::saved(0).name) == "SD headphones" && sdFiles == previous);
      puts("SD settings override old NVS state without reading flash from the UI");
      return 0;
    }
    assert(audio::enabled() && uartCommands.empty());
    const bool invalid = mode == "invalid" || mode == "sd-invalid-address";
    assert(audio::savedCount() == (invalid ? 0 : 1));
    if (mode == "sd-corrupt" || mode == "sd-overflow" || mode == "sd-newer" || mode == "sd-short-read")
      assert(sdFiles == previous);
    if (mode == "sd-restore") assert(std::string(audio::saved(0).name) == "SD headphones");
    if (mode == "sd-backup" || mode == "sd-backup-with-destination") {
      assert(std::string(audio::saved(0).name) == "SD headphones");
      assert(!sdFiles.count(std::string(settingsPath) + ".bak"));
    }
    bootReady();
    if (audio::savedCount()) {
      assert(audio::connect(audio::saved(0)));
      assert(!audio::connectedAddress()[0]);
      receive("CONNECT SUCCESS\r\n");
      assert(std::string(audio::connectedAddress()) == "123456ABCDEF");
    }
    puts("Audio saved-device restore and validated reconnection passed");
    assert(nvsWrites == 0 && !sdLockDepth);
    return 0;
  }
  prepareBoot();audio::begin();
  assert(!audio::enabled() && uartBegins == 0);
  audio::setEnabled(true);
  assert(audio::enabled() && audio::busy());
  assert(uartCommands.empty());
  assert(audio::canScan());
  bootReady();
  assert(uartCommands == "AT+GVER=1\r\nAT+TX=1\r\nAT+MODE=2\r\n");
  assert(audio::scan());
  receive("INQUIRING START\r\nAT+BT:123456ABCDEFHeadphones\r\nINQ COMPLETE\r\n");
  assert(audio::foundCount() == 1);
  assert(audio::connect(audio::found(0)));
  assert(audio::savedCount() == 0 && !audio::connectedAddress()[0]);
  receive("CONNECT SUCCESS\r\n");
  assert(audio::savedCount() == 1 && sdFiles.at(settingsPath).size() == 6 + sizeof(audio::Device));
  assert(sdFiles.at(settingsPath)[4] == 1 && sdFiles.at(settingsPath)[5] == 1);
  assert(std::memcmp(sdFiles.at(settingsPath).data() + 6, &audio::saved(0), sizeof(audio::Device)) == 0);
  assert(storedDevices.empty() && nvsWrites == 0);
  assert(std::string(audio::connectedAddress()) == "123456ABCDEF");
  const auto beforeRemoval = uartCommands;
  assert(audio::forget(audio::connectedAddress()) && audio::savedCount() == 0);
  audio::poll();
  assert(std::string(audio::connectedAddress()) == "123456ABCDEF" && uartCommands == beforeRemoval);
  assert(audio::savedCount() == 0); // current link survives without restoring the saved record
  assert(audio::connect(audio::found(0)));
  receive("CONNECT SUCCESS\r\n");
  assert(audio::savedCount() == 1);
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
  assert(audio::forget("123456ABCDEF") && audio::savedCount() == 0 && sdFiles.at(settingsPath).size() == 6);
  assert(!audio::forget("123456ABCDEF"));
  puts("Audio saved-device confirmation, routing, amplifier isolation and UART ownership passed");
  assert(nvsWrites == 0 && !sdLockDepth);
}
