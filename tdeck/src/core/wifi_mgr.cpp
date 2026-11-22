#include "wifi_mgr.h"
#include "settings.h"
#include "core/log.h"
#include "core/jst_clock.h"
#ifndef PODTUBE_SIM
#include "apps/esp_sntp.h"   // sntp_get_sync_status(): ESP-IDF lwIP SNTP
#endif
#include <WiFi.h>
#include <time.h>

namespace {
const char* statusName(wl_status_t s) {
  switch (s) {
    case WL_NO_SHIELD:       return "NO_SHIELD";
    case WL_IDLE_STATUS:     return "IDLE";
    case WL_NO_SSID_AVAIL:   return "NO_SSID_AVAIL";
    case WL_SCAN_COMPLETED:  return "SCAN_COMPLETED";
    case WL_CONNECTED:       return "CONNECTED";
    case WL_CONNECT_FAILED:  return "CONNECT_FAILED";
    case WL_CONNECTION_LOST: return "CONNECTION_LOST";
    case WL_DISCONNECTED:    return "DISCONNECTED";
    default:                 return "UNKNOWN";
  }
}

uint32_t    g_last_attempt  = 0;      // millis() of the last WiFi.begin()
bool        g_attempting    = false;  // true while an attempt is in progress
wl_status_t g_logged_status = WL_NO_SHIELD;
size_t      g_net_index     = 0;      // next saved network to try (rotates)
uint32_t    g_last_ntp      = 0;
std::string g_current_ssid;
bool        g_time_synced   = false;
bool        g_was_connected = false;

// True once the SNTP client has completed a sync. The host simulator has no SNTP; it
// trusts the host clock as soon as its Wi-Fi is up.
bool sntpCompleted() {
#ifdef PODTUBE_SIM
  return true;
#else
  return sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED;
#endif
}

// Start one attempt against the next saved network (front first on boot).
// Credentials are intentionally never logged.
void beginAttempt() {
  auto nets = settings::wifiNetworks();
  if (nets.empty()) { LOGW("wifi: no saved networks; nothing to connect"); return; }
  if (g_net_index >= nets.size()) g_net_index = 0;
  size_t idx = g_net_index;
  g_net_index = (g_net_index + 1) % nets.size(); // rotate for the next attempt
  LOGI("wifi: begin attempt (network %u/%u, status=%s)",
       (unsigned)(idx + 1), (unsigned)nets.size(), statusName(WiFi.status()));
  WiFi.begin(nets[idx].ssid.c_str(), nets[idx].password.c_str());
  g_last_attempt  = millis();
  g_attempting    = true;
  g_logged_status = WiFi.status();
}

void logStatusChange() {
  wl_status_t st = WiFi.status();
  if (st != g_logged_status) {
    LOGI("wifi: status %s -> %s", statusName(g_logged_status), statusName(st));
    g_logged_status = st;
  }
}
} // namespace

namespace wifi_mgr {
void init() {
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  g_last_attempt  = 0;
  g_attempting    = false;
  g_net_index     = 0;
  g_logged_status = WiFi.status();
  LOGI("wifi_mgr init: %d saved network(s), status=%s",
       (int)settings::wifiNetworks().size(), statusName(g_logged_status));
  // Connect immediately on boot -- no initial 5 s wait.
  beginAttempt();
}

void tick() {
  logStatusChange();
  wl_status_t st = g_logged_status;

  if (st == WL_CONNECTED) {
    g_attempting = false;
    if (g_current_ssid.empty()) g_current_ssid = WiFi.SSID().c_str();
    if (!g_was_connected) {
      g_was_connected = true;
      LOGI("wifi connected: ip=%s rssi=%d", ip().c_str(), rssi());
    }
    // The clock stays "--:--" until SNTP has completed a sync (core/jst_clock.h). Keep asking
    // until then; configTzTime() also sets the JST zone.
    if (!jst::ntpSynced()) {
      if (sntpCompleted()) {
        jst::markNtpSynced();
        LOGI("NTP time synced");
      } else if (millis() - g_last_ntp > 5000) {
        g_last_ntp = millis();
        LOGI("requesting NTP time sync");
        configTzTime("JST-9", "ntp.nict.jp", "pool.ntp.org");
      }
    }
    struct tm ti;
    if (getLocalTime(&ti, 0)) g_time_synced = true;   // a valid clock (TLS and diag use this)
    return;
  }

  if (g_was_connected) {
    g_was_connected = false;
    LOGW("wifi disconnected (status=%s)", statusName(st));
    g_attempting   = false;
    g_last_attempt = millis();
  }
  g_current_ssid.clear();
  g_time_synced = false;

  uint32_t now = millis();

  // A definitive failure ends the current attempt early so we can rotate to
  // the next saved network after the retry delay.
  if (g_attempting &&
      (st == WL_CONNECT_FAILED || st == WL_NO_SSID_AVAIL || st == WL_CONNECTION_LOST)) {
    LOGW("wifi: attempt failed (status=%s)", statusName(st));
    g_attempting   = false;
    g_last_attempt = now;
  }

  // Safety net: an attempt that never resolves within 20 s is abandoned.
  if (g_attempting && (now - g_last_attempt > 20000)) {
    LOGW("wifi: attempt timed out (status=%s); disconnecting", statusName(st));
    WiFi.disconnect();
    g_attempting   = false;
    g_last_attempt = now;
  }

  // Only start a new attempt when none is in progress, the driver reports an
  // idle/failed state (never "connecting"), and >=15 s have passed since the
  // last begin(). Calling begin() while an attempt is running is what produced
  // "sta is connecting, cannot set config" and aborted the in-flight attempt.
  bool idle = (st == WL_IDLE_STATUS || st == WL_DISCONNECTED ||
               st == WL_CONNECT_FAILED || st == WL_NO_SSID_AVAIL ||
               st == WL_CONNECTION_LOST);
  if (!g_attempting && idle && (now - g_last_attempt >= 15000)) {
    beginAttempt();
  }
}

bool connected() { return WiFi.status() == WL_CONNECTED; }
std::string ip() { if (!connected()) return ""; return std::string(WiFi.localIP().toString().c_str()); }
int rssi() { if (!connected()) return 0; return WiFi.RSSI(); }

std::vector<std::string> scan() {
  std::vector<std::string> out;
  int n = WiFi.scanNetworks();
  for (int i = 0; i < n; ++i) out.push_back(std::string(WiFi.SSID(i).c_str()));
  WiFi.scanDelete();
  return out;
}

bool connectTo(const std::string& ssid, const std::string& password, bool save) {
  WiFi.disconnect(true);
  delay(100);
  WiFi.begin(ssid.c_str(), password.c_str());
  g_last_attempt  = millis();
  g_attempting    = true;
  g_logged_status = WiFi.status();
  uint32_t start = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - start < 15000) delay(250);
  if (WiFi.status() != WL_CONNECTED) return false;
  g_current_ssid   = ssid;
  g_was_connected  = true;
  g_time_synced    = false;
  if (save) settings::addWifiNetwork({ssid, password});
  return true;
}

void disconnect() {
  WiFi.disconnect(true);
  g_current_ssid.clear();
  g_attempting    = false;
  g_was_connected = false;
  g_last_attempt  = millis();
  g_logged_status = WiFi.status();
}
bool timeSynced() { return g_time_synced; }
} // namespace wifi_mgr
