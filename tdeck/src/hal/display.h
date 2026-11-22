#pragma once
#include <LovyanGFX.hpp>
#include "board.h"

// ---- RGB565 byte order (read before touching any pushImage) ---------------------
//   "native"  : a 16-bit colour as the ESP32 holds it in memory (little-endian,
//               low byte first). JPEGDEC output (RGB565_LITTLE_ENDIAN) and the
//               thumbnail cache are native.
//   "swap565" : the same colour with its two bytes swapped (high byte first), which
//               is the order the ST7789 wants on the SPI wire.
//
//   * The LGFX_Sprite back buffer (display::buffer(), 320x240, PSRAM) stores SWAP565.
//     Verified on the board: the theme background 0x0861 is stored as bytes 08 61.
//   * The panel wire is swap565 too, so a sprite row goes to the panel by DMA with no
//     conversion: pass it as (const lgfx::swap565_t*). display::init() checks this
//     on the board and logs the result.
//   * Native pixel data (JPEG output) is passed as (const lgfx::rgb565_t*). LGFX
//     converts it to what the destination stores. Passing native data as swap565_t
//     gives the wrong colours, and so does passing sprite rows as rgb565_t to the
//     panel with the no-conversion path.
//   * Never cast getBuffer() to a pixel type for pushImage: that skips the conversion.
//
inline constexpr const char* kSpritePixelFormat = "swap565 (big-endian bytes)";
inline constexpr const char* kPanelPixelFormat  = "swap565 wire";

namespace display {
// Layout of the 320x240 screen while the player owns it: top and bottom bands are the
// HUD, the picture is in between.
inline constexpr int kVideoY = 30;        // picture rows 30..209
inline constexpr int kVideoH = 180;
inline constexpr int kBottomBandY = 210;  // HUD rows 210..239
inline constexpr int kBandH = 30;

// Initialize LCD (power rail + 500 ms settle + LGFX init). Call after power::init().
void init();
// The LGFX device.
lgfx::LGFX_Device& device();
// Full-screen 320x240 PSRAM back buffer that screens render into (swap565 storage).
lgfx::LGFX_Sprite& buffer();
// Dirty tracking for the back buffer.
bool isDirty();
void markDirty();
void clearDirty();
// Push back buffer to LCD if dirty.
void pushIfDirty();
// Force push.
void push();
// Push only the rectangle (x, y, w, h) of the back buffer (a small redraw, e.g. the busy
// spinner). Not used while the video owns the panel: the caller checks that.
void pushRect(int x, int y, int w, int h);
// Shared SPI bus lock: the LCD and the SD card share SPI2. Hold it for every panel
// transfer (including each DMA transfer, until it has completed).
void busLock();
void busUnlock();
// Brightness 0..255. Single LEDC path: the panel's Light_PWM (ch7).
void setBrightness(uint8_t v);

// ---- Video path (player). Callers hold busLock() around a frame. -----------------
// One panel transaction per frame: videoBegin() ... videoEnd(). Between them,
// JPEG blocks are drawn into the sprite and bands are sent by DMA with videoPushRows().
void videoBegin();
void videoEnd();                  // waits for the last DMA, then closes the transaction
void videoWaitDMA();              // waits until no DMA is in flight
void videoClip(int x, int y, int w, int h);   // limit sprite writes (JPEG callbacks)
void videoUnclip();
// Draw native RGB565 pixels into the sprite. asSwap=true treats them as swap565 (A/B
// test of the old wrong-tone path); the default is the correct conversion.
void videoDraw(int x, int y, int w, int h, const uint16_t* native, bool asSwap);
void videoClear(int x, int y, int w, int h, uint16_t colour);   // sprite fill
// True when the sprite stores swap565 (checked in init()). Then the JPEG decoder can output
// big-endian RGB565 (RGB565_BIG_ENDIAN) and its rows are copied into the sprite unchanged.
bool spriteIsSwap();
// Copies swap565 pixels into the sprite at (x, y): w x h pixels, srcStride pixels per source
// row. Clipped to the sprite. Used by the player (no per-pixel conversion). Does nothing unless
// spriteIsSwap().
void videoBlitSwap(int x, int y, int w, int h, const uint16_t* swapSrc, int srcStride);
// Send sprite rows [y, y+rows) to the panel by DMA. Waits for the previous DMA first,
// returns when this one is queued (it reads the sprite until videoWaitDMA()).
void videoPushRows(int y, int rows);

#if DISPLAY_SELF_TEST
// Temporary bring-up test: direct fillScreen RED/GREEN/BLUE/WHITE, 800 ms each.
void selfTest();
#endif

// Wild-write detection: g_canaryBefore/g_canaryAfter in display.cpp bracket the
// static LGFX globals (g_lcd / g_buf). Filled in init(). A zero/garbage word in
// either array means something wrote outside its buffer into .bss near the LCD
// objects -- exactly the failure mode of the Bus_SPI::wait_spi() LoadProhibited
// crash (EXCVADDR 0x1c == NULL + offset of Bus_SPI::_spi_cmd_reg).
bool canariesOk();
// Emit one LOGE line per corrupted canary word (index + expected/got).
void logCanaryCorruption();
}
