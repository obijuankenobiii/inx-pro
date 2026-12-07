// EEGO A4's grayscale code mapping.
//
// UC8279C grayscale transitions are selected by the FreeInk driver. The app
// still needs the four logical image levels for dithering and text rendering;
// keep that mapping local to this HAL so no other panel's tone table leaks into
// the EEGO build.

#include <cstdint>

const uint8_t* grayscaleCodeTable() {
  static constexpr uint8_t kTable[4] = {
      0b11,  // white
      0b01,  // dark gray
      0b10,  // light gray
      0b00,  // black
  };
  return kTable;
}

uint8_t mapQualityGray2Level(const uint8_t level) { return grayscaleCodeTable()[level & 3u]; }

const uint8_t* mediumTextCodeTable() { return grayscaleCodeTable(); }

int applyDeviceToneCurve(const int gray) { return gray; }

