#pragma once
// Temporary hardware bring-up aid: after display::init(), fill the panel
// directly with RED/GREEN/BLUE/WHITE (800 ms each) and timestamp each step.
// Set to 0 to compile the self-test out of the firmware entirely.
#define DISPLAY_SELF_TEST 0

// Hardware pin map for LilyGO T-Deck Plus (DESIGN.md §1).
// All pin numbers are GPIO numbers on the ESP32-S3.

namespace board {
// Peripheral power rail (drive HIGH first in setup()).
constexpr int PERIPH_POWER = 10;
// LoRa SX1262 CS (keep HIGH, unused).
constexpr int LORA_CS = 9;
// SD card CS (shared SPI bus; keep HIGH when unused).
constexpr int SD_CS = 39;
// LCD backlight PWM.
constexpr int LCD_BL = 42;

// LCD ST7789 over SPI2 (shared with SD).
constexpr int SPI_SCK = 40;
constexpr int SPI_MOSI = 41;
constexpr int SPI_MISO = 38;
constexpr int LCD_CS = 12;
constexpr int LCD_DC = 11;
// RST: none (no reset pin).
constexpr int LCD_RST = -1;

// I2C (bit-bang style bus, SDA 18 / SCL 8).
constexpr int I2C_SDA = 18;
constexpr int I2C_SCL = 8;
// I2C addresses.
constexpr uint8_t KBD_ADDR = 0x55;
constexpr uint8_t TOUCH_ADDR = 0x5D; // or 0x14
constexpr uint8_t MIC_ADDR = 0x40;

// Keyboard interrupt (polled protocol; INT line present but unused).
constexpr int KBD_INT = 46;

// Trackball (active low).
constexpr int TB_UP = 3;
constexpr int TB_DOWN = 15;
constexpr int TB_LEFT = 1;
constexpr int TB_RIGHT = 2;
constexpr int TB_CLICK = 0;

// Touch GT911 interrupt.
constexpr int TOUCH_INT = 16;

// Speaker MAX98357A over I2S0.
constexpr int I2S_BCK = 7;
constexpr int I2S_WS = 5;
constexpr int I2S_DOUT = 6;

// Battery ADC (divider x2).
constexpr int BATTERY_ADC = 4;

// Display geometry.
constexpr int LCD_W = 320;
constexpr int LCD_H = 240;
constexpr uint32_t SPI_LCD_FREQ = 40000000; // 40 MHz write (constant)
} // namespace board