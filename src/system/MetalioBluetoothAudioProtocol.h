#pragma once
#include "MetalioBluetoothAudio.h"
#include <cctype>
#include <cstdio>
#include <cstring>

namespace bluetooth_audio {
// UART chunks are not lines. Keep bounded storage and discard overlong lines.
class Protocol {
 public:
  static constexpr unsigned capacity = 12;
  enum class Work { Idle, BootSettle, Identity, BootReady, Retry, Prepare, ModeAck, Scan, Connect };
  using Send = bool (*)(const char*);
  explicit Protocol(Send send) : send_(send) {}
  Device devices[capacity]{};
  unsigned count = 0, revision = 0, connectionRevision = 0;
  Device target{};
  char connected[13] = {};
  const char* status = "Off";
  bool ready = false, external = false;
  Work work = Work::Idle;

  static bool validAddress(const char* address) {
    if (!address) return false;
    for (unsigned i = 0; i < 12; ++i) if (!std::isxdigit(static_cast<unsigned char>(address[i]))) return false;
    return address[12] == 0;
  }
  void boot(bool audio, uint32_t now) {
    booting_ = true;
    requestedAudio_ = audio;
    retries_ = 0;
    ready = false;
    external = false;
    work = Work::BootSettle;
    started_ = now;
    setStatus("Starting audio...");
  }
  void mode(bool audio, uint32_t now) {
    booting_ = false;
    retries_ = 0;
    prepareMode(audio, now);
  }
 private:
  void prepareMode(bool audio, uint32_t now) {
    external = audio;
    ready = false;
    connected[0] = 0;
    target = {};
    count = 0;
    length_ = 0;
    overflow_ = false;
    if (!send_(audio ? "AT+TX=1\r\n" : "AT+RX=2\r\n")) { fail("UART write failed"); return; }
    work = Work::Prepare;
    started_ = now;
    setStatus(audio ? "Starting audio..." : "Restoring speaker...");
  }
 public:
  void tick(uint32_t now) {
    if (work == Work::BootSettle && uint32_t(now - started_) >= 700) {
      if (!send_("AT+GVER=1\r\n")) { fail("UART write failed"); return; }
      work = Work::Identity;
      started_ = now;
    } else if (work == Work::Identity && (versionReceived_ || uint32_t(now - started_) >= 1000)) {
      // Vendor boot initializes and confirms local mode before selecting TX.
      prepareMode(false, now);
    } else if (work == Work::BootReady) {
      mode(true, now);
    } else if (work == Work::Retry && uint32_t(now - started_) >= 1000) {
      prepareMode(external, now);
    } else if (work == Work::Prepare && uint32_t(now - started_) >= 700) {
      if (!send_(external ? "AT+MODE=2\r\n" : "AT+MODE=1\r\n")) { fail("UART write failed"); return; }
      work = Work::ModeAck;
      started_ = now;
    } else if (work == Work::ModeAck && uint32_t(now - started_) >= (external ? 5000u : 1000u)) {
      if (retries_++ < 3) {
        work = Work::Retry;
        started_ = now;
        setStatus("Retrying audio startup...");
      } else { fail("Audio module did not respond"); }
    } else if ((work == Work::Scan || work == Work::Connect) && uint32_t(now - started_) >= 30000) {
      // Inquiry cancellation is undocumented: wait for its bounded timeout,
      // never send a guessed stop/disconnect command.
      fail(work == Work::Scan ? "Scan timed out; try again" : "Connection timed out");
    }
  }
  bool scan(uint32_t now) {
    if (!ready || !external || work != Work::Idle) return false;
    if (!send_("AT+INQUIRING\r\n")) { fail("UART write failed"); return false; }
    count = 0;
    work = Work::Scan;
    started_ = now;
    setStatus("Scanning...");
    return true;
  }
  bool connect(const Device& device, uint32_t now) {
    if (!ready || !external || work != Work::Idle || !validAddress(device.address)) return false;
    char command[40];
    std::snprintf(command, sizeof(command), "AT+CONNECT=%s\r\n", device.address);
    if (!send_(command)) { fail("UART write failed"); return false; }
    target = device;
    target.name[sizeof(target.name) - 1] = 0;
    connected[0] = 0;
    work = Work::Connect;
    started_ = now;
    setStatus("Connecting...");
    return true;
  }
  void byte(char c) {
    if (c == '\r' || c == '\n') {
      if (length_ && !overflow_) { line_[length_] = 0; line(line_); }
      length_ = 0;
      overflow_ = false;
    } else if (length_ < sizeof(line_) - 1 && !overflow_) {
      line_[length_++] = c;
    } else { overflow_ = true; }
  }
 private:
  Send send_;
  uint32_t started_ = 0;
  char line_[192] = {};
  unsigned length_ = 0;
  bool overflow_ = false;
  bool booting_ = false, requestedAudio_ = false, versionReceived_ = false;
  unsigned retries_ = 0;
  void setStatus(const char* value) { status = value; ++revision; }
  void fail(const char* value) { work = Work::Idle; setStatus(value); }
  void line(char* text) {
    while (*text == ' ' || *text == '\t') ++text;
    size_t size = std::strlen(text);
    while (size && (text[size - 1] == ' ' || text[size - 1] == '\t')) text[--size] = 0;
    if (work == Work::Identity && std::strncmp(text, "AT+GVER=V", 9) == 0) {
      versionReceived_ = true;
    }
    // Only explicit audio-link loss reports clear the peer. A SCO/SLC/HID
    // profile report or a discovered device name is not a lost music link.
    const bool lostAudioLink = std::strcmp(text, "DISCONNECT") == 0 ||
        std::strcmp(text, "DISCONNECTED") == 0 || std::strcmp(text, "DISCONNECT SUCCESS") == 0 ||
        std::strcmp(text, "A2DP DISCONNECT") == 0 || std::strcmp(text, "A2DP DISCONNECTED") == 0 ||
        std::strcmp(text, "BT DISCONNECT") == 0 || std::strcmp(text, "BT DISCONNECTED") == 0;
    if (external && connected[0] && lostAudioLink) {
      connected[0] = 0;
      work = Work::Idle;
      setStatus("Not connected");
      return;
    }
    // Vendor reports may have a prefix/suffix. Require the mode-number boundary
    // so SET MODE 20 cannot acknowledge MODE 2.
    const char* modeReply = std::strstr(text, external ? "SET MODE 2" : "SET MODE 1");
    if (work == Work::ModeAck && modeReply && (modeReply[10] == 0 || modeReply[10] == ' ')) {
      if (booting_ && requestedAudio_) {
        work = Work::BootReady;
      } else {
        booting_ = false;
        ready = true;
        work = Work::Idle;
        setStatus(external ? "Not connected" : "Off");
      }
    } else if (external && work == Work::Scan && std::strncmp(text, "AT+BT:", 6) == 0) {
      if (std::strlen(text + 6) < 12) return;
      Device device{};
      std::memcpy(device.address, text + 6, 12);
      if (!validAddress(device.address)) return;
      for (char& c : device.address) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
      std::snprintf(device.name, sizeof(device.name), "%s", text + 18);
      unsigned i = 0;
      while (i < count && std::strcmp(devices[i].address, device.address)) ++i;
      if (i == capacity) return;
      devices[i] = device;
      if (i == count) ++count;
      ++revision;
    } else if (work == Work::Scan && std::strcmp(text, "INQ COMPLETE") == 0) {
      work = Work::Idle;
      setStatus(count ? "Select a device" : "No audio devices found");
    } else if (work == Work::Connect && std::strcmp(text, "CONNECT SUCCESS") == 0) {
      std::snprintf(connected, sizeof(connected), "%s", target.address);
      work = Work::Idle;
      ++connectionRevision;
      setStatus("Connected");
    } else if (work == Work::Connect && std::strcmp(text, "CONNECT TIMEOUT") == 0) {
      fail("Connection timed out");
    }
  }
};
}
