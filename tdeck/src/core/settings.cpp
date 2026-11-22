#include "settings.h"
#include "core/log.h"
#include <Preferences.h>
#include <algorithm>

namespace {
Preferences prefs;
bool inited = false;
void ensure() { if (!inited) { prefs.begin("podtube", false); inited = true; } }
std::string gs(const char* k, const char* d="") {
  ensure();
  String v = prefs.getString(k, d);
  return std::string(v.c_str());
}
void ss(const char* k, const std::string& v) { ensure(); prefs.putString(k, v.c_str()); }
int gi(const char* k, int d) { ensure(); return prefs.getInt(k, d); }
void si(const char* k, int v) { ensure(); prefs.putInt(k, v); }
}

namespace settings {
void init() { ensure(); }

std::string baseUrl() { return gs("base_url", "https://my-dev.sakura.ne.jp/podtube"); }
void setBaseUrl(const std::string& v) { ss("base_url", v); }
std::string accessKey() { return gs("access_key", ""); }
void setAccessKey(const std::string& v) { ss("access_key", v); }
std::string hl() { std::string v = gs("hl", ""); if (v.empty()) v = "ja"; return v; }
void setHl(const std::string& v) { ss("hl", v); }
std::string gl() { std::string v = gs("gl", ""); if (v.empty()) v = "JP"; return v; }
void setGl(const std::string& v) { ss("gl", v); }

bool hasBaseUrl()  { return !gs("base_url",  "").empty(); }
bool hasAccessKey(){ return !gs("access_key", "").empty(); }
bool hasHl()       { return !gs("hl",         "").empty(); }
bool hasGl()       { return !gs("gl",         "").empty(); }

std::vector<WifiNetwork> wifiNetworks() {
  ensure();
  std::vector<WifiNetwork> out;
  int n = prefs.getInt("wifi_n", 0);
  if (n < 0 || n > 5) n = 0;
  for (int i = 0; i < n; ++i) {
    char ks[16], kp[16];
    snprintf(ks, sizeof(ks), "w%d_s", i);
    snprintf(kp, sizeof(kp), "w%d_p", i);
    WifiNetwork w; w.ssid = gs(ks, ""); w.password = gs(kp, "");
    if (!w.ssid.empty()) out.push_back(w);
  }
  return out;
}
void setWifiNetworks(const std::vector<WifiNetwork>& nets) {
  ensure();
  int n = nets.size(); if (n > 5) n = 5;
  prefs.putInt("wifi_n", n);
  for (int i = 0; i < n; ++i) {
    char ks[16], kp[16];
    snprintf(ks, sizeof(ks), "w%d_s", i);
    snprintf(kp, sizeof(kp), "w%d_p", i);
    ss(ks, nets[i].ssid);
    ss(kp, nets[i].password);
  }
}
void addWifiNetwork(const WifiNetwork& w) {
  auto nets = wifiNetworks();
  // replace existing ssid
  for (auto& n : nets) if (n.ssid == w.ssid) { n.password = w.password; setWifiNetworks(nets); return; }
  if (nets.size() >= 5) nets.erase(nets.begin());
  nets.push_back(w);
  setWifiNetworks(nets);
}
void upsertWifiNetwork(const WifiNetwork& w, bool front) {
  auto nets = wifiNetworks();
  bool found = false;
  for (auto& n : nets) {
    if (n.ssid == w.ssid) { found = true; if (n.password != w.password) n.password = w.password; break; }
  }
  if (!found) {
    // Make room by dropping the lowest-priority (last) entry.
    if (nets.size() >= 5) nets.pop_back();
    nets.push_back(w);
  }
  if (front) {
    for (size_t i = 0; i < nets.size(); ++i) {
      if (nets[i].ssid == w.ssid) { std::rotate(nets.begin(), nets.begin() + i, nets.begin() + i + 1); break; }
    }
  }
  setWifiNetworks(nets);
}

// Volume: RAM copy (loaded from NVS on first use). Every change marks it dirty; the NVS write
// happens once the value has settled, so a run of key presses costs one flash write.
namespace {
int s_volume = -1;               // -1: not loaded yet
bool s_volumeDirty = false;
uint32_t s_volumeChangedMs = 0;
int clampVolume(int v) { return v < 0 ? 0 : (v > 100 ? 100 : v); }
}
uint8_t volume() {
  if (s_volume < 0) s_volume = clampVolume(gi("volume", 60));
  return (uint8_t)s_volume;
}
void setVolume(uint8_t v) {
  const int c = clampVolume(v);
  if (s_volume >= 0 && c == s_volume) return;
  s_volume = c;
  s_volumeDirty = true;
  s_volumeChangedMs = millis();
}
void saveVolumeIfSettled(uint32_t nowMs, uint32_t settleMs) {
  if (!s_volumeDirty) return;
  if ((uint32_t)(nowMs - s_volumeChangedMs) < settleMs) return;
  flushVolume();
}
void flushVolume() {
  if (!s_volumeDirty || s_volume < 0) return;
  si("volume", s_volume);
  s_volumeDirty = false;
}
bool captionsOn() { return gi("cap_on", 0) != 0; }
void setCaptionsOn(bool v) { si("cap_on", v ? 1 : 0); }
std::string captionLang() { std::string v = gs("cap_lang", ""); return v.empty() ? std::string("ja") : v; }
void setCaptionLang(const std::string& v) { ss("cap_lang", v); }
uint8_t brightness() { int v = gi("brightness", 128); if (v<0) v=0; if (v>255) v=255; return (uint8_t)v; }
void setBrightness(uint8_t v) { si("brightness", v); }
int videoW() { return gi("vw", 320); }
int videoH() { return gi("vh", 180); }
int videoFps() { return gi("vf", 30); }
int videoQ() { return gi("vq", 8); }
int audioRate() { int r = gi("ar", 22050); return r; }
void setVideoW(int v) { si("vw", v); }
void setVideoH(int v) { si("vh", v); }
void setVideoFps(int v) { si("vf", v); }
void setVideoQ(int v) { si("vq", v); }
void setAudioRate(int v) { si("ar", v); }
bool autoplay() { return gi("autoplay", 1) != 0; }
void setAutoplay(bool v) { si("autoplay", v ? 1 : 0); }
uint8_t theme() { return (uint8_t)gi("theme", 0); }
void setTheme(uint8_t v) { si("theme", v); }
uint8_t fontSize() { int v = gi("fontsz", 1); if (v<0) v=0; if (v>2) v=2; return (uint8_t)v; }
void setFontSize(uint8_t v) { si("fontsz", v); }

std::string accessToken() { return gs("acc_tok", ""); }
void setAccessToken(const std::string& v) { ss("acc_tok", v); }
std::string refreshToken() { return gs("ref_tok", ""); }
void setRefreshToken(const std::string& v) { ss("ref_tok", v); }
std::string visitor() { return gs("visitor", ""); }
void setVisitor(const std::string& v) { ss("visitor", v); }
bool historyPaused() { return gi("hist_paused", 0) != 0; }
void setHistoryPaused(bool v) { si("hist_paused", v ? 1 : 0); }
int autoSleepMin() { return gi("autosleep", 0); }
void setAutoSleepMin(int v) { si("autosleep", v); }
uint8_t kbdBacklight() { int v = gi("kbd_bl", 64); if (v<0) v=0; if (v>255) v=255; return (uint8_t)v; }
void setKbdBacklight(uint8_t v) { si("kbd_bl", v); }
bool touchSwapXY() { return gi("t_swap", 0) != 0; }
bool touchInvertX() { return gi("t_invx", 0) != 0; }
bool touchInvertY() { return gi("t_invy", 0) != 0; }
void setTouchSwapXY(bool v) { si("t_swap", v ? 1 : 0); }
void setTouchInvertX(bool v) { si("t_invx", v ? 1 : 0); }
void setTouchInvertY(bool v) { si("t_invy", v ? 1 : 0); }
} // namespace settings