#include "core/account.h"
#include "core/settings.h"
#include "core/storage.h"
#include <Preferences.h>
#include <string>

namespace {
Preferences prefs;
std::string g_name;
unsigned long g_expiry = 0;
bool inited = false;
}

namespace account {
void init() {
    if (inited) return;
    inited = true;
    prefs.begin("account", false);
    g_name = prefs.getString("name", "").c_str();
    g_expiry = prefs.getULong("expiry", 0);
}

bool signedIn() {
    init();
    return !settings::refreshToken().empty() || !settings::accessToken().empty();
}

std::string displayName() {
    init();
    if (g_name.empty()) {
        // fall back to settings? none
    }
    return g_name;
}

void setDisplayName(const std::string& n) {
    init();
    g_name = n;
    prefs.putString("name", n.c_str());
}

std::string accessToken() { return settings::accessToken(); }
std::string refreshToken() { return settings::refreshToken(); }

void setTokens(const std::string& access, const std::string& refresh, int expiresIn) {
    init();
    if (!access.empty()) settings::setAccessToken(access);
    if (!refresh.empty()) settings::setRefreshToken(refresh);
    if (expiresIn > 0) {
        g_expiry = millis() + (unsigned long)expiresIn * 1000UL;
        prefs.putULong("expiry", g_expiry);
    }
}

void clear() {
    init();
    settings::setAccessToken("");
    settings::setRefreshToken("");
    g_name.clear();
    g_expiry = 0;
    prefs.putString("name", "");
    prefs.putULong("expiry", 0);
}

unsigned long tokenExpiryMs() { init(); return g_expiry; }
bool tokenExpired() {
    init();
    if (g_expiry == 0) return false;
    return millis() > g_expiry;
}
} // namespace account