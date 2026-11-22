#pragma once
#include <Arduino.h>
#include <string>
#include <vector>

namespace wifi_mgr {
void init(); // load settings, begin connect
// Call periodically from App::tick().
void tick();
bool connected();
std::string ip();
int rssi();
// Scan: returns SSIDs.
std::vector<std::string> scan();
// Connect to a specific network (and save if requested by caller).
bool connectTo(const std::string& ssid, const std::string& password, bool save);
// Disconnect.
void disconnect();
// NTP sync status.
bool timeSynced();
}