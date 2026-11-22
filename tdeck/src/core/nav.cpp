#include "core/nav.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/storage.h"
#include "core/store_codec.h"
#include "core/settings.h"
#include "net/api.h"
#include "player/player.h"
#include "screens/home.h"
#include "screens/search.h"
#include "screens/results.h"
#include "screens/watch.h"
#include "screens/channel.h"
#include "screens/playlist.h"
#include "screens/shorts.h"
#include "screens/comments.h"
#include "screens/video_menu.h"
#include <memory>
#include <fstream>

namespace nav {

pt::store::StoreData loadStore() {
    pt::store::StoreData d;
    if (!storage::mounted()) storage::init();
    size_t sz = 0;
    char* buf = storage::readFile("/store.json", sz);
    if (buf) {
        std::string s(buf, sz);
        pt::store::deserialize(s, d);
        free(buf);
    }
    return d;
}

void saveStore(const pt::store::StoreData& d) {
    std::string s = pt::store::serialize(d);
    storage::writeFile("/store.json", s.data(), s.size());
}

void openVideo(const std::string& id, const std::string& list) {
    if (id.empty() || !g_app) return;
    // A watch screen on top is replaced: its onLeave() stops the old stream first, so the new
    // video starts on a clean player and the watch screens do not pile up.
    if (std::string(g_app->screenName()) == "WatchScreen") {
        g_app->replace(std::make_unique<WatchScreen>(id, list));
        return;
    }
    g_app->push(std::make_unique<WatchScreen>(id, list));
}

void openChannel(const std::string& id) {
    if (id.empty() || !g_app) return;
    g_app->push(std::make_unique<ChannelScreen>(id));
}

void openPlaylist(const std::string& id) {
    if (id.empty() || !g_app) return;
    g_app->push(std::make_unique<PlaylistScreen>(id));
}

void openSearch() {
    if (!g_app) return;
    g_app->push(std::make_unique<SearchScreen>(""));
}

void openSearchResults(const std::string& q) {
    if (!g_app) return;
    g_app->push(std::make_unique<ResultsScreen>(q));
}

void openShorts(const std::vector<std::string>& ids, int index) {
    if (ids.empty() || !g_app) return;
    g_app->push(std::make_unique<ShortsScreen>(ids, index));
}

void goHome() {
    if (!g_app) return;
    // Pop to the root. The root is normally Home, but on first boot it can be
    // a setup screen: that one is replaced.
    while (g_app->stackSize() > 1) g_app->pop();
    if (g_app->stackSize() == 0) {
        g_app->push(std::make_unique<HomeScreen>());
    } else if (std::string(g_app->screenName()) != "HomeScreen") {
        g_app->replace(std::make_unique<HomeScreen>());
    }
}

void videoMenu(const pt::net::VideoItem& v) {
    if (!g_app) return;
    g_app->push(std::make_unique<VideoMenuScreen>(v));
}

bool handleGlobal(const InputEvent& ev) {
    if (ev.type != InputEvent::Char || !g_app) return false;
    // The letters work in both cases: the hints show them in capitals (H, S, L, P), and Shift may be held.
    const char ch = (ev.ch >= 'A' && ev.ch <= 'Z') ? static_cast<char>(ev.ch + ('a' - 'A')) : ev.ch;
    if (ch == 'h') { goHome(); return true; }
    if (ch == 's' || ch == '/') { openSearch(); return true; }
    if (ch == 'l') { openLibrary(); return true; }
    if (ch == 'p') {
        // Now playing: the title of the stream the player is running, if any.
        const std::string& np = g_app->nowPlaying();
        if (np.empty()) {
            g_app->toast(i18n::tr(i18n::K_NOT_PLAYING));
        } else {
            g_app->toast(std::string(i18n::tr(i18n::K_NOW_PLAYING)) + ": " + np);
        }
        return true;
    }
    if (ch == ',') { openSettings(); return true; }
    return false;
}

// Weak defaults. core/nav_b.cpp provides the real screens.
__attribute__((weak)) void openLibrary() {
    if (g_app) g_app->toast(i18n::tr(i18n::K_COMING_SOON));
}
__attribute__((weak)) void openSettings() {
    if (g_app) g_app->toast(i18n::tr(i18n::K_COMING_SOON));
}
__attribute__((weak)) void openSubscriptions() {
    if (g_app) g_app->toast(i18n::tr(i18n::K_COMING_SOON));
}
__attribute__((weak)) void openSubsFeed() {
    if (g_app) g_app->toast(i18n::tr(i18n::K_COMING_SOON));
}

} // namespace nav
