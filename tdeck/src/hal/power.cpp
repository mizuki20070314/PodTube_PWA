#include "power.h"
#include "board.h"
#include "charge_detect.h"
#include "core/log.h"
#include <Arduino.h>
#include "core/log.h"

namespace {
uint8_t g_backlight = 128;
uint8_t g_battery = 100;
int g_batt_mv = 3700;
bool g_batt_seeded = false;   // the first reading seeds the smoothing (no 3700 mV warm-up)
bool g_inited = false;
charge_detect::Detector g_charge;
}

namespace power {
void init() {
  // Peripheral power FIRST (the display's own init() repeats this with a
  // 500 ms settle delay, which is what the panel actually needs).
  pinMode(board::PERIPH_POWER, OUTPUT);
  digitalWrite(board::PERIPH_POWER, HIGH);
  // Keep unused CS high.
  pinMode(board::LORA_CS, OUTPUT);
  digitalWrite(board::LORA_CS, HIGH);
  pinMode(board::SD_CS, OUTPUT);
  digitalWrite(board::SD_CS, HIGH);

  // GPIO42 must NOT be touched here: the LCD's Light_PWM (channel 7, 44.1 kHz)
  // is the single LEDC owner. The old ledcAttach(LCD_BL,5000,8) fought it.
  LOGI("power: periph=1 bl=%d ledc=%d", board::LCD_BL, 0);

  // Battery ADC (GPIO4, divider x2).
  // On Arduino-ESP32 3.x analogReadMilliVolts() calibrates using the GLOBAL
  // attenuation, not a per-pin override. analogSetPinAttenuation() called
  // before the first read is ignored ("Pin is not configured as analog
  // channel") and leaves the divider reading wrong (pct -> 0 -> red pill).
  // ADC_11db (value 3) is IDF's ADC_ATTEN_DB_12: full 0..~3.9 V range, which
  // covers the ~2.1 V the divider presents at 4.2 V battery / USB VBUS.
  analogReadResolution(12);
  analogSetAttenuation(ADC_11db);
  g_inited = true;
}

void setBacklight(uint8_t level) {
  // Store only. The value is applied by main.cpp after display::init() via
  // display::setBrightness() -> g_lcd.setBrightness() -> Light_PWM ch7.
  g_backlight = level;
}

uint8_t backlight() { return g_backlight; }

int batteryMv() { return g_batt_mv; }
bool isCharging() { return g_charge.charging(); }

uint8_t batteryPercent() {
  if (!g_inited) return g_battery;
  int raw = analogReadMilliVolts(board::BATTERY_ADC);
  if (raw < 0) raw = 0;
  int mv = raw * 2; // divider halves the battery/VBUS voltage
  g_batt_mv = g_batt_seeded ? (g_batt_mv * 3 + mv) / 4 : mv; // smooth
  g_batt_seeded = true;
  g_charge.update(g_batt_mv, millis());
  int pct = (g_batt_mv - 3300) * 100 / (4200 - 3300);
  if (g_batt_mv > 4350) pct = 100; // USB VBUS present -> treat as full/charging
  if (pct < 0) pct = 0;
  if (pct > 100) pct = 100;
  g_battery = (uint8_t)pct;
  // Throttled so the conductor can verify the divider on-device without
  // flooding the log (this is called from both status-bar draw paths).
  static uint32_t lastLog = 0;
  if (millis() - lastLog > 10000) {
    lastLog = millis();
    LOGI("battery: raw=%dmV doubled=%dmV pct=%u charging=%d", raw, g_batt_mv, g_battery,
         (int)g_charge.charging());
  }
  return g_battery;
}
} // namespace power
