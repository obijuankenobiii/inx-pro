#include "MetalioGrayMatrixExperiment.h"

#if FREEINK_DEVICE_METALIO_EINK4_PLUS

#include <Arduino.h>
#include <esp_heap_caps.h>

#include <cstring>
#include <strings.h>

#include <HalDisplay.h>

extern "C" {
#include <waveforms/my_waveform.h>
}

namespace metalio_gray_matrix {
namespace {

constexpr size_t kLineCapacity = 192;
constexpr uint8_t kLevels = 16;
constexpr uint8_t kPasses = 9;
constexpr uint8_t kPathValues = 3;

// The starter matrix is the one published with FastEPD's gray_matrix_editor.
// It is a calibration starting point only; SHOW applies it to this panel's
// EPDiy path, and RESET removes it without changing production defaults.
constexpr uint8_t kFastEpdStarter[kLevels][kPasses] = {
    {2, 2, 1, 1, 1, 1, 1, 1, 0}, {1, 1, 1, 2, 2, 2, 1, 1, 0},
    {2, 1, 1, 1, 1, 1, 1, 2, 0}, {2, 2, 2, 1, 1, 1, 1, 2, 0},
    {2, 2, 2, 2, 1, 1, 1, 2, 0}, {2, 1, 1, 1, 1, 2, 1, 2, 0},
    {2, 2, 1, 1, 1, 2, 1, 2, 0}, {2, 2, 2, 1, 1, 2, 1, 2, 0},
    {1, 1, 1, 1, 2, 2, 1, 2, 0}, {1, 1, 1, 1, 1, 1, 2, 2, 0},
    {2, 2, 1, 1, 1, 1, 2, 2, 0}, {2, 2, 2, 1, 1, 1, 2, 2, 0},
    {1, 1, 1, 1, 1, 2, 2, 2, 0}, {2, 1, 1, 1, 1, 2, 2, 2, 0},
    {2, 2, 2, 2, 2, 1, 2, 2, 0}, {2, 2, 2, 2, 2, 2, 2, 2, 0},
};

char line[kLineCapacity];
size_t lineLength = 0;
bool initialized = false;
uint8_t matrix[kLevels][MY_WAVEFORM_MATRIX_MAX_PASSES] = {};
uint8_t undoMatrix[kLevels][MY_WAVEFORM_MATRIX_MAX_PASSES] = {};
uint8_t grayPaths[kLevels][kPathValues] = {};
uint8_t undoGrayPaths[kLevels][kPathValues] = {};
bool pathsInitialized = false;
bool lastEditWasPath = false;
uint8_t* ramp = nullptr;
size_t rampBytes = 0;

void printHelp() {
  INX_SERIAL.println("[METALIO][GRAY] FastEPD-style matrix editor");
  INX_SERIAL.println("[METALIO][GRAY] rows: 0=black ... 15=white; pass: 0=neutral 1=darken 2=lighten");
  INX_SERIAL.println("[METALIO][GRAY] NATIVE | SHOW | TUNED | LIST [row] | PATHS | CODE | RESET | UNDO");
  INX_SERIAL.println("[METALIO][GRAY] EDIT <row> <0|1|2> ... (9 values)");
  INX_SERIAL.println("[METALIO][GRAY] SET <row> <pass> <0|1|2>");
  INX_SERIAL.println("[METALIO][GRAY] COPY <from> <to> | SWAP <a> <b>");
  INX_SERIAL.println("[METALIO][GRAY] PATH <row> <black> <pull> <clear> (0..64 frames)");
  INX_SERIAL.println("[METALIO][GRAY] PATHS are 16-level calibration values: 0=black ... 15=white");
  INX_SERIAL.println("[METALIO][GRAY] Commands may be prefixed with GRAY.");
}

bool parseInt(const char*& cursor, int& value) {
  while (*cursor == ' ' || *cursor == '\t' || *cursor == ',') ++cursor;
  if (*cursor == '\0') return false;
  char* end = nullptr;
  const long parsed = strtol(cursor, &end, 10);
  if (end == cursor) return false;
  value = static_cast<int>(parsed);
  cursor = end;
  return true;
}

bool tokenEquals(const char*& cursor, const char* token) {
  while (*cursor == ' ' || *cursor == '\t' || *cursor == ',') ++cursor;
  const size_t length = strlen(token);
  if (strncasecmp(cursor, token, length) != 0) return false;
  if (cursor[length] != '\0' && cursor[length] != ' ' && cursor[length] != '\t' && cursor[length] != ',') return false;
  cursor += length;
  return true;
}

bool ensureInitialized() {
  if (initialized) return true;
  memcpy(matrix, kFastEpdStarter, sizeof(kFastEpdStarter));
  memcpy(undoMatrix, matrix, sizeof(matrix));
  initialized = true;
  INX_SERIAL.println("[METALIO][GRAY] ready; type GRAY HELP");
  return true;
}

void printRow(const uint8_t row) {
  INX_SERIAL.printf("[METALIO][GRAY] row %u:", row);
  for (uint8_t pass = 0; pass < kPasses; ++pass) INX_SERIAL.printf(" %u", matrix[row][pass]);
  INX_SERIAL.println();
}

void printCode() {
  INX_SERIAL.println("const uint8_t metalioGrayMatrix[16][9] = {");
  for (uint8_t row = 0; row < kLevels; ++row) {
    INX_SERIAL.print("  {");
    for (uint8_t pass = 0; pass < kPasses; ++pass) {
      INX_SERIAL.printf("%u%s", matrix[row][pass], pass + 1 == kPasses ? "" : ", ");
    }
    INX_SERIAL.printf("}%s\n", row + 1 == kLevels ? "" : ",");
  }
  INX_SERIAL.println("};");
}

bool ensurePaths(HalDisplay& display) {
  if (pathsInitialized) return true;
  if (!display.getGray16Levels(grayPaths)) {
    INX_SERIAL.println("[METALIO][GRAY] 16-level path table is not available");
    return false;
  }
  memcpy(undoGrayPaths, grayPaths, sizeof(grayPaths));
  pathsInitialized = true;
  return true;
}

void printPaths() {
  INX_SERIAL.println("const uint8_t metalioGrayPaths[16][3] = {");
  for (uint8_t row = 0; row < kLevels; ++row) {
    INX_SERIAL.printf("  {%u, %u, %u}%s\n", grayPaths[row][0], grayPaths[row][1], grayPaths[row][2],
                      row + 1 == kLevels ? "" : ",");
  }
  INX_SERIAL.println("};");
}

void printPath(const uint8_t row) {
  INX_SERIAL.printf("[METALIO][GRAY] path %u: black=%u pull=%u clear=%u\n", row, grayPaths[row][0],
                    grayPaths[row][1], grayPaths[row][2]);
}

bool ensureRamp(HalDisplay& display) {
  const uint32_t width = display.getDisplayWidth();
  const uint32_t height = display.getDisplayHeight();
  const size_t bytes = static_cast<size_t>(width) * height / 2u;
  if (ramp && rampBytes == bytes) return true;
  if (ramp) {
    heap_caps_free(ramp);
    ramp = nullptr;
    rampBytes = 0;
  }
  ramp = static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!ramp) ramp = static_cast<uint8_t*>(heap_caps_malloc(bytes, MALLOC_CAP_8BIT));
  if (!ramp) {
    INX_SERIAL.printf("[METALIO][GRAY] ramp allocation failed bytes=%u\n", static_cast<unsigned>(bytes));
    return false;
  }
  rampBytes = bytes;
  for (uint32_t y = 0; y < height; ++y) {
    for (uint32_t x = 0; x < width; x += 2) {
      const uint8_t left = static_cast<uint8_t>((x * kLevels) / width);
      const uint8_t right = static_cast<uint8_t>(((x + 1u) * kLevels) / width);
      ramp[(static_cast<size_t>(y) * width + x) / 2u] = static_cast<uint8_t>((left << 4) | right);
    }
  }
  return true;
}

bool cleanPanelToWhite(HalDisplay& display) {
  display.finishPendingRefresh();

  // The experimental matrix intentionally has neutral rows, so it cannot
  // guarantee removal of ink left by a previous book page. Establish the
  // baseline with the production waveform before measuring anything.
  my_waveform_matrix_reset();
  display.clearScreen(0xFF);
  INX_SERIAL.println("[METALIO][GRAY] cleaning panel to white before ramp");
  display.displayBuffer(HalDisplay::FULL_REFRESH);
  display.finishPendingRefresh();
  return true;
}

bool showNativeRamp(HalDisplay& display) {
  display.setGray16Levels(nullptr);
  cleanPanelToWhite(display);
  if (!ensureRamp(display)) return false;
  INX_SERIAL.println("[METALIO][GRAY] showing 16-step ramp with production waveform; left=white, right=darkest");
  const bool shown = display.displayGray16Image(ramp, true, false);
  INX_SERIAL.printf("[METALIO][GRAY] NATIVE result=%d\n", shown ? 1 : 0);
  return shown;
}

bool showMatrix(HalDisplay& display) {
  display.setGray16Levels(nullptr);
  cleanPanelToWhite(display);

  if (!my_waveform_matrix_set(matrix, kPasses)) {
    INX_SERIAL.println("[METALIO][GRAY] matrix rejected; panel waveform unchanged");
    return false;
  }
  // The matrix uses EPDiy native gray ordering. Keep the production
  // image-to-ink curve for the ramp; only the drive sequence is experimental.
  display.setGray16Levels(nullptr);
  if (!ensureRamp(display)) return false;
  INX_SERIAL.println("[METALIO][GRAY] showing 16-step ramp; left=white, right=darkest");
  const bool shown = display.displayGray16Image(ramp, true, false);
  INX_SERIAL.printf("[METALIO][GRAY] SHOW result=%d passes=%u\n", shown ? 1 : 0, kPasses);
  return shown;
}

bool showTunedRamp(HalDisplay& display) {
  if (!ensurePaths(display)) return false;
  display.setGray16Levels(nullptr);
  cleanPanelToWhite(display);
  if (!display.setGray16Levels(grayPaths)) {
    INX_SERIAL.println("[METALIO][GRAY] tuned path table rejected; production levels restored");
    display.setGray16Levels(nullptr);
    return false;
  }
  if (!ensureRamp(display)) return false;
  INX_SERIAL.println("[METALIO][GRAY] showing 16-step ramp with tuned level paths; left=white, right=darkest");
  const bool shown = display.displayGray16Image(ramp, true, false);
  INX_SERIAL.printf("[METALIO][GRAY] TUNED result=%d\n", shown ? 1 : 0);
  return shown;
}

bool execute(char* command, HalDisplay& display) {
  const char* cursor = command;
  tokenEquals(cursor, "GRAY");
  if (tokenEquals(cursor, "HELP")) {
    printHelp();
    return true;
  }
  if (tokenEquals(cursor, "NATIVE") || tokenEquals(cursor, "BASELINE")) return showNativeRamp(display);
  if (tokenEquals(cursor, "SHOW") || tokenEquals(cursor, "IMAGE")) return showMatrix(display);
  if (tokenEquals(cursor, "TUNED")) return showTunedRamp(display);
  if (tokenEquals(cursor, "PATHS")) {
    if (!ensurePaths(display)) return false;
    printPaths();
    return true;
  }
  if (tokenEquals(cursor, "CODE")) {
    printCode();
    return true;
  }
  if (tokenEquals(cursor, "LIST")) {
    int row;
    if (!parseInt(cursor, row)) {
      for (uint8_t i = 0; i < kLevels; ++i) printRow(i);
      return true;
    }
    if (row < 0 || row >= kLevels) {
      INX_SERIAL.println("[METALIO][GRAY] row must be 0..15");
      return false;
    }
    printRow(static_cast<uint8_t>(row));
    return true;
  }
  if (tokenEquals(cursor, "RESET")) {
    my_waveform_matrix_reset();
    display.setGray16Levels(nullptr);
    lastEditWasPath = false;
    INX_SERIAL.println("[METALIO][GRAY] matrix disabled; production waveform restored");
    return true;
  }
  if (tokenEquals(cursor, "RELOAD")) {
    memcpy(matrix, kFastEpdStarter, sizeof(kFastEpdStarter));
    INX_SERIAL.println("[METALIO][GRAY] starter matrix reloaded");
    return showMatrix(display);
  }
  if (tokenEquals(cursor, "UNDO")) {
    if (lastEditWasPath) {
      if (!ensurePaths(display)) return false;
      uint8_t current[kLevels][kPathValues];
      memcpy(current, grayPaths, sizeof(current));
      memcpy(grayPaths, undoGrayPaths, sizeof(grayPaths));
      memcpy(undoGrayPaths, current, sizeof(undoGrayPaths));
      for (uint8_t row = 0; row < kLevels; ++row) printPath(row);
      return showTunedRamp(display);
    }
    uint8_t current[kLevels][MY_WAVEFORM_MATRIX_MAX_PASSES];
    memcpy(current, matrix, sizeof(current));
    memcpy(matrix, undoMatrix, sizeof(matrix));
    memcpy(undoMatrix, current, sizeof(undoMatrix));
    return showMatrix(display);
  }
  if (tokenEquals(cursor, "PATH")) {
    int row, black, pull, clear;
    if (!ensurePaths(display) || !parseInt(cursor, row) || !parseInt(cursor, black) || !parseInt(cursor, pull) ||
        !parseInt(cursor, clear) || row < 0 || row >= kLevels || black < 0 || black > 64 || pull < 0 || pull > 64 ||
        clear < 0 || clear > 64) {
      INX_SERIAL.println("[METALIO][GRAY] usage: GRAY PATH <row 0..15> <black> <pull> <clear>, each 0..64");
      return false;
    }
    memcpy(undoGrayPaths, grayPaths, sizeof(grayPaths));
    grayPaths[row][0] = static_cast<uint8_t>(black);
    grayPaths[row][1] = static_cast<uint8_t>(pull);
    grayPaths[row][2] = static_cast<uint8_t>(clear);
    lastEditWasPath = true;
    printPath(static_cast<uint8_t>(row));
    printPaths();
    return showTunedRamp(display);
  }
  if (tokenEquals(cursor, "EDIT")) {
    int row;
    if (!parseInt(cursor, row) || row < 0 || row >= kLevels) {
      INX_SERIAL.println("[METALIO][GRAY] usage: GRAY EDIT <row 0..15> <9 values 0..2>");
      return false;
    }
    uint8_t values[kPasses];
    for (uint8_t pass = 0; pass < kPasses; ++pass) {
      int value;
      if (!parseInt(cursor, value) || value < 0 || value > 2) {
        INX_SERIAL.println("[METALIO][GRAY] EDIT needs exactly 9 values, each 0, 1, or 2");
        return false;
      }
      values[pass] = static_cast<uint8_t>(value);
    }
    memcpy(undoMatrix, matrix, sizeof(matrix));
    memcpy(matrix[row], values, kPasses);
    printRow(static_cast<uint8_t>(row));
    return showMatrix(display);
  }
  if (tokenEquals(cursor, "SET")) {
    int row, pass, value;
    if (!parseInt(cursor, row) || !parseInt(cursor, pass) || !parseInt(cursor, value) || row < 0 || row >= kLevels ||
        pass < 0 || pass >= kPasses || value < 0 || value > 2) {
      INX_SERIAL.println("[METALIO][GRAY] usage: GRAY SET <row 0..15> <pass 0..8> <0|1|2>");
      return false;
    }
    memcpy(undoMatrix, matrix, sizeof(matrix));
    matrix[row][pass] = static_cast<uint8_t>(value);
    return showMatrix(display);
  }
  bool swap = false;
  bool copyOrSwap = false;
  if (tokenEquals(cursor, "SWAP")) {
    swap = true;
    copyOrSwap = true;
  } else if (tokenEquals(cursor, "COPY")) {
    copyOrSwap = true;
  }
  if (copyOrSwap) {
    int from, to;
    if (!parseInt(cursor, from) || !parseInt(cursor, to) || from < 0 || from >= kLevels || to < 0 || to >= kLevels) {
      INX_SERIAL.println("[METALIO][GRAY] usage: GRAY COPY|SWAP <row 0..15> <row 0..15>");
      return false;
    }
    memcpy(undoMatrix, matrix, sizeof(matrix));
    if (swap) {
      uint8_t temp[kPasses];
      memcpy(temp, matrix[from], kPasses);
      memcpy(matrix[from], matrix[to], kPasses);
      memcpy(matrix[to], temp, kPasses);
    } else {
      memcpy(matrix[to], matrix[from], kPasses);
    }
    return showMatrix(display);
  }
  INX_SERIAL.printf("[METALIO][GRAY] unknown command: %s\n", command);
  printHelp();
  return false;
}

}  // namespace

bool poll(HalDisplay& display) {
  if (!ensureInitialized()) return false;
  bool executed = false;
  while (INX_SERIAL.available()) {
    const int value = INX_SERIAL.read();
    if (value == '\n' || value == '\r') {
      if (lineLength == 0) continue;
      line[lineLength] = '\0';
      executed = true;
      execute(line, display);
      lineLength = 0;
      continue;
    }
    if (lineLength + 1 < kLineCapacity) line[lineLength++] = static_cast<char>(value);
  }
  return executed;
}

}  // namespace metalio_gray_matrix

#else

namespace metalio_gray_matrix {
bool poll(HalDisplay&) { return false; }
}

#endif
