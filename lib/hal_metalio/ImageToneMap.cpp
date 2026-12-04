/**
 * Metalio E-Ink4 Plus image tone mapping.
 *
 * EPDiy draws the page as a black/white base and overlays the two selector
 * planes for the middle tones.  00 therefore keeps the base, 01 is dark gray,
 * and 10 is light gray.  White and black both remain on the base path.
 */

#include <cstdint>

const uint8_t* grayscaleCodeTable() {
  static constexpr uint8_t kEpdiy[4] = {
      0b00,  // white/base
      0b01,  // dark gray
      0b10,  // light gray
      0b00,  // black/base
  };
  return kEpdiy;
}

uint8_t mapQualityGray2Level(const uint8_t level) { return grayscaleCodeTable()[level & 3u]; }

const uint8_t* mediumTextCodeTable() { return grayscaleCodeTable(); }

int applyDeviceToneCurve(const int gray) { return gray; }
