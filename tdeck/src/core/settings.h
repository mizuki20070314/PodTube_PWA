#pragma once
#include <Arduino.h>
#include <Preferences.h>
#include <string>
#include <vector>

struct WifiNetwork { std::string ssid; std::string password; };

namespace settings {
void init();
// Server
std::string baseUrl();
void setBaseUrl(const std::string&);
std::string accessKey();
void setAccessKey(const std::string&);
std::string hl();
void setHl(const std::string&);
std::string gl();
void setGl(const std::string&);
// Raw NVS presence checks (the getters above return defaults when unset).
bool hasBaseUrl();
bool hasAccessKey();
bool hasHl();
bool hasGl();
// Wi-Fi (up to 5)
std::vector<WifiNetwork> wifiNetworks();
void setWifiNetworks(const std::vector<WifiNetwork>&);
void addWifiNetwork(const WifiNetwork&);
// Insert or update a network by SSID; when front=true move it to index 0 so
// wifi_mgr tries it first. Used to promote the compile-time PODTUBE_WIFI_SSID
// ahead of an old NVS entry without dropping the old one as a fallback.
void upsertWifiNetwork(const WifiNetwork&, bool front);
// Player/display
// The volume is kept in RAM: setVolume() does not touch flash. The value is written to NVS by
// saveVolumeIfSettled() once it has stopped changing (UI task only) or by flushVolume().
uint8_t volume();
void setVolume(uint8_t);
void saveVolumeIfSettled(uint32_t nowMs, uint32_t settleMs = 2000);
void flushVolume();
// Captions, remembered between videos: on/off, and the language of the track to pick
// (default "ja"; the track is the manual one if there is one, else the auto-generated one).
bool captionsOn();
void setCaptionsOn(bool);
std::string captionLang();
void setCaptionLang(const std::string&);
uint8_t brightness();
void setBrightness(uint8_t);
int videoW(); int videoH(); int videoFps(); int videoQ(); int audioRate();
void setVideoW(int); void setVideoH(int); void setVideoFps(int); void setVideoQ(int); void setAudioRate(int);
bool autoplay();
void setAutoplay(bool);
uint8_t theme(); // 0 dark
void setTheme(uint8_t);
uint8_t fontSize();
void setFontSize(uint8_t);
// Auth tokens
std::string accessToken();
void setAccessToken(const std::string&);
std::string refreshToken();
void setRefreshToken(const std::string&);
std::string visitor();
void setVisitor(const std::string&);
// History
bool historyPaused();
void setHistoryPaused(bool);
// Auto-sleep (minutes; 0 = off)
int autoSleepMin();
void setAutoSleepMin(int);
// Keyboard backlight
uint8_t kbdBacklight();
void setKbdBacklight(uint8_t);
// Touch transform flags
bool touchSwapXY();
bool touchInvertX();
bool touchInvertY();
void setTouchSwapXY(bool);
void setTouchInvertX(bool);
void setTouchInvertY(bool);
// First-boot flags derived: no wifi saved -> setup, no key -> server setup.
}