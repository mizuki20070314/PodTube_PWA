#include "test.h"
#include "core/colours.h"
#include <cstdio>

// The firmware colour table lives in a portable header (no Arduino/LGFX),
// so the host test verifies every RGB888 -> RGB565 conversion numerically.
TEST(theme_palette) {
  printf("theme colour table (intended RGB888 -> RGB565):\n");
  for (size_t i = 0; i < colours::kTableCount; ++i) {
    const colours::Spec& s = colours::kTable[i];
    uint16_t v = s.value();
    printf("  %-9s #%02x%02x%02x -> 0x%04X\n", s.name, s.r, s.g, s.b, v);
    ASSERT_EQ(v, colours::rgb565(s.r, s.g, s.b));
  }
}

TEST(theme_contract) {
  // DESIGN.md §7 values, converted once through colours::rgb565.
  ASSERT_EQ(colours::BG,     0x0861);  // #0f0f0f -> dark, NOT 0x0F0F (green)
  ASSERT_EQ(colours::BG2,    0x18C3);  // #181818
  ASSERT_EQ(colours::SURFACE,0x18C3);  // #1a1a1a (same 565 bucket)
  ASSERT_EQ(colours::TEXT,   0xF79E);  // #f1f1f1 -> near white
  ASSERT_EQ(colours::META,   0xAD55);  // #aaaaaa -> mid grey
  ASSERT_EQ(colours::ACCENT, 0xF800);  // #ff0000 -> red
  ASSERT_EQ(colours::SUCCESS,0x07E0);  // #00ff00 -> green
  ASSERT_EQ(colours::WARN,   0xFE60);  // #ffcc00 -> amber (not pure yellow)
  ASSERT_EQ(colours::WHITE,  0xFFFF);
  ASSERT_EQ(colours::BLACK,  0x0000);
  ASSERT_TRUE(colours::BG != 0x0F0F);
  ASSERT_TRUE(colours::FOCUS != 0xF81F); // focus highlight is never magenta
  ASSERT_EQ(colours::CHARGE, 0x9E66);    // #9acd32 yellow-green (battery charging)
}
