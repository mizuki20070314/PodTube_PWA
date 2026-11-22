#include "test.h"
#include "ui/spinner.h"
#include "core/colours.h"

TEST(spinner_ring_is_eight_dots_on_a_circle) {
  using namespace ui::spinner;
  for (int k = 0; k < kDots; ++k) {
    const int d2 = kDx[k] * kDx[k] + kDy[k] * kDy[k];
    ASSERT_TRUE(d2 >= kRingR * kRingR - 1 && d2 <= kRingR * kRingR + 1);  // radius 7, +-1 px
  }
  for (int k = 0; k < kDots / 2; ++k) {   // opposite dots are mirror images
    ASSERT_EQ(kDx[k], -kDx[k + kDots / 2]);
    ASSERT_EQ(kDy[k], -kDy[k + kDots / 2]);
  }
  // Clockwise from 12 o'clock: the second dot is up and to the right.
  ASSERT_TRUE(kDx[1] > 0 && kDy[1] < 0);
}

TEST(spinner_fits_its_square_and_dots_do_not_overlap) {
  using namespace ui::spinner;
  ASSERT_EQ(kSize, 20);
  ASSERT_TRUE(2 * kHalfExtent + 1 <= kSize);
  // Neighbouring centres are at least 5 px apart, so two 5 px dots never overlap.
  for (int k = 0; k < kDots; ++k) {
    const int j = (k + 1) % kDots;
    const int dx = kDx[k] - kDx[j], dy = kDy[k] - kDy[j];
    ASSERT_TRUE(dx * dx + dy * dy >= (2 * kDotR + 1) * (2 * kDotR + 1));
  }
}

TEST(spinner_age_counts_back_from_the_head) {
  using ui::spinner::age;
  ASSERT_EQ(age(3, 3), 0);
  ASSERT_EQ(age(2, 3), 1);   // the dot just behind the head
  ASSERT_EQ(age(0, 3), 3);
  ASSERT_EQ(age(4, 3), 7);   // the dot just ahead is the oldest one
  ASSERT_EQ(age(0, 7), 7);
  ASSERT_EQ(age(7, 0), 1);   // wraps round the ring
}

TEST(spinner_head_is_text_and_the_tail_fades_towards_inactive) {
  using namespace ui::spinner;
  ASSERT_EQ(dotColour(0), colours::TEXT);
  ASSERT_TRUE(dotColour(1) != colours::TEXT);
  // Going back along the tail the colour never gets brighter (the greys: red decides).
  for (int a = 0; a + 1 < kDots; ++a) {
    ASSERT_TRUE(dotColour(a + 1) <= dotColour(a));
  }
  // The tail stays visible: one step above INACTIVE, not INACTIVE itself.
  ASSERT_TRUE(dotColour(kDots - 1) > colours::INACTIVE);
  // Out-of-range ages clamp to the ends of the fade.
  ASSERT_EQ(dotColour(-3), colours::TEXT);
  ASSERT_EQ(dotColour(99), dotColour(kDots - 1));
}
