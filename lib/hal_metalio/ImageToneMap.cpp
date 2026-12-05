/**
 * Metalio E-Ink4 Plus image tone mapping.
 *
 * EPDiy draws the page as a black/white base and overlays the two selector
 * planes for the image tones.  00 keeps the white/base tone, 01 is dark gray,
 * 10 is light gray, and 11 is true black.  Keeping black distinct from white
 * is required for the high-quality image pass, whose base intentionally omits
 * the image pixels.
 */

#include <cstdint>

const uint8_t* grayscaleCodeTable() {
  static constexpr uint8_t kEpdiy[4] = {
      0b00,  // white/base
      0b01,  // dark gray
      0b10,  // light gray
      0b11,  // black
  };
  return kEpdiy;
}

uint8_t mapQualityGray2Level(const uint8_t level) { return grayscaleCodeTable()[level & 3u]; }

const uint8_t* mediumTextCodeTable() { return grayscaleCodeTable(); }

int applyDeviceToneCurve(const int gray) { return gray; }
