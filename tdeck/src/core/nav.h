#pragma once
#include <Arduino.h>
#include <string>
#include <vector>
#include "net/models.h"
#include "hal/input.h"
#include "core/store_codec.h"

namespace nav {
// Navigation helpers used by every screen. Each one pushes a screen on top of
// the current one (Back returns to it).
void openVideo(const std::string& id, const std::string& list = "");
void openChannel(const std::string& id);
void openPlaylist(const std::string& id);
void openSearch();
void openSearchResults(const std::string& q);
void openShorts(const std::vector<std::string>& ids, int index = 0);
// Pops to the root and makes sure the root is the Home screen.
void goHome();
void videoMenu(const pt::net::VideoItem& v);

// Global letter shortcuts for non-text screens (h, s, /, l, p, ,). Returns true if handled.
bool handleGlobal(const InputEvent& ev);

// Defined in core/nav_b.cpp (library, settings, subscriptions, subs feed).
// The weak defaults in nav.cpp only apply when nav_b.cpp is not linked.
void openLibrary();
void openSettings();
void openSubscriptions();
void openSubsFeed();

// Local store helpers (LittleFS JSON).
pt::store::StoreData loadStore();
void saveStore(const pt::store::StoreData& d);
} // namespace nav
