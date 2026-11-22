#include "hal/sdcard.h"
#include "hal/display.h"
#include "hal/board.h"
#include <SD.h>
#include <SPI.h>
#include <Arduino.h>

namespace {
bool g_mounted = false;
}

namespace sdcard {
bool mount() {
  display::busLock();
  SPI.begin(board::SPI_SCK, board::SPI_MISO, board::SPI_MOSI, board::SD_CS);
  bool ok = SD.begin(board::SD_CS, SPI);
  display::busUnlock();
  g_mounted = ok;
  return ok;
}
void unmount() {
  display::busLock();
  SD.end();
  display::busUnlock();
  g_mounted = false;
}
bool mounted() { return g_mounted && SD.cardType() != CARD_NONE; }
uint64_t freeBytes() {
  if (!mounted()) return 0;
  // SD library doesn't expose free easily; use total - used via... not available.
  // Return 0 placeholder (free space query unverified).
  return 0;
}
uint64_t totalBytes() {
  if (!mounted()) return 0;
  return (uint64_t)SD.totalBytes();
}
} // namespace sdcard