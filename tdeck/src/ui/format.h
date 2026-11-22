#pragma once
#include <string>

// Value text for the settings screen. Pure C++ (no Arduino, no LovyanGFX), so the
// host tests in test/native compile it directly.
namespace ui { namespace fmt {

// A sample rate in Hz as kHz, at most three decimals, trailing zeros dropped:
// 22050 -> "22.05 kHz", 44100 -> "44.1 kHz", 16000 -> "16 kHz".
std::string khz(int hz);

// v as a percentage of max, rounded to the nearest whole percent. v is clamped to
// [0, max]: percent(128, 255) -> "50%", percent(10, 255) -> "4%", percent(60, 100) -> "60%".
std::string percent(int v, int max);

// A frame rate: fps(10) -> "10 fps".
std::string fps(int f);

// A battery level for the status bar, rounded to the nearest 5 % and kept in 0..100:
// roundPercent5(87) -> 85, roundPercent5(88) -> 90, roundPercent5(-3) -> 0, roundPercent5(104) -> 100.
int roundPercent5(int pct);
// The status-bar text for a battery level: batteryText(87) -> "85%", batteryText(100) -> "100%".
std::string batteryText(int pct);

}} // namespace ui::fmt
