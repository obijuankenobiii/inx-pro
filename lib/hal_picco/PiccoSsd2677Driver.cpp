#include "PiccoSsd2677Driver.h"

#include <BoardConfig.h>

#if FREEINK_DEVICE_PICCO || FREEINK_DEVICE_STICKY

#include <cstring>

#include "../../freeink-sdk/libs/display/FreeInkDisplay/src/lut/Ssd2677Luts.h"
#include "PiccoLuts.h"
#include "esp_heap_caps.h"

namespace freeink {
namespace {

struct InitCmd {
  uint8_t cmd;
  uint8_t len;
  uint8_t delayMs;
  bool waitBusy;
  uint8_t data[9];
};


constexpr InitCmd kPiccoInit[] = {
    {0x00, 2, 10, false, {0x27, 0x09}},
    {0x83, 9, 0, false, {0x00, 0x00, 0x03, 0x1F, 0x00, 0xC8, 0x02, 0xA8, 0x01}},
    {0x01, 6, 0, false, {0x07, 0xF0, 0x22, 0x20, 0x78, 0x22}},
    {0x06, 4, 0, false, {0x0F, 0x8B, 0x93, 0xC1}},
    {0xE7, 1, 0, false, {0xC1}},
    {0x50, 1, 0, false, {0x77}},
    {0x62, 8, 0, false, {0x98, 0x98, 0x98, 0x75, 0xCA, 0xB2, 0x98, 0x7E}},
    {0xE0, 1, 0, false, {0x10}},
    {0x65, 4, 0, false, {0x00, 0x00, 0x00, 0x00}},
    {0x30, 1, 0, false, {0x04}},
    {0x82, 1, 0, false, {0x28}},
    {0xE9, 1, 0, false, {0x01}},
};



constexpr InitCmd kStickyInit[] = {
    {0x00, 2, 0, true, {0x2F, 0x0E}},
    {0x06, 4, 0, false, {0x0F, 0x8B, 0x93, 0xC1}},
    {0xE7, 1, 0, false, {0xC1}},
    {0x30, 1, 0, false, {0x08}},
    {0x50, 1, 0, false, {0x77}},
    {0x62, 8, 0, false, {0x76, 0x76, 0x76, 0x5A, 0x9D, 0x8A, 0x76, 0x62}},
    {0x61, 4, 0, false, {0x03, 0x20, 0x02, 0xA8}},
    {0xE0, 1, 0, false, {0x10}},
    {0x65, 4, 0, false, {0x00, 0x00, 0x00, 0x00}},
    {0xE9, 1, 0, true, {0x01}},
};





constexpr uint8_t OTP_FULL_ROOM = 0xEE;
constexpr uint8_t OTP_FAST_ROOM = 0x19;
constexpr uint8_t OTP_GRAY_ROOM = 0xFA;



constexpr const unsigned char* kStickyAaLut = lut_picco_se0400_gray;

constexpr uint8_t LATCH_REINIT = 0xFF;

bool isSticky() {
#if FREEINK_DEVICE_STICKY
  return BoardConfig::ACTIVE.board == BoardConfig::Board::Sticky;
#else
  return false;
#endif
}

constexpr uint8_t CMD_DATA = 0x10;
constexpr uint8_t CMD_LUT = 0x20;
constexpr uint8_t CMD_POWER_ON = 0x04;
constexpr uint8_t CMD_POWER_OFF = 0x02;
constexpr uint8_t CMD_REFRESH = 0x12;
constexpr uint8_t CMD_DEEP_SLEEP = 0x07;
constexpr uint16_t LUT_LEN = 535;



inline void packPixels(uint8_t oldByte, uint8_t newByte, uint8_t* out) {
  uint16_t v = 0;
  for (int i = 7; i >= 0; --i) v = static_cast<uint16_t>((v << 2) | (((oldByte >> i) & 1) << 1) | ((newByte >> i) & 1));
  out[0] = static_cast<uint8_t>(v >> 8);
  out[1] = static_cast<uint8_t>(v);
}

inline int lutCount(uint8_t v) {
  static constexpr uint8_t bits[6] = {4, 7, 6, 1, 0, 3};
  int n = 0;
  for (int i = 0; i < 6; ++i) n |= ((~v >> bits[i]) & 1) << i;
  return n;
}

int piccoLutDose(const unsigned char* lut, unsigned table) {
  static constexpr uint8_t white[3] = {5, 3, 1}, black[3] = {2, 0, 6};
  int dose = 0;
  for (unsigned group = 0; group < 8; ++group) {
    const unsigned char* g = lut + 7 + table * 88 + group * 11;
    int net = 0;
    for (unsigned phase = 0; phase < 8; ++phase) {
      if (phase % 4 == 3) continue;
      const uint8_t levels = pgm_read_byte(&g[1 + phase / 4]);
      const int frames = lutCount(pgm_read_byte(&g[3 + phase]));
      if (!((levels >> black[phase % 4]) & 1)) net += frames;
      if (!((levels >> white[phase % 4]) & 1)) net -= frames;
    }
    dose += net * lutCount(pgm_read_byte(&g[0]));
  }
  return dose;
}

}

uint32_t PiccoSsd2677Driver::spiHz() const {
  return BoardConfig::ACTIVE.displaySpiHz != 0 ? BoardConfig::ACTIVE.displaySpiHz : 20000000;
}

PanelGeometry PiccoSsd2677Driver::geometry() const {
  const uint16_t w = BoardConfig::ACTIVE.displayWidth;
  const uint16_t h = BoardConfig::ACTIVE.displayHeight;
  return {w, h, static_cast<uint16_t>(w / 8), static_cast<uint32_t>(w / 8) * h};
}

void PiccoSsd2677Driver::initPanel(EpdBus& bus) {
  if (isSticky()) {

    const int8_t rst = bus.pins().rst;
    digitalWrite(rst, LOW);
    delay(20);
    digitalWrite(rst, HIGH);
    delay(10);
  } else {
    bus.reset();
  }
  bus.waitBusy(" SSD2677 reset");
  const InitCmd* list = isSticky() ? kStickyInit : kPiccoInit;
  const size_t count = isSticky() ? sizeof(kStickyInit) / sizeof(kStickyInit[0]) : sizeof(kPiccoInit) / sizeof(kPiccoInit[0]);
  for (size_t i = 0; i < count; ++i) {
    const InitCmd& c = list[i];
    bus.cmd(c.cmd);
    bus.data(c.data, c.len);
    if (c.delayMs) delay(c.delayMs);
    if (c.waitBusy) bus.waitBusy(" SSD2677 init");
  }


  if (!list[count - 1].waitBusy) bus.waitBusy(" SSD2677 init");
  _needsPowerOn = true;
  _latchedWaveform = 0;
}




void PiccoSsd2677Driver::latchOtpWaveform(EpdBus& bus, uint8_t code) {
  if (_latchedWaveform != 0 && _latchedWaveform != code) initPanel(bus);
  bus.cmd(0xE0);
  bus.data(0x12);
  bus.cmd(0xE6);
  bus.data(code);
  bus.cmd(0xA5);
  bus.waitBusy(" SSD2677 latch");
  delay(10);
  _latchedWaveform = code;
}

void PiccoSsd2677Driver::begin(EpdBus& bus) {
  initPanel(bus);

  const PanelGeometry g = geometry();
  _textAa.allocate(true, g.widthBytes, g.height);
  _grayPending = _grayMaskReady = false;
  _needsInitialFull = true;






  const uint32_t size = geometry().bufferSize;
  if (!_old) _old = static_cast<uint8_t*>(heap_caps_malloc(size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (_old) memset(_old, 0xFF, size);
}

void PiccoSsd2677Driver::display(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode, bool turnOff) {
  (void)prev;
  _textAa.invalidate();
  if (_grayPending && _old && _lsb) {
    const uint32_t size = geometry().bufferSize;
    for (uint32_t i = 0; i < size; ++i)
      _old[i] = (_old[i] & ~_lsb[i]) | (static_cast<uint8_t>(~fb[i]) & _lsb[i]);
  }
  _grayPending = false;
  _afterReader = _readerRefresh;
  if (_pendingRefresh) finishRefresh(bus, fb);


  if (_needsInitialFull) mode = RefreshMode::Full;
  if (isSticky()) {





    const bool fast = mode == RefreshMode::Fast && _old != nullptr;
    latchOtpWaveform(bus, fast ? OTP_FAST_ROOM : OTP_FULL_ROOM);
    sendPacked(bus, fast ? _old : fb, fb);
    powerAndRefresh(bus, !fast || turnOff);
    if (_old) memcpy(_old, fb, geometry().bufferSize);
    _needsInitialFull = false;
    return;
  }





  sendPacked(bus, _old, fb);


  (void)turnOff;
  refreshWith(bus, mode == RefreshMode::Fast ? lut_picco_se0400_fast : lut_picco_se0400_full, false);
  if (_old) memcpy(_old, fb, geometry().bufferSize);
  _needsInitialFull = false;
}

bool PiccoSsd2677Driver::displayStart(EpdBus& bus, const uint8_t* fb, const uint8_t* prev, RefreshMode mode,
                                 bool turnOff) {
  if (!supportsAsyncDisplay()) {
    display(bus, fb, prev, mode, turnOff);
    return false;
  }
  (void)prev;
  if (_pendingRefresh) finishRefresh(bus, fb);
  if (_needsInitialFull) mode = RefreshMode::Full;
  sendPacked(bus, _old, fb);
  startRefresh(bus, mode == RefreshMode::Fast ? lut_picco_se0400_fast : lut_picco_se0400_full, false);
  _needsInitialFull = false;
  return _pendingRefresh;
}

void PiccoSsd2677Driver::displayFinish(EpdBus& bus, const uint8_t* fb) { finishRefresh(bus, fb); }

void PiccoSsd2677Driver::sendPacked(EpdBus& bus, const uint8_t* hi, const uint8_t* lo, bool exclusive) {
  const PanelGeometry g = geometry();
  static uint8_t chunk[1024];


  const bool reversed = isSticky();
  bus.cmd(CMD_DATA);
  auto txn = bus.beginTxn();
  uint16_t n = 0;
  for (uint16_t r = 0; r < g.height; ++r) {
    const uint32_t row = static_cast<uint32_t>(reversed ? g.height - 1 - r : r) * g.widthBytes;
    for (uint16_t xb = 0; xb < g.widthBytes; ++xb) {

      const uint8_t low = lo ? lo[row + xb] : 0xFF;
      const uint8_t high = hi ? hi[row + xb] : 0xFF;
      packPixels(exclusive ? static_cast<uint8_t>(high & ~low) : high, low, &chunk[n]);
      n += 2;
      if (n == sizeof(chunk)) {
        txn.writeBytes(chunk, n);
        n = 0;
      }
    }
  }
  if (n) txn.writeBytes(chunk, n);
}

void PiccoSsd2677Driver::powerOffBetweenFrames(EpdBus& bus) {
  if (_needsPowerOn) return;
  bus.cmd(CMD_POWER_OFF);
  bus.data(0x00);
  bus.waitBusy(" SSD2677 power off");
  _needsPowerOn = true;
}

void PiccoSsd2677Driver::powerOn(EpdBus& bus) {
  if (_needsPowerOn) {
    bus.cmd(CMD_POWER_ON);
    bus.waitBusy(" SSD2677 power on");
    _needsPowerOn = false;
  }
}

void PiccoSsd2677Driver::powerAndRefresh(EpdBus& bus, bool turnOff) {
  powerOn(bus);
  bus.cmd(CMD_REFRESH);
  bus.data(0x00);
  bus.waitRefreshComplete("refresh");
  if (turnOff) powerOffBetweenFrames(bus);
}

void PiccoSsd2677Driver::refreshWith(EpdBus& bus, const unsigned char* lut, bool turnOff) {
  bus.cmd(CMD_LUT);
  bus.data(lut, LUT_LEN);
  powerAndRefresh(bus, turnOff);
}

void PiccoSsd2677Driver::startRefresh(EpdBus& bus, const unsigned char* lut, bool turnOff) {
  bus.cmd(CMD_LUT);
  bus.data(lut, LUT_LEN);
  powerOn(bus);
  bus.cmd(CMD_REFRESH);
  bus.data(0x00);
  _pendingTurnOff = turnOff;
  _pendingRefreshStartedAt = millis();
  _pendingRefresh = true;
}

void PiccoSsd2677Driver::finishRefresh(EpdBus& bus, const uint8_t* fb) {
  if (!_pendingRefresh) return;
  const bool settled = millis() - _pendingRefreshStartedAt >= 30 && !bus.isBusy();
  if (!settled) bus.waitRefreshComplete("refresh");
  if (_pendingTurnOff) powerOffBetweenFrames(bus);
  _pendingTurnOff = false;
  _pendingRefresh = false;
  _pendingRefreshStartedAt = 0;
  if (_old && fb) memcpy(_old, fb, geometry().bufferSize);
}

bool PiccoSsd2677Driver::ensureLsb() {
  if (!_lsb) _lsb = static_cast<uint8_t*>(heap_caps_malloc(geometry().bufferSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  return _lsb != nullptr;
}

void PiccoSsd2677Driver::copyGrayscaleLsb(EpdBus& bus, const uint8_t* lsb) {
  (void)bus;
  if (_textAa.active()) {
    _textAa.stage(0, lsb, 0, geometry().height);
    return;
  }
  if (!lsb) return;
  if (!_absoluteGray) ensureLsb();
  _grayMaskReady = false;
  if (_lsb) memcpy(_lsb, lsb, geometry().bufferSize);
}

void PiccoSsd2677Driver::beginGrayscale(EpdBus& bus, const uint8_t* fb, GrayscaleMode mode, RefreshMode fallback,
                                   bool turnOff) {
  if (mode == GrayscaleMode::Overlay && _readerRefresh && _textAa.ready()) {
    if (fallback != RefreshMode::Fast || _needsInitialFull) display(bus, fb, nullptr, fallback, false);
    _absoluteGray = false;
    _textAa.begin(fb);
    return;
  }
  _textAa.invalidate();
  _absoluteGray = mode == GrayscaleMode::Absolute;
  _grayPending = false;
  if (_absoluteGray) {


    if ((!isSticky() && !_old) || !ensureLsb()) display(bus, fb, nullptr, RefreshMode::Full, true);
    return;
  }
  if (mode == GrayscaleMode::Overlay && fallback == RefreshMode::Fast && !_needsInitialFull && _old) {




    const uint32_t size = geometry().bufferSize;
    for (uint32_t i = 0; i < size; ++i) _old[i] |= static_cast<uint8_t>(~fb[i]);
  }
  displayGrayscaleBase(bus, fb, fallback, turnOff);
}

void PiccoSsd2677Driver::copyGrayscaleMsb(EpdBus& bus, const uint8_t* msb) {
  if (_textAa.active()) {
    _textAa.stage(1, msb, 0, geometry().height);
    return;
  }
  if (!msb || !_lsb) return;
  if (_absoluteGray) {
    if (isSticky()) {
      latchOtpWaveform(bus, OTP_GRAY_ROOM);
      sendPacked(bus, msb, _lsb);
    } else if (_old) {




      memcpy(_old, msb, geometry().bufferSize);
      _needsInitialFull = true;
    }
    return;
  }



  if (isSticky()) initPanel(bus);

  sendPacked(bus, msb, _lsb);
}

void PiccoSsd2677Driver::displayGray(EpdBus& bus, const uint8_t* fb, bool turnOff, const unsigned char* lut,
                                bool factoryMode) {
  (void)lut;
  (void)factoryMode;
  if (_textAa.active()) {
    if (!_textAa.compose()) {
      _textAa.invalidate();
      _needsInitialFull = true;
      return;
    }
    powerOn(bus);
    sendPacked(bus, _textAa.high(), _textAa.low());
    refreshWith(bus, lut_picco_se0400_text, true);
    const auto* text = lut_picco_se0400_text;
    _textAa.finish(piccoLutDose(text, 1), piccoLutDose(text, 2), piccoLutDose(text, 3), piccoLutDose(text, 4));
    const uint32_t size = geometry().bufferSize;
    if (_old) memcpy(_old, _textAa.base(), size);
    if (_old && ensureLsb()) {
      _textAa.writeGrayMask(_lsb);
      _grayPending = true;
    } else {
      _needsInitialFull = true;
    }
    _grayMaskReady = false;
    _afterReader = true;
    return;
  }
  if (_absoluteGray) {
    _absoluteGray = false;
    if (!_lsb || (!isSticky() && !_old)) return;


    if (isSticky()) {
      powerAndRefresh(bus, true);
    } else {
      powerOn(bus);
      sendPacked(bus, _old, _lsb);
      const unsigned char* imageLut = factoryMode ? picco_se0400_image_fast_lut.data() : picco_se0400_image_lut;
      refreshWith(bus, imageLut, false);
    }
    _needsInitialFull = true;
    return;
  }
  if (isSticky()) {



    if (!_lsb) return;
    refreshWith(bus, kStickyAaLut, turnOff);
    _latchedWaveform = LATCH_REINIT;
    return;
  }
  if (!_lsb) {
    display(bus, fb, nullptr, RefreshMode::Full, turnOff);
    return;
  }
  refreshWith(bus, lut_picco_se0400_gray, false);






}

void PiccoSsd2677Driver::cleanupGrayscaleBuffers(EpdBus& bus, const uint8_t* bw) {
  if (_textAa.active()) display(bus, bw ? bw : _textAa.base(), nullptr, RefreshMode::Fast, true);
}

void PiccoSsd2677Driver::deepSleep(EpdBus& bus) {
  _textAa.invalidate();
  powerOffBetweenFrames(bus);

  bus.cmd(CMD_DEEP_SLEEP);
  bus.data(0xA5);
  _needsPowerOn = true;
  _needsInitialFull = true;
}

PanelDriver& piccoSsd2677Driver() {
  static PiccoSsd2677Driver instance;
  return instance;
}

}

#endif

