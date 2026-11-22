#include "test.h"
#include "core/jst_clock.h"
#include <cstring>

// The sync latch is process-wide and only this file sets it, so the tests below run in
// this order: "--:--" first, then the zone check, then the time after the sync.

TEST(jst_clock_dashes_until_ntp_sync) {
  char buf[16] = "";
  jst::formatNow(buf, sizeof(buf));
  ASSERT_STR_EQ(buf, "--:--");
  struct tm t;
  ASSERT_TRUE(!jst::localNow(t));
}

TEST(jst_clock_zone_is_japan_24h) {
  jst::initTimeZone();
  char buf[16];
  struct tm t;
  time_t utc = 1795241100;  // 2026-11-21 06:05 UTC
  localtime_r(&utc, &t);
  jst::formatHm(buf, sizeof(buf), t);
  ASSERT_STR_EQ(buf, "15:05");
  utc = 1795273140;         // 2026-11-21 14:59 UTC = 23:59 JST
  localtime_r(&utc, &t);
  jst::formatHm(buf, sizeof(buf), t);
  ASSERT_STR_EQ(buf, "23:59");
  utc = 1795273200;         // 2026-11-21 15:00 UTC = 00:00 JST the next day (no 12 h clock)
  localtime_r(&utc, &t);
  jst::formatHm(buf, sizeof(buf), t);
  ASSERT_STR_EQ(buf, "00:00");
  utc = 0;                  // 1970-01-01 00:00 UTC = 09:00 JST
  localtime_r(&utc, &t);
  jst::formatHm(buf, sizeof(buf), t);
  ASSERT_STR_EQ(buf, "09:00");
}

TEST(jst_clock_shows_hh_mm_after_sync) {
  jst::markNtpSynced();
  char buf[16] = "";
  jst::formatNow(buf, sizeof(buf));
  ASSERT_EQ(std::strlen(buf), 5u);
  ASSERT_EQ(buf[2], ':');
  ASSERT_TRUE(buf[0] >= '0' && buf[0] <= '2');
  ASSERT_TRUE(buf[1] >= '0' && buf[1] <= '9');
  ASSERT_TRUE(buf[3] >= '0' && buf[3] <= '5');
  ASSERT_TRUE(buf[4] >= '0' && buf[4] <= '9');
}
