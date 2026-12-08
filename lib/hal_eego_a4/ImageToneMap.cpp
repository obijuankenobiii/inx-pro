// EEGO A4's grayscale code mapping.
//
// UC8279C grayscale transitions are selected by the FreeInk driver. The app
// still needs the four logical image levels for dithering and text rendering;
// keep that mapping local to this HAL so no other panel's tone table leaks into
// the EEGO build.

#include <cstdint>

const uint8_t* grayscaleCodeTable() {
  // Overlay text codes: 00=hold/base, 11=dark, 01=light, 00=black/base.
  static constexpr uint8_t kOverlayTable[4] = {
      0b00,
      0b11,
      0b01,
      0b00,
  };
  return kOverlayTable;
}

uint8_t mapQualityGray2Level(const uint8_t level) {
  // Absolute four-gray images use the UC8279C's direct plane order, not the
  // overlay text codes above.
  static constexpr uint8_t kAbsoluteImageTable[4] = {
      0b11,
      0b01,
      0b10,
      0b00,
  };
  return kAbsoluteImageTable[level & 3u];
}

const uint8_t* mediumTextCodeTable() { return grayscaleCodeTable(); }

int applyDeviceToneCurve(const int gray) { return gray; }

