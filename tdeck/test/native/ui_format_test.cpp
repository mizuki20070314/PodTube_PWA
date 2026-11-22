#include "test.h"
#include "ui/format.h"

TEST(ui_format_khz) {
  ASSERT_STR_EQ(ui::fmt::khz(22050), "22.05 kHz");
  ASSERT_STR_EQ(ui::fmt::khz(44100), "44.1 kHz");
  ASSERT_STR_EQ(ui::fmt::khz(16000), "16 kHz");
  ASSERT_STR_EQ(ui::fmt::khz(32000), "32 kHz");
  ASSERT_STR_EQ(ui::fmt::khz(8000), "8 kHz");
  ASSERT_STR_EQ(ui::fmt::khz(22055), "22.055 kHz");
  ASSERT_STR_EQ(ui::fmt::khz(-1), "0 kHz");
}

TEST(ui_format_percent) {
  ASSERT_STR_EQ(ui::fmt::percent(0, 255), "0%");
  ASSERT_STR_EQ(ui::fmt::percent(10, 255), "4%");     // 3.92 rounds to 4
  ASSERT_STR_EQ(ui::fmt::percent(128, 255), "50%");   // 50.2
  ASSERT_STR_EQ(ui::fmt::percent(255, 255), "100%");
  ASSERT_STR_EQ(ui::fmt::percent(60, 100), "60%");
  ASSERT_STR_EQ(ui::fmt::percent(300, 255), "100%");  // clamped to max
  ASSERT_STR_EQ(ui::fmt::percent(-5, 100), "0%");     // clamped to 0
  ASSERT_STR_EQ(ui::fmt::percent(5, 0), "0%");        // no division by zero
}

TEST(ui_format_fps) {
  ASSERT_STR_EQ(ui::fmt::fps(10), "10 fps");
  ASSERT_STR_EQ(ui::fmt::fps(5), "5 fps");
}

TEST(ui_format_battery_rounds_to_five) {
  ASSERT_EQ(ui::fmt::roundPercent5(0), 0);
  ASSERT_EQ(ui::fmt::roundPercent5(2), 0);      // 2 is nearer 0 than 5
  ASSERT_EQ(ui::fmt::roundPercent5(3), 5);
  ASSERT_EQ(ui::fmt::roundPercent5(87), 85);
  ASSERT_EQ(ui::fmt::roundPercent5(88), 90);
  ASSERT_EQ(ui::fmt::roundPercent5(97), 95);
  ASSERT_EQ(ui::fmt::roundPercent5(98), 100);
  ASSERT_EQ(ui::fmt::roundPercent5(100), 100);
  ASSERT_EQ(ui::fmt::roundPercent5(-3), 0);     // clamped
  ASSERT_EQ(ui::fmt::roundPercent5(-40), 0);
  ASSERT_EQ(ui::fmt::roundPercent5(104), 100);  // clamped
}

TEST(ui_format_battery_text) {
  ASSERT_STR_EQ(ui::fmt::batteryText(87), "85%");
  ASSERT_STR_EQ(ui::fmt::batteryText(88), "90%");
  ASSERT_STR_EQ(ui::fmt::batteryText(100), "100%");
  ASSERT_STR_EQ(ui::fmt::batteryText(1), "0%");
  ASSERT_STR_EQ(ui::fmt::batteryText(-9), "0%");
}
