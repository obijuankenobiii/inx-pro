#include "system/MetalioBluetoothAudioProtocol.h"
#include <cassert>
#include <string>
#include <vector>
#include <cstdio>
using bluetooth_audio::Protocol;
using bluetooth_audio::Device;
static std::vector<std::string> commands;
static bool sendOk = true;
static bool send(const char* text) { commands.emplace_back(text); return sendOk; }
static void receive(Protocol& p, const std::string& text) { for (char c : text) p.byte(c); }
static void ready(Protocol& p, uint32_t now = 0) {
  p.mode(true, now);
  assert(commands.back() == "AT+TX=1\r\n");
  p.tick(now + 699); assert(p.work == Protocol::Work::Prepare);
  p.tick(now + 700); assert(commands.back() == "AT+MODE=2\r\n");
  assert(!p.ready && !p.scan(now + 701));
  receive(p, "SET MODE 2\r\n"); assert(p.ready);
}
int main() {
  Protocol p(send);
  ready(p);
  assert(p.scan(800));
  assert(!p.scan(801));
  receive(p, "INQUIRING START\r\nAT+B");
  assert(p.count == 0);
  receive(p, "T:aabbccddeeffMy headphones\r\nAT+BT:112233445566Speaker\r\n");
  assert(p.count == 2 && std::string(p.devices[0].address) == "AABBCCDDEEFF");
  receive(p, "AT+BT:AABBCCDDEEFFUpdated name\r\n");
  assert(p.count == 2 && std::string(p.devices[0].name) == "Updated name");
  receive(p, "AT+BT:bad\nAT+BT:GG2233445566invalid\n"); assert(p.count == 2);
  receive(p, std::string(300, 'X') + "AT+BT:123456789012bad\n"); assert(p.count == 2);
  assert(!p.connect(p.devices[0], 900)); // never connect during inquiry
  receive(p, " INQ COMPLETE \r\n");
  const Device first = p.devices[0];
  assert(p.connect(first, 1000));
  assert(commands.back() == "AT+CONNECT=AABBCCDDEEFF\r\n");
  assert(!p.connected[0]);
  receive(p, "CONNECTING\r\n"); assert(!p.connected[0]);
  receive(p, "CONNECT SUCCESS\r\n");
  assert(std::string(p.connected) == first.address && p.connectionRevision == 1);
  receive(p, "DISC SCO\nSLC DISCONNECT SUCCESS\nAT+SHORTCUT=DISCONNECTED\n");
  assert(p.connected[0]); // profile/HID events must not interrupt music
  receive(p, "A2DP DISCONNECTED\n");
  assert(!p.connected[0] && p.ready && p.external);
  assert(p.connect(first, 1100));
  receive(p, "CONNECT TIMEOUT\r\n"); assert(!p.connected[0] && p.work == Protocol::Work::Idle);
  assert(p.connect(first, 1200));
  p.tick(31200); assert(p.work == Protocol::Work::Idle && !p.connected[0]);
  receive(p, "CONNECT SUCCESS\n"); assert(p.connectionRevision == 1); // late success isn't attributed
  assert(p.scan(32000));
  for (unsigned i = 0; i < 30; ++i) {
    char line[100]; std::snprintf(line, sizeof(line), "AT+BT:%012XDevice %u\n", i, i); receive(p, line);
  }
  assert(p.count == Protocol::capacity);
  p.tick(62000); assert(p.work == Protocol::Work::Idle);
  p.mode(false, 63000); p.tick(63700);
  assert(commands.back() == "AT+MODE=1\r\n");
  receive(p, "SET MODE 1\n"); assert(p.ready && !p.external && !p.connected[0]);
  assert(!p.scan(64000) && !p.connect(first, 64000));
  ready(p, 0xFFFFFF00u); // millis rollover
  Device invalid{}; std::snprintf(invalid.address, sizeof(invalid.address), "AT+RESET");
  assert(!p.connect(invalid, 1000));
  Device unterminated{}; std::memset(unterminated.address, 'A', sizeof(unterminated.address));
  assert(!p.connect(unterminated, 1000));
  p.mode(true, 1000); p.tick(1700);
  uint32_t now = 1700;
  for (unsigned attempt = 0; attempt < 4; ++attempt) {
    now += 5000; p.tick(now);
    if (attempt < 3) {
      assert(p.work == Protocol::Work::Retry);
      now += 1000; p.tick(now);
      now += 700; p.tick(now);
    }
  }
  assert(!p.ready && p.work == Protocol::Work::Idle);
  // Match vendor startup: settle, optional version response, local mode ack,
  // then TX preparation and its own mode ack. Prefix/suffix reports are valid.
  sendOk = true;
  Protocol boot(send);
  boot.boot(true, 0);
  boot.tick(700); assert(commands.back() == "AT+GVER=1\r\n");
  receive(boot, "AT+GVER=V1.08\r\n"); boot.tick(701);
  assert(commands.back() == "AT+RX=2\r\n");
  boot.tick(1401); receive(boot, "BT: SET MODE 1 OK\r\n");
  assert(!boot.ready); boot.tick(1402);
  assert(commands.back() == "AT+TX=1\r\n");
  boot.tick(2102); receive(boot, "SET MODE 20\n"); assert(!boot.ready);
  receive(boot, "BT: SET MODE 2 OK\n"); assert(boot.ready && boot.external);
  // Captured V1.00 transcript: the first local and TX attempts produce no
  // mode acknowledgement. Only the second attempt acknowledges each mode.
  Protocol v100(send);
  v100.boot(true, 0); v100.tick(700);
  receive(v100, "AT+GVER=V1.00\r\n"); v100.tick(701);
  receive(v100, "AT+RX=1\r\n"); v100.tick(1401); v100.tick(2401);
  assert(v100.work == Protocol::Work::Retry && !v100.ready);
  v100.tick(3401); receive(v100, "AT+RX=0\r\n"); v100.tick(4101);
  receive(v100, "SET MODE 1\r\n"); v100.tick(4102);
  receive(v100, "AT+TX=1\r\n"); v100.tick(4802); v100.tick(9802);
  assert(v100.work == Protocol::Work::Retry && !v100.ready);
  v100.tick(10802); receive(v100, "AT+TX=0\r\n"); v100.tick(11502);
  receive(v100, "SET MODE 2\r\n"); assert(v100.ready && v100.external);
  sendOk = false; p.mode(true, 7000); assert(!p.ready && p.work == Protocol::Work::Idle);
  puts("Audio UART mode timing, fragmented lines, bounded discovery, connection acknowledgement and timeouts passed");
}
