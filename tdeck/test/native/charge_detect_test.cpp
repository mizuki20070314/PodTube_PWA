#include "test.h"
#include "hal/charge_detect.h"

namespace {
// One reading per second, `seconds` long, all at mv. Returns the state after the last one.
bool hold(charge_detect::Detector& d, uint32_t& t, int mv, int seconds) {
  bool s = d.charging();
  for (int i = 0; i < seconds; ++i) {
    s = d.update(mv, t);
    t += 1000;
  }
  return s;
}
// One reading per second, a straight ramp from a to b over `seconds`.
bool ramp(charge_detect::Detector& d, uint32_t& t, int a, int b, int seconds) {
  bool s = d.charging();
  for (int i = 1; i <= seconds; ++i) {
    s = d.update(a + (b - a) * i / seconds, t);
    t += 1000;
  }
  return s;
}
} // namespace

TEST(charge_battery_alone_stays_off) {
  charge_detect::Detector d;
  uint32_t t = 0;
  ASSERT_TRUE(!hold(d, t, 3950, 600));
  // A slow drift up to a resting 4190 mV over 4 h (1 mV per minute, 2 mV per rise window).
  ASSERT_TRUE(!ramp(d, t, 3950, 4190, 14400));
  ASSERT_TRUE(!hold(d, t, 4190, 600));
}

TEST(charge_connect_at_high_level_is_seen_at_once) {
  charge_detect::Detector d;
  uint32_t t = 0;
  ASSERT_TRUE(!hold(d, t, 3950, 20));
  ASSERT_TRUE(hold(d, t, 4300, 1));
}

TEST(charge_cv_taper_holds_then_reads_full_as_not_charging) {
  charge_detect::Detector d;
  uint32_t t = 0;
  hold(d, t, 3950, 20);
  ASSERT_TRUE(hold(d, t, 4300, 1));
  // 4300 -> 4240 over 30 min: no fall, and above the hold level, so charging stays on.
  ASSERT_TRUE(ramp(d, t, 4300, 4240, 1800));
  // 4240 -> 4220 over 20 min: below the hold level and not rising, so it reads full.
  ASSERT_TRUE(!ramp(d, t, 4240, 4220, 1200));
  ASSERT_TRUE(!hold(d, t, 4220, 300));
}

TEST(charge_unplug_turns_off_and_high_level_does_not_relatch) {
  charge_detect::Detector d;
  uint32_t t = 0;
  hold(d, t, 3950, 20);
  ASSERT_TRUE(hold(d, t, 4400, 1));
  // Unplugged: 4400 -> 4270 mV in 15 s. The fall shows in the 10 s window.
  ASSERT_TRUE(!ramp(d, t, 4400, 4270, 15));
  // The cell relaxes and stays above the high level: it must not look charged again.
  ASSERT_TRUE(!hold(d, t, 4270, 300));
  // Discharged below the off level re-arms the level rule; the next connect is seen again.
  ASSERT_TRUE(!hold(d, t, 4090, 60));
  ASSERT_TRUE(hold(d, t, 4300, 1));
}

TEST(charge_connect_at_mid_level_is_seen_by_the_rise) {
  charge_detect::Detector d;
  uint32_t t = 0;
  ASSERT_TRUE(!hold(d, t, 4100, 120));
  // 4100 -> 4160 mV: the first 2-minute window after the step shows +60 mV at 4160 mV.
  ASSERT_TRUE(hold(d, t, 4160, 1));
  // Flat at the top for the next window: it reads not charging (the rise is gone).
  ASSERT_TRUE(!hold(d, t, 4160, 120));
}

TEST(charge_fall_does_not_leave_a_stale_rise) {
  charge_detect::Detector d;
  uint32_t t = 0;
  ASSERT_TRUE(!hold(d, t, 4100, 120));
  ASSERT_TRUE(hold(d, t, 4200, 1));          // connect: rise of +100 mV in the window
  // Unplugged: 4200 -> 4150 in 10 s. The old +100 mV rise must not re-arm charging.
  ASSERT_TRUE(!ramp(d, t, 4200, 4150, 10));
  ASSERT_TRUE(!hold(d, t, 4150, 200));
}

TEST(charge_noise_around_rest_does_not_flicker) {
  uint32_t seed = 12345u;
  auto noise = [&seed](int lo, int hi) {
    seed = seed * 1103515245u + 12345u;
    return lo + static_cast<int>((seed >> 16) % static_cast<uint32_t>(hi - lo + 1));
  };
  // +/-3 mV around 3950 and around 4200, one fresh detector each. Two readings differ by at
  // most 6 mV, under the 8 mV rise and the 10 mV fall, and 4200 is under the high level.
  {
    charge_detect::Detector d;
    uint32_t t = 0;
    for (int i = 0; i < 1200; ++i) {
      ASSERT_TRUE(!d.update(noise(3947, 3953), t));
      t += 1000;
    }
  }
  {
    charge_detect::Detector d;
    uint32_t t = 0;
    for (int i = 0; i < 1200; ++i) {
      ASSERT_TRUE(!d.update(noise(4197, 4203), t));
      t += 1000;
    }
  }
}

TEST(charge_windows_survive_millis_wrap) {
  charge_detect::Detector d;
  uint32_t t = 0xFFFFFFF0u;  // millis() wraps 16 ms after this
  ASSERT_TRUE(!hold(d, t, 4100, 120));
  ASSERT_TRUE(hold(d, t, 4160, 1));
}
