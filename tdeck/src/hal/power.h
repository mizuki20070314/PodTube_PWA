#pragma once
#include <Arduino.h>

namespace power {
// Drive GPIO10 (peripheral power) HIGH first; also keep LoRa/SD CS high.
void init();
// Backlight PWM 0..255.
void setBacklight(uint8_t level);
uint8_t backlight();
// Battery percentage (0..100), smoothed.
uint8_t batteryPercent();
// Raw ADC millivolts maybe.
int batteryMv();
// True while the battery voltage says a charger is connected. The board has no
// charge-status pin, so this is a voltage heuristic (see hal/charge_detect.h).
bool isCharging();
}