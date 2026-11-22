#pragma once
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <ctime>

// Japan Standard Time for the status-bar clock, 24 h, "HH:MM".
//
// The POSIX zone "JST-9" means UTC+9 (the sign is inverted in POSIX). localtime() uses the
// C library default (UTC) until TZ is set, so the zone is set once at boot, before Wi-Fi.
//
// getLocalTime() is valid as soon as the system clock holds a value, and that can happen
// before any NTP sync. So the clock shows "--:--" until SNTP reports a completed sync in
// this boot (markNtpSynced(), called from wifi_mgr).
namespace jst {
inline constexpr const char* kTz = "JST-9";

// Set TZ for the process and make the C library read it. Call once at boot.
inline void initTimeZone() {
  setenv("TZ", kTz, 1);
  tzset();
}

// The first SNTP sync of this boot has completed. Latched: it survives Wi-Fi drops.
inline bool& ntpSyncedFlag() {
  static bool flag = false;
  return flag;
}
inline void markNtpSynced() { ntpSyncedFlag() = true; }
inline bool ntpSynced() { return ntpSyncedFlag(); }

// "HH:MM" from broken-down local time (pure: the caller supplies the tm).
inline void formatHm(char* out, size_t n, const struct tm& t) {
  strftime(out, n, "%H:%M", &t);
}

// Local time now. False until NTP has synced.
inline bool localNow(struct tm& out) {
  if (!ntpSynced()) return false;
  time_t now = time(nullptr);
  return localtime_r(&now, &out) != nullptr;
}

// "HH:MM", or "--:--" until NTP has synced. out needs at least 6 bytes.
inline void formatNow(char* out, size_t n) {
  struct tm t;
  if (localNow(t)) {
    formatHm(out, n, t);
  } else {
    snprintf(out, n, "--:--");
  }
}
} // namespace jst
