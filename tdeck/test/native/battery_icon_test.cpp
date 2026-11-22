#include "test.h"
#include "ui/battery_icon.h"
#include "core/colours.h"
#include <cstdint>

namespace {
constexpr uint16_t kUnset = 0x5555;

// Records what the icon draws, pixel by pixel, on a 320 x 240 screen.
struct Canvas {
  uint16_t px[240][320];
  Canvas() {
    for (auto& row : px)
      for (auto& p : row) p = kUnset;
  }
  void fillRect(int x, int y, int w, int h, uint16_t c) {
    for (int j = y; j < y + h; ++j)
      for (int i = x; i < x + w; ++i)
        if (i >= 0 && i < 320 && j >= 0 && j < 240) px[j][i] = c;
  }
  void drawRect(int x, int y, int w, int h, uint16_t c) {
    fillRect(x, y, w, 1, c);
    fillRect(x, y + h - 1, w, 1, c);
    fillRect(x, y, 1, h, c);
    fillRect(x + w - 1, y, 1, h, c);
  }
  uint16_t at(int x, int y) const { return px[y][x]; }
  int count(uint16_t c) const {
    int n = 0;
    for (const auto& row : px)
      for (uint16_t p : row) n += (p == c);
    return n;
  }
};
} // namespace

TEST(battery_geometry_keeps_place_and_size) {
  ASSERT_EQ(battery_icon::kX, 280);
  ASSERT_EQ(battery_icon::kY, 2);
  ASSERT_EQ(battery_icon::kW, 24);
  ASSERT_EQ(battery_icon::kH, 12);
  ASSERT_EQ(battery_icon::kInnerX, 281);
  ASSERT_EQ(battery_icon::kInnerY, 3);
  ASSERT_EQ(battery_icon::kInnerW, 22);
  ASSERT_EQ(battery_icon::kInnerH, 10);
}

TEST(battery_bolt_is_inside_the_body_and_centred) {
  int minx = 1000, maxx = -1, miny = 1000, maxy = -1;
  bool dy_seen[battery_icon::kBoltH] = {false};
  for (const auto& s : battery_icon::kBolt) {
    ASSERT_TRUE(s.dy >= 0 && s.dy < battery_icon::kBoltH);
    ASSERT_TRUE(!dy_seen[s.dy]);  // one span per row
    dy_seen[s.dy] = true;
    ASSERT_TRUE(s.x0 >= 0 && s.x0 <= s.x1 && s.x1 < battery_icon::kBoltW);
    const int y = battery_icon::kBoltY + s.dy;
    const int xa = battery_icon::kBoltX + s.x0;
    const int xb = battery_icon::kBoltX + s.x1;
    ASSERT_TRUE(xa >= battery_icon::kInnerX);
    ASSERT_TRUE(xb < battery_icon::kInnerX + battery_icon::kInnerW);
    ASSERT_TRUE(y >= battery_icon::kInnerY);
    ASSERT_TRUE(y < battery_icon::kInnerY + battery_icon::kInnerH);
    if (xa < minx) minx = xa;
    if (xb > maxx) maxx = xb;
    if (y < miny) miny = y;
    if (y > maxy) maxy = y;
  }
  for (int r = 0; r < battery_icon::kBoltH; ++r) ASSERT_TRUE(dy_seen[r]);
  // Bounding box centre equals the body's inside centre (compared doubled, to stay integer).
  ASSERT_EQ(minx + maxx, 2 * battery_icon::kInnerX + battery_icon::kInnerW - 1);
  ASSERT_EQ(miny + maxy, 2 * battery_icon::kInnerY + battery_icon::kInnerH - 1);
}

TEST(battery_fill_width_levels) {
  ASSERT_EQ(battery_icon::fillWidth(0), 0);
  ASSERT_EQ(battery_icon::fillWidth(-5), 0);
  ASSERT_EQ(battery_icon::fillWidth(15), 3);
  ASSERT_EQ(battery_icon::fillWidth(50), 11);
  ASSERT_EQ(battery_icon::fillWidth(100), 22);
  ASSERT_EQ(battery_icon::fillWidth(120), 22);
}

TEST(battery_not_charging_is_monochrome) {
  Canvas c;
  battery_icon::draw(c, 50, false);
  ASSERT_EQ(c.at(280, 5), colours::WHITE);  // outline
  ASSERT_EQ(c.at(303, 5), colours::WHITE);
  ASSERT_EQ(c.at(305, 7), colours::WHITE);  // terminal
  ASSERT_EQ(c.at(281, 5), colours::WHITE);  // fill starts at the inside left edge
  ASSERT_EQ(c.at(291, 5), colours::WHITE);  // 11 px fill: x 281..291
  ASSERT_EQ(c.at(292, 5), colours::BLACK);  // empty part
  ASSERT_EQ(c.count(colours::CHARGE), 0);
  ASSERT_EQ(c.count(colours::ACCENT), 0);   // no red at any level
}

TEST(battery_low_level_is_still_white) {
  Canvas c;
  battery_icon::draw(c, 10, false);         // 2 px fill
  ASSERT_EQ(c.at(282, 5), colours::WHITE);
  ASSERT_EQ(c.at(283, 5), colours::BLACK);
  ASSERT_EQ(c.count(colours::ACCENT), 0);
  ASSERT_EQ(c.count(colours::CHARGE), 0);
}

TEST(battery_charging_bolt_splits_at_the_fill_end) {
  Canvas c;
  battery_icon::draw(c, 50, true);          // fill 11 px: x 281..291, bolt origin (289, 4)
  ASSERT_EQ(c.at(280, 5), colours::CHARGE); // outline
  ASSERT_EQ(c.at(281, 5), colours::CHARGE); // fill
  ASSERT_EQ(c.at(300, 8), colours::BLACK);  // empty part away from the bolt
  // Row y=7 holds the bolt at x 290..293. Left of x=292 it lies on the fill: black.
  ASSERT_EQ(c.at(290, 7), colours::BLACK);
  ASSERT_EQ(c.at(291, 7), colours::BLACK);
  ASSERT_EQ(c.at(292, 7), colours::CHARGE);
  ASSERT_EQ(c.at(293, 7), colours::CHARGE);
  ASSERT_EQ(c.count(colours::WHITE), 0);    // no white when charging
}

TEST(battery_charging_empty_shows_the_bolt_in_yellow_green) {
  Canvas c;
  battery_icon::draw(c, 0, true);
  ASSERT_EQ(c.at(289, 11), colours::CHARGE);  // bottom tip of the bolt on the empty part
  ASSERT_EQ(c.at(290, 11), colours::CHARGE);
  ASSERT_EQ(c.count(colours::BLACK) > 0, true);
}

TEST(battery_every_bolt_pixel_is_drawn) {
  Canvas c;
  battery_icon::draw(c, 100, true);           // fill covers the whole inside: bolt is black
  for (const auto& s : battery_icon::kBolt) {
    const int y = battery_icon::kBoltY + s.dy;
    for (int x = battery_icon::kBoltX + s.x0; x <= battery_icon::kBoltX + s.x1; ++x) {
      ASSERT_EQ(c.at(x, y), colours::BLACK);
    }
  }
  // Nothing outside the outline is touched except the terminal.
  ASSERT_EQ(c.at(279, 8), kUnset);
  ASSERT_EQ(c.at(307, 8), kUnset);
}
