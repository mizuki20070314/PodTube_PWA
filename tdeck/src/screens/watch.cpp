#include "screens/watch.h"
#include "player/hud.h"
#include "player/overlay.h"
#include "player/player_core.h"
#include "screens/comments.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "core/account.h"
#include "core/settings.h"
#include "core/store_codec.h"
#include "core/utf8.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "net/api.h"
#include "net/thumbs.h"
#include "hal/audio_out.h"
#include <algorithm>
#include <cstdio>
#include <memory>

namespace {
constexpr int kTop = 16;     // status bar height
constexpr int kViewH = 188;  // scrolling area: screen y 16..203, nothing is drawn at 204-205
constexpr int kMiniY = 206;  // now-playing bar: y 206..221, then the footer rule (223) and its hint
constexpr int kMiniH = 16;
constexpr int kMiniIconX = 4;   // the state icon at the left of the mini bar
constexpr int kRelH = 56;    // related row height (same as the list rows)
constexpr int kRetryH = 58;  // info page error row: message, then "R 再試行"
constexpr int kAvatar = 32;

void cancelReq(uint32_t& id) {
    if (id) {
        net::Api::cancel(id);
        id = 0;
    }
}

std::string fmtTime(double sec) {
    if (sec < 0) sec = 0;
    unsigned long s = static_cast<unsigned long>(sec + 0.5);
    char buf[24];
    if (s >= 3600) snprintf(buf, sizeof buf, "%lu:%02lu:%02lu", s / 3600, (s / 60) % 60, s % 60);
    else snprintf(buf, sizeof buf, "%lu:%02lu", s / 60, s % 60);
    return buf;
}

const lgfx::IFont* f12() { return &fonts::lgfxJapanGothicP_12; }
const lgfx::IFont* f16() { return &fonts::lgfxJapanGothicP_16; }

// Player menu rows: what a row does when chosen.
enum MenuAct {
    A_NONE = 0,        // a row that only shows something (the link, "no captions")
    A_CAPTIONS,        // open the captions submenu
    A_QUALITY,         // open the picture-rate submenu
    A_AUDIO,           // audio only on/off (reopens)
    A_LATER,           // watch later on/off
    A_CHANNEL,         // open the channel
    A_SHARE,           // open the share submenu (the link)
    A_CLOSE,           // close the menu
    A_CAP_OFF,         // captions off
    A_CAP_TRACK,       // a caption track (arg: its PlayInfo index)
    A_CAP_TRANSLATE,   // a track translated into Japanese (arg: the source track's index)
    A_FPS,             // picture rate (arg: fps, reopens)
};
const int kFpsChoices[] = {30, 24, 20, 15, 12};
constexpr int kMenuVisibleRows = 7;

// The menu window: the rows shown, so that the focused row is always among them.
int menuFirstRow(int rows, int focus) {
    if (rows <= kMenuVisibleRows) return 0;
    const int f = focus - (kMenuVisibleRows - 1);
    return std::max(0, std::min(f, rows - kMenuVisibleRows));
}

// The screen whose stream is on the player (set when its playback starts, cleared when it leaves).
// Another watch screen that replaces the stream saves this one's position first.
WatchScreen* g_playing = nullptr;

int textW(lgfx::LGFX_Sprite& c, const lgfx::IFont* f, const std::string& s) {
    c.setFont(f);
    return c.textWidth(s.c_str());
}

std::vector<std::string> wrapText(lgfx::LGFX_Sprite& c, const lgfx::IFont* f,
                                  const std::string& s, int maxPx, int maxLines) {
    auto wfn = [&c, f](const char* p, size_t n) -> int { return theme::charWidth(c, f, p, n); };
    // Server text: filtered for the font before the measurement, so the line breaks
    // match what is drawn. Paragraph breaks of the description are kept.
    return pt::utf8::wrap(ui::drawableText(s, f, false), maxPx, maxLines, wfn);
}
} // namespace

WatchScreen::WatchScreen(const std::string& vid, const std::string& list) : videoId(vid), listId(list) {
    related.cb.onVideo = [](const pt::net::VideoItem& v) {
        if (g_app && !v.id.empty()) g_app->replace(std::make_unique<WatchScreen>(v.id));
    };
    related.cb.onChannel = [](const pt::net::ChannelItem& c) { nav::openChannel(c.id); };
    related.cb.onPlaylist = [](const pt::net::PlaylistItem& p) { nav::openPlaylist(p.id); };
    related.cb.onShorts = [](const std::vector<pt::net::VideoItem>& vs, int i) {
        std::vector<std::string> ids;
        for (auto& v : vs) ids.push_back(v.id);
        nav::openShorts(ids, i);
    };
    related.cb.onMenu = [](const pt::net::VideoItem& v) { nav::videoMenu(v); };
    menuSheet.onSelect = [this](int i) { menuSelect(i); };
}

WatchScreen::~WatchScreen() {
    *alive = false;
    if (g_playing == this) g_playing = nullptr;
}

void WatchScreen::onEnter() {
    // Only the first entry of this instance loads. Returning from a child
    // screen calls onResume() instead, so playback is never restarted.
    auto tok = alive;
    player::Player::instance().setOnEnded([tok, this]() {
        // Called from a player task: continue on the UI thread, and only if
        // this screen is still alive.
        if (!g_app) return;
        g_app->post([tok, this]() {
            if (*tok) onPlayerEnded();
        });
    });
    load();
}

void WatchScreen::onLeave() {
    *alive = false;
    cancelReq(watchReqId);
    cancelReq(playReqId);
    cancelReq(relReqId);
    cancelReq(subReqId);
    cancelReq(likeReqId);
    cancelReq(capReqId);
    if (avatarReq) {
        net::thumbs::cancel(avatarReq);
        avatarReq = 0;
    }
    wd.stop();
    auto& p = player::Player::instance();
    p.setOnEnded(nullptr);
    // Save point: leaving the screen. The position is written before the stream stops.
    pauseSaveAt = 0;
    if (playStarted) saveHistory();
    settings::flushVolume();   // the volume is written to NVS now, if it has not settled yet
    menuOpen = false;
    flashUntil = 0;
    p.setOverlay(player::Overlay::Caption, nullptr, 0, 0, 0, 0);
    p.setOverlay(player::Overlay::Menu, nullptr, 0, 0, 0, 0);
    p.setOverlay(player::Overlay::Flash, nullptr, 0, 0, 0, 0);
    // The picture goes back to the UI first, then the stream stops.
    p.setVideoVisible(false);
    p.stop();
    playStarted = false;
    if (g_playing == this) g_playing = nullptr;
    app->setNowPlaying("");
    app->setBusy(false);
}

void WatchScreen::onPause() {
    covered = true;
    applyVideoLayer();
}

void WatchScreen::onResume() {
    // The child screen is gone. Keep the stream, the page position and the
    // focus; only the picture comes back when this screen shows the player.
    covered = false;
    // Another video took the player meanwhile (a video opened from a screen above, or from
    // the command line), or the player was stopped: this one starts again. A video that
    // ended stays as it is (the autoplay card).
    {
        auto& p = player::Player::instance();
        if (playStarted && (p.currentVideoId() != videoId || p.state() == player::PlayerState::Idle)) {
            load();
            return;
        }
    }
    applyVideoLayer();
    app->markDirty();
}

void WatchScreen::load() {
    cancelReq(watchReqId);
    cancelReq(playReqId);
    if (avatarReq) {
        net::thumbs::cancel(avatarReq);
        avatarReq = 0;
    }
    loading = true;
    error = false;
    botcheck = false;
    errorMsg.clear();
    playStarted = false;
    isLive = false;
    autoplayPending = false;
    liked = false;
    avatarPx = nullptr;
    avatarRequested = false;
    avatarRetryAt = 0;
    // Nothing of the previous video stays on this screen, in the status bar or on the picture.
    info = pt::net::WatchInfo{};
    playTitle.clear();
    playInfo = pt::net::PlayInfo{};
    cancelReq(capReqId);
    caps = pt::net::CaptionList();
    capTrack = -1;
    capTlang.clear();
    capLoading = false;
    capFailed = false;
    capHint = 0;
    capShown = -2;
    menuOpen = false;
    menuLevel = MenuLevel::Main;
    menuRows.clear();
    menuSheet.items.clear();
    menuSheet.focus = 0;
    flashUntil = 0;
    {
        auto& p = player::Player::instance();
        p.setOverlay(player::Overlay::Caption, nullptr, 0, 0, 0, 0);
        p.setOverlay(player::Overlay::Menu, nullptr, 0, 0, 0, 0);
        p.setOverlay(player::Overlay::Flash, nullptr, 0, 0, 0, 0);
    }
    related.clear();
    infoError = false;
    infoErrorMsg.clear();
    layoutValid = false;
    app->setBusy(true);
    wd.start();
    app->setNowPlaying("");
    applyVideoLayer();
    // The picture first: the play request is queued before the info request, so on the
    // single API worker the stream starts before the info page is ready.
    startPlay();
    loadInfo();
}

// The info page: its own request. A failure does not stop playback; the page shows an
// error row with a retry (the 'r' key, or Enter on the row).
void WatchScreen::loadInfo() {
    cancelReq(watchReqId);
    infoLoading = true;
    infoError = false;
    infoErrorMsg.clear();
    layoutValid = false;
    watchReqId = net::Api::watch(videoId, listId, [this](net::Result<pt::net::WatchInfo> r) {
        watchReqId = 0;
        infoLoading = false;
        if (!r.ok) {
            infoError = true;
            infoErrorMsg = scr::errorText(r.error);
            layoutValid = false;
            app->markDirty();
            return;
        }
        infoError = false;
        info = r.value;
        related.clear();
        related.appendPage(info.related);
        pt::store::StoreData d = nav::loadStore();
        subbed = false;
        for (auto& s : d.subscriptions) {
            if (!info.channel.id.empty() && s.channelId == info.channel.id) subbed = true;
        }
        watchLater = pt::store::watchLaterContains(d, videoId);
        layoutValid = false;
        app->markDirty();
    });
}

void WatchScreen::startPlay() {
    cancelReq(playReqId);
    playReqId = net::Api::play(videoId, [this](net::Result<pt::net::PlayInfo> r) {
        playReqId = 0;
        if (!r.ok) {
            fail(scr::errorText(r.error), r.error.code == "botcheck");
            return;
        }
        float start = 0;
        pt::store::StoreData d = nav::loadStore();
        for (auto& h : d.history) {
            if (h.id == videoId) {
                start = static_cast<float>(h.positionSec);
                break;
            }
        }
        // A saved position at the very end starts over (the stream would end at once).
        start = pt::playercore::resumeStartSec(start, static_cast<float>(r.value.duration));
        // Another video is about to take the stream: the screen that played it saves its position
        // first (a save point; the old stream is still running until open() stops it).
        auto& p = player::Player::instance();
        if (g_playing && g_playing != this && p.currentVideoId() != videoId) g_playing->saveHistory();
        if (!p.open(videoId, r.value, start, player::PlayerMode::Video)) {
            fail(p.stateMessage(), false);
            return;
        }
        playInfo = r.value;
        isLive = r.value.isLive;
        playTitle = r.value.title;
        playStarted = true;
        g_playing = this;
        lastPos = start;
        loading = false;
        wd.stop();
        app->setBusy(false);
        app->setNowPlaying(r.value.title);
        // Captions: the track of the remembered language, when captions were on last time.
        capOn = settings::captionsOn();
        if (capOn) {
            const int track = pt::playercore::pickCaptionTrack(playInfo.captions, settings::captionLang());
            if (track >= 0) loadCaptionTrack(track, "");
            else capOn = false;   // no caption tracks: nothing to show (the setting stays)
        }
        applyVideoLayer();
        app->markDirty();
    });
}

void WatchScreen::fail(const std::string& msg, bool bot) {
    loading = false;
    error = true;
    errorMsg = msg;
    botcheck = bot;
    wd.stop();
    app->setBusy(false);
    applyVideoLayer();
    app->markDirty();
}

// The picture is drawn by the player only while this screen shows the player
// with a running stream and nothing covers it. In every other case the audio
// keeps going and the App draws the screen. setVideoVisible() also hands the
// back buffer to the player / back to the App (Player owns that handover).
void WatchScreen::applyVideoLayer() {
    const bool show = playStarted && playerMode && !covered && !error && !autoplayPending;
    player::Player::instance().setVideoVisible(show);
}

void WatchScreen::toggleInfo() {
    playerMode = !playerMode;
    applyVideoLayer();
    app->markDirty();
}

void WatchScreen::exitScreen() {
    // onLeave() records the position and stops the player before the pop ends.
    app->pop();
}

void WatchScreen::goNext() {
    if (nextVideoId.empty() || !g_app) return;
    std::string nid = nextVideoId;
    // Replaces this screen: do not touch members after the call.
    g_app->replace(std::make_unique<WatchScreen>(nid));
}

void WatchScreen::onPlayerEnded() {
    saveHistory();   // save point: the end of the video
    if (menuOpen) closeMenu();   // the end card takes the keys; no menu over it
    if (autoplayPending) return;
    std::string nid;
    for (auto& it : related.items) {
        if (it.type == pt::net::FeedItemType::Video && !it.video.id.empty()) {
            nid = it.video.id;
            break;
        }
    }
    if (nid.empty()) return;
    nextVideoId = nid;
    autoplayPending = true;
    countdown = 5;
    countdownUntil = millis() + 1000;
    applyVideoLayer();
    app->markDirty();
}

// The save point of the history (writes flash): the position as it is now. While this video is the
// one on the player, the clock is the position; otherwise the one kept in RAM (lastPos).
void WatchScreen::saveHistory() {
    if (!playStarted || videoId.empty()) return;
    auto& p = player::Player::instance();
    float pos = lastPos;
    if (p.currentVideoId() == videoId && p.state() != player::PlayerState::Idle) pos = p.positionSec();
    recordHistory(static_cast<int>(pos));
}

void WatchScreen::recordHistory(int pos) {
    if (settings::historyPaused() || videoId.empty()) return;
    auto& p = player::Player::instance();
    pt::store::StoreData d = nav::loadStore();
    pt::store::HistoryEntry e;
    e.id = videoId;
    e.title = !info.title.empty() ? info.title : (!playTitle.empty() ? playTitle : videoId);
    e.channel = info.channel.name;
    e.channelId = info.channel.id;
    const bool ours = p.currentVideoId() == videoId;
    e.durationSec = static_cast<int>(ours && p.durationSec() > 0 ? p.durationSec() : playInfo.duration);
    e.positionSec = pos;
    e.watchedAt = static_cast<long long>(millis());
    pt::store::historyAdd(d, e);
    nav::saveStore(d);
}

void WatchScreen::onEvent(const InputEvent& ev) {
    // An open menu owns the keys: Back goes up one level, m closes it.
    if (menuOpen) {
        menuKey(ev);
        return;
    }
    if (scr::isBack(ev)) {
        // Info page -> player. Anywhere else Back leaves the screen.
        if (!playerMode && playStarted) {
            toggleInfo();
            return;
        }
        exitScreen();
        return;
    }
    if (scr::isLetter(ev, 'i')) {
        toggleInfo();
        return;
    }
    if (loading || error) {
        if (error && scr::isLetter(ev, 'r')) {
            load();
            return;
        }
        if (ev.type == InputEvent::Char) nav::handleGlobal(ev);
        return;
    }
    if (playerMode) playerKey(ev);
    else infoKey(ev);
}

void WatchScreen::tick() {
    if (loading && wd.expired()) {
        // Load or play took longer than the watchdog limit: retry view.
        cancelReq(watchReqId);
        cancelReq(playReqId);
        fail(i18n::tr(i18n::K_TIMEOUT), false);
        return;
    }
    // No flash write here: the history is saved at its save points only (see saveHistory()). The
    // position is kept in RAM, and a volume change is written to NVS once it has settled.
    auto& p = player::Player::instance();
    if (playStarted && p.currentVideoId() == videoId) lastPos = p.positionSec();
    settings::saveVolumeIfSettled(millis());
    if (playStarted) updateCaptions();
    if (flashUntil != 0 && static_cast<int32_t>(millis() - flashUntil) >= 0) clearStateIcon();
    // The pause save point (see playerKey): the position as it was at the pause.
    if (pauseSaveAt != 0 && static_cast<int32_t>(millis() - pauseSaveAt) >= 0) {
        pauseSaveAt = 0;
        // Only while still paused: a resume within the 200 ms must not write during playback.
        if (playStarted && p.state() == player::PlayerState::Paused) recordHistory(static_cast<int>(pauseSavePos));
    }
    if (autoplayPending && countdown > 0 && static_cast<int32_t>(millis() - countdownUntil) >= 0) {
        countdownUntil = millis() + 1000;
        if (--countdown <= 0) {
            goNext();  // replaces this screen: nothing after it
            return;
        }
        app->markDirty();
    }
    // Keep the mini bar's clock moving while the info page or the audio-only screen is shown (the
    // App draws those; the picture of the video mode is drawn by the player).
    const bool appDraws = !playerMode || p.mode() == player::PlayerMode::AudioOnly;
    // The spinner of a buffering stream turns eight times a second; otherwise the clock is redrawn twice a second.
    const uint32_t period = p.state() == player::PlayerState::Buffering ? 125 : 500;
    if (playStarted && appDraws && static_cast<uint32_t>(millis() - lastInfoRedraw) >= period) {
        lastInfoRedraw = millis();
        app->markDirty();
    }
}

void WatchScreen::playerKey(const InputEvent& ev) {
    auto& p = player::Player::instance();
    if (ev.type == InputEvent::Key) {
        if (autoplayPending) {
            if (scr::isOk(ev)) goNext();
            return;
        }
        if (scr::isOk(ev) || ev.key == InputEvent::K_SPACE) {
            p.toggle();
            // The large pause (or play) icon first: the picture is redrawn with it at once. The pause is also
            // a save point, but a history write is a flash write, and it stalls the video task while it runs;
            // so it comes 200 ms later, after the redraw (see tick).
            if (p.mode() == player::PlayerMode::Video) showStateIcon();
            if (p.state() == player::PlayerState::Paused) {
                pauseSavePos = p.positionSec();
                pauseSaveAt = millis() + 200;
            }
            app->markDirty();
            return;
        }
        if (ev.key == InputEvent::K_LEFT) { p.seekBy(-10); app->markDirty(); return; }
        if (ev.key == InputEvent::K_RIGHT) { p.seekBy(10); app->markDirty(); return; }
        if (ev.key == InputEvent::K_UP) { volumeStep(1); return; }
        if (ev.key == InputEvent::K_DOWN) { volumeStep(-1); return; }
        return;
    }
    if (ev.type == InputEvent::Char) {
        if (scr::isLetter(ev, 'n')) { goNext(); return; }
        if (scr::isLetter(ev, 'm')) { openMenu(); return; }
        nav::handleGlobal(ev);
    }
}

// One step per key event: 1 %. Presses in one direction within 400 ms are a held key; after ten
// of them the step is 5 %. The value is kept in RAM here; the NVS write comes once it has settled.
void WatchScreen::volumeStep(int dir) {
    const uint32_t now = millis();
    if (dir == volDir && static_cast<uint32_t>(now - volLastMs) < 400) volRepeat++;
    else volRepeat = 0;
    volDir = dir;
    volLastMs = now;
    const int step = volRepeat >= 10 ? 5 : 1;
    const int v = std::max(0, std::min(100, static_cast<int>(settings::volume()) + dir * step));
    settings::setVolume(static_cast<uint8_t>(v));
    auto& p = player::Player::instance();
    p.setVolume(static_cast<uint8_t>(v));   // output gain, and the value the HUD shows
    player::hud::showVolume(now);
    p.wakeHud();
    app->markDirty();
}

void WatchScreen::infoKey(const InputEvent& ev) {
    ensureLayout();
    if (ev.type == InputEvent::Char) {
        if (scr::isLetter(ev, 'c')) { openComments(); return; }
        if (scr::isLetter(ev, 'n')) { goNext(); return; }
        if (infoError && scr::isLetter(ev, 'r')) { loadInfo(); return; }
        if (scr::isLetter(ev, 'm') && videoMenuForFocus(ev)) return;
        nav::handleGlobal(ev);
        return;
    }
    if (ev.type != InputEvent::Key) return;
    // Sym+Enter on a related video opens its menu, as in the feed lists.
    if (ev.sym && scr::isOk(ev) && videoMenuForFocus(ev)) return;
    switch (ev.key) {
        case InputEvent::K_UP:    moveFocus(-1); return;
        case InputEvent::K_DOWN:  moveFocus(1); return;
        case InputEvent::K_LEFT:  horizontal(-1); return;
        case InputEvent::K_RIGHT: horizontal(1); return;
        case InputEvent::K_CLICK:
        case InputEvent::K_ENTER: activate(); return;
        default: return;
    }
}

// 'm' or Sym+Enter on the focused related row: the video menu of that video.
// The FeedList does the work (its onMenu callback); only a video row qualifies.
bool WatchScreen::videoMenuForFocus(const InputEvent& ev) {
    if (focus < 0 || focus >= static_cast<int>(rows.size())) return false;
    const Row& r = rows[focus];
    if (r.kind != R_REL || r.idx < 0 || r.idx >= static_cast<int>(related.items.size())) return false;
    if (related.items[r.idx].type != pt::net::FeedItemType::Video) return false;
    related.focusIndex = r.idx;
    return related.handleEvent(ev);
}

void WatchScreen::ensureLayout() {
    if (layoutValid) return;
    layoutValid = true;
    // Keep the focused row by kind and index: a rebuild (a related page appended,
    // the description opened) moves rows, and the focus must stay on the same one.
    RowKind keepKind = R_CHANNEL;
    int keepIdx = 0;
    if (focus >= 0 && focus < static_cast<int>(rows.size())) {
        keepKind = rows[focus].kind;
        keepIdx = rows[focus].idx;
    }
    auto& c = app->canvas();
    rows.clear();
    titleLines.clear();
    descLines.clear();
    int y = 4;
    const std::string& shownTitle = info.title.empty() ? playTitle : info.title;
    if (!shownTitle.empty()) {
        titleLines = wrapText(c, f16(), shownTitle, 312, 3);
        y += static_cast<int>(titleLines.size()) * 18;
        y += 16;  // views · date line
    }
    if (infoError) {
        rows.push_back({R_RETRY, 0, y, kRetryH});
        y += kRetryH + 4;
    }
    if (!info.channel.name.empty()) {
        rows.push_back({R_CHANNEL, 0, y + 4, 44});
        y += 52;
    }
    rows.push_back({R_ACTIONS, 0, y, 30});
    y += 36;
    if (!info.description.empty()) {
        descLines = wrapText(c, f12(), info.description, 300, descOpen ? 40 : 3);
        if (descOpen) {
            for (auto& ch : info.chapters) descLines.push_back(fmtTime(ch.startSec) + "  " + ch.title);
        }
        int h = static_cast<int>(descLines.size()) * 13 + 22;
        rows.push_back({R_DESC, 0, y, h});
        y += h + 4;
    }
    rows.push_back({R_COMMENTS, 0, y, 28});
    y += 36;
    y += 18;  // "related" heading
    relTop = y;
    for (size_t i = 0; i < related.items.size(); ++i) {
        rows.push_back({R_REL, static_cast<int>(i), y + static_cast<int>(i) * kRelH, kRelH});
    }
    y += static_cast<int>(related.items.size()) * kRelH;
    if (!related.continuation.empty() || relReqId) {
        rows.push_back({R_MORE, 0, y + 2, 26});
        y += 30;
    }
    contentH = y + 8;
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        if (rows[i].kind == keepKind && rows[i].idx == keepIdx) {
            focus = i;
            break;
        }
    }
    if (focus >= static_cast<int>(rows.size())) focus = static_cast<int>(rows.size()) - 1;
    if (focus < 0) focus = 0;
    clampScroll();
    // After any change of layout the focused row is fully above the mini bar.
    ensureVisible(focus);
}

void WatchScreen::clampScroll() {
    const int maxS = std::max(0, contentH - kViewH);
    scrollY = std::max(0, std::min(scrollY, maxS));
}

void WatchScreen::ensureVisible(int i) {
    if (i < 0 || i >= static_cast<int>(rows.size())) return;
    const Row& r = rows[i];
    if (r.y - 6 < scrollY) scrollY = r.y - 6;
    else if (r.y + r.h + 6 > scrollY + kViewH) scrollY = r.y + r.h + 6 - kViewH;
    clampScroll();
}

void WatchScreen::moveFocus(int d) {
    ensureLayout();
    if (rows.empty()) return;
    focus = std::max(0, std::min(static_cast<int>(rows.size()) - 1, focus + d));
    ensureVisible(focus);
    const Row& r = rows[focus];
    if (r.kind == R_MORE) {
        loadMore();
    } else if (r.kind == R_REL && r.idx + 3 >= static_cast<int>(related.items.size())) {
        loadMore();
    }
    app->markDirty();
}

void WatchScreen::horizontal(int d) {
    ensureLayout();
    if (focus < 0 || focus >= static_cast<int>(rows.size())) return;
    if (rows[focus].kind == R_ACTIONS) {
        actSel = std::max(0, std::min(4, actSel + d));
    } else if (rows[focus].kind == R_CHANNEL) {
        chSel = std::max(0, std::min(1, chSel + d));
    } else {
        return;
    }
    app->markDirty();
}

void WatchScreen::activate() {
    ensureLayout();
    if (focus < 0 || focus >= static_cast<int>(rows.size())) return;
    const Row r = rows[focus];  // copy: rows are rebuilt below
    switch (r.kind) {
        case R_CHANNEL:
            if (chSel == 0) {
                if (!info.channel.id.empty()) nav::openChannel(info.channel.id);
            } else {
                toggleSubscribe();
            }
            break;
        case R_ACTIONS:
            pressAction(actSel);
            break;
        case R_DESC:
            descOpen = !descOpen;
            layoutValid = false;
            ensureLayout();
            ensureVisible(focus);
            break;
        case R_COMMENTS:
            openComments();
            break;
        case R_REL:
            related.focusIndex = r.idx;
            // May replace this screen (related video): nothing after this call.
            related.openSelected();
            return;
        case R_MORE:
            loadMore();
            break;
        case R_RETRY:
            loadInfo();
            break;
    }
    app->markDirty();
}

void WatchScreen::pressAction(int i) {
    if (i == 0) {
        if (!account::signedIn()) {
            app->toast(i18n::tr(i18n::K_SIGNIN_REQUIRED));
            return;
        }
        liked = !liked;
        cancelReq(likeReqId);
        likeReqId = net::Api::acctLike(videoId, liked ? "like" : "none", [this](net::Result<bool> r) {
            likeReqId = 0;
            if (!r.ok) {
                liked = !liked;
                app->toast(i18n::tr(i18n::K_ERROR_GENERIC));
                app->markDirty();
            }
        });
    } else if (i == 1) {
        toggleWatchLater();
    } else if (i == 2) {
        scr::startDownload(videoId);
    } else if (i == 3) {
        app->showModal(i18n::tr(i18n::K_SHARE), "https://youtu.be/" + videoId);
    } else if (i == 4) {
        toggleCaptions();
    }
    app->markDirty();
}

// Watch later on or off for this video (the store is written: a user action).
void WatchScreen::toggleWatchLater() {
    pt::store::StoreData d = nav::loadStore();
    if (pt::store::watchLaterContains(d, videoId)) {
        pt::store::watchLaterRemove(d, videoId);
        watchLater = false;
        app->toast(i18n::tr(i18n::K_REMOVED));
    } else {
        pt::net::VideoItem v;
        v.id = videoId;
        v.title = info.title;
        v.channelName = info.channel.name;
        v.channelId = info.channel.id;
        v.views = info.views;
        v.published = info.date;
        pt::store::watchLaterAdd(d, v);
        watchLater = true;
        app->toast(i18n::tr(i18n::K_WATCH_LATER_ADDED));
    }
    nav::saveStore(d);
}

void WatchScreen::toggleSubscribe() {
    if (info.channel.id.empty()) return;
    pt::store::StoreData d = nav::loadStore();
    const bool on = !subbed;
    const std::string cid = info.channel.id;
    if (on) {
        pt::store::Subscription s;
        s.channelId = cid;
        s.name = info.channel.name;
        s.avatar = info.channel.avatar;
        d.subscriptions.push_back(s);
    } else {
        d.subscriptions.erase(std::remove_if(d.subscriptions.begin(), d.subscriptions.end(),
            [&cid](const pt::store::Subscription& s) { return s.channelId == cid; }),
            d.subscriptions.end());
    }
    nav::saveStore(d);
    subbed = on;
    if (account::signedIn()) {
        cancelReq(subReqId);
        subReqId = net::Api::acctSubscribe(cid, on, [this](net::Result<bool> r) {
            subReqId = 0;
            if (!r.ok) app->toast(scr::errorText(r.error));
            app->markDirty();
        });
    }
    app->toast(i18n::tr(on ? i18n::K_SUBSCRIBED : i18n::K_SUBSCRIBE));
    app->markDirty();
}

void WatchScreen::openComments() {
    if (info.commentsToken.empty()) {
        app->toast(i18n::tr(i18n::K_NO_COMMENTS));
        return;
    }
    app->push(std::make_unique<CommentsScreen>(info.commentsToken));
}

void WatchScreen::loadMore() {
    if (relReqId || related.continuation.empty()) return;
    relReqId = net::Api::continuation(related.continuation, related.endpoint,
                                      [this](net::Result<pt::net::FeedPage> r) {
        relReqId = 0;
        if (r.ok) {
            related.appendPage(r.value);
        } else {
            app->toast(scr::errorText(r.error));
        }
        layoutValid = false;
        app->markDirty();
    });
    layoutValid = false;
    app->markDirty();
}

void WatchScreen::requestAvatar() {
    const std::string url = info.channel.avatar;
    if (url.empty()) return;
    if (avatarPx) {
        net::thumbs::touch(url, kAvatar, kAvatar);  // keep it cached while shown
        return;
    }
    if (avatarRequested || millis() < avatarRetryAt) return;
    avatarRequested = true;
    auto tok = alive;
    avatarReq = net::thumbs::request(url, kAvatar, kAvatar,
        [this, tok](uint32_t id, uint16_t* px, int w, int h) {
            if (!*tok) return;
            if (avatarReq != 0 && avatarReq != id) return;
            avatarReq = 0;
            avatarRequested = false;
            if (!px) {
                avatarRetryAt = millis() + 30000;
                return;
            }
            avatarPx = px;
            avatarW = w;
            avatarH = h;
            app->markDirty();
        });
}

void WatchScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    c.fillScreen(theme::BG);
    if (loading) {
        scr::drawLoading(c, 8, 40);
        ui::drawFooterHint(c, {{"Back", i18n::tr(i18n::K_LBL_BACK)}});
        return;
    }
    if (error) {
        scr::drawErrorView(c, 0, 40, 320, errorMsg, botcheck);
        ui::drawFooterHint(c, {{"R", i18n::tr(i18n::K_LBL_RETRY)}, {"Back", i18n::tr(i18n::K_LBL_BACK)}});
        return;
    }
    if (playerMode) {
        // The player draws the picture itself (exclusive display), so only the autoplay card
        // and the audio-only screen (no picture: the App draws it) are left to draw here.
        if (autoplayPending) {
            drawEndCard(c);
            return;
        }
        if (playStarted && player::Player::instance().mode() == player::PlayerMode::AudioOnly) drawAudio(c);
        return;
    }
    drawInfo(c);
}

void WatchScreen::drawEndCard(lgfx::LGFX_Sprite& c) {
    std::string head = std::string(i18n::tr(i18n::K_AUTOPLAY_NEXT)) + "  " + std::to_string(countdown);
    theme::drawText(c, head, 16, 60, theme::TEXT, f16());
    std::string nt;
    for (auto& it : related.items) {
        if (it.type == pt::net::FeedItemType::Video && it.video.id == nextVideoId) {
            nt = it.video.title;
            break;
        }
    }
    int y = 100;
    for (auto& l : wrapText(c, f12(), nt, 288, 2)) {
        theme::drawText(c, l, 16, y, theme::META, f12());
        y += 14;
    }
    ui::drawFooterHint(c, {{"Enter", i18n::tr(i18n::K_LBL_PLAY_NOW)}, {"Back", i18n::tr(i18n::K_LBL_BACK)}});
}

void WatchScreen::drawInfo(lgfx::LGFX_Sprite& c) {
    ensureLayout();
    requestAvatar();
    c.setClipRect(0, kTop, 320, kViewH);
    auto Y = [this](int py) { return kTop + py - scrollY; };
    const int fr = (focus >= 0 && focus < static_cast<int>(rows.size())) ? focus : -1;

    // Title (max 3 lines) and the views · date line.
    int y = 4;
    for (auto& l : titleLines) {
        theme::drawText(c, l, 6, Y(y), theme::TEXT, f16());
        y += 18;
    }
    if (!titleLines.empty()) {
        std::string meta = info.views.empty() ? info.viewsShort : info.views;
        if (!info.date.empty()) meta = meta.empty() ? info.date : meta + " \xC2\xB7 " + info.date;
        theme::drawText(c, theme::fitText(c, f12(), meta, 308), 6, Y(y), theme::META, f12());
    }

    static const i18n::Key kActionKeys[5] = {
        i18n::K_LIKE, i18n::K_WATCH_LATER, i18n::K_DOWNLOAD, i18n::K_SHARE, i18n::K_CAPTIONS};

    int relFocus = -1;
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        const Row& r = rows[i];
        const bool focused = (i == fr);
        const int ry = Y(r.y);
        switch (r.kind) {
            case R_CHANNEL: {
                if (focused) c.fillRoundRect(2, ry, 316, r.h, 6, theme::FOCUS);
                // avatar (net::thumbs), or a grey disc until it arrives
                if (avatarPx) {
                    c.pushImage(8, ry + 6, avatarW, avatarH, (const lgfx::rgb565_t*)avatarPx);
                } else {
                    c.fillRoundRect(8, ry + 6, kAvatar, kAvatar, kAvatar / 2, theme::DIVIDER);
                }
                theme::drawText(c, theme::fitText(c, f16(), info.channel.name, 190), 48, ry + 4,
                                theme::TEXT, f16());
                if (!info.channel.subscribers.empty()) {
                    std::string sub = info.channel.subscribers + " " + i18n::tr(i18n::K_SUBSCRIBERS);
                    theme::drawText(c, theme::fitText(c, f12(), sub, 190), 48, ry + 26,
                                    theme::META, f12());
                }
                // subscribe toggle
                const char* lab = i18n::tr(subbed ? i18n::K_SUBSCRIBED : i18n::K_SUBSCRIBE);
                const int bw = textW(c, f12(), lab) + 16;
                const int bx = 310 - bw;
                const int by = ry + 10;
                c.fillRoundRect(bx, by, bw, 24, 12, subbed ? theme::SURFACE : theme::ACCENT);
                theme::drawText(c, lab, bx + 8, by + 6, subbed ? theme::TEXT : theme::WHITE, f12());
                if (focused && chSel == 1) c.drawRoundRect(bx - 2, by - 2, bw + 4, 28, 14, theme::WHITE);
                break;
            }
            case R_ACTIONS: {
                int x = 6;
                for (int k = 0; k < 5; ++k) {
                    const char* lab = i18n::tr(kActionKeys[k]);
                    const bool on = (k == 0) ? liked : (k == 1) ? watchLater : (k == 4) ? capOn : false;
                    const int bw = textW(c, f12(), lab) + 16;
                    c.fillRoundRect(x, ry + 4, bw, 22, 11, on ? theme::ACCENT : theme::SURFACE);
                    theme::drawText(c, lab, x + 8, ry + 8, on ? theme::WHITE : theme::TEXT, f12());
                    if (focused && k == actSel) c.drawRoundRect(x - 2, ry + 2, bw + 4, 26, 13, theme::WHITE);
                    x += bw + 6;
                }
                break;
            }
            case R_DESC: {
                if (focused) c.fillRoundRect(2, ry, 316, r.h, 6, theme::FOCUS);
                int ly = ry + 4;
                for (auto& l : descLines) {
                    theme::drawText(c, theme::fitText(c, f12(), l, 304), 8, ly, theme::TEXT, f12());
                    ly += 13;
                }
                ly += 2;
                theme::drawText(c, i18n::tr(descOpen ? i18n::K_SHOW_LESS : i18n::K_DESCRIPTION_EXPAND),
                                8, ly, theme::META, f12());
                break;
            }
            case R_COMMENTS: {
                if (focused) c.fillRoundRect(2, ry, 316, r.h, 6, theme::FOCUS);
                theme::drawText(c, i18n::tr(i18n::K_COMMENTS), 8, ry + 7, theme::TEXT, f12());
                int x = 8 + textW(c, f12(), i18n::tr(i18n::K_COMMENTS)) + 8;
                if (info.commentsToken.empty()) {
                    theme::drawText(c, i18n::tr(i18n::K_NO_COMMENTS), x, ry + 7, theme::META, f12());
                } else if (!info.commentCount.empty()) {
                    theme::drawText(c, info.commentCount, x, ry + 7, theme::META, f12());
                }
                theme::drawText(c, ">", 300, ry + 7, theme::META, f12());
                break;
            }
            case R_RETRY: {
                if (focused) c.fillRoundRect(2, ry, 316, r.h, 6, theme::FOCUS);
                int ly = ry + 6;
                for (auto& l : wrapText(c, f12(), infoErrorMsg, 296, 2)) {
                    theme::drawText(c, l, 8, ly, theme::META, f12());
                    ly += 14;
                }
                theme::drawText(c, std::string("R ") + i18n::tr(i18n::K_RETRY), 8, ly + 4,
                                theme::ACCENT, f12());
                break;
            }
            case R_REL:
                if (i == fr) relFocus = r.idx;
                break;
            case R_MORE: {
                if (focused) c.fillRoundRect(2, ry, 316, r.h, 6, theme::FOCUS);
                theme::drawText(c, i18n::tr(relReqId ? i18n::K_LOADING : i18n::K_COMMENTS_LOAD_MORE),
                                8, ry + 6, theme::META, f12());
                break;
            }
        }
    }

    // Related heading.
    theme::drawText(c, i18n::tr(i18n::K_RELATED), 8, Y(relTop - 16), theme::META, f12());

    // Related rows: only the ones inside the viewport are drawn.
    const int n = static_cast<int>(related.items.size());
    if (n > 0) {
        int r0 = 0, r1 = 0;
        const int above = scrollY - relTop;
        if (above > 0) r0 = above / kRelH;
        const int below = scrollY + kViewH - relTop;
        if (below > 0) r1 = std::min(n, (below + kRelH - 1) / kRelH);
        for (int i = r0; i < r1; ++i) {
            drawRelRow(c, i, Y(relTop + i * kRelH), i == relFocus);
        }
    }
    c.clearClipRect();

    if (playStarted) drawMiniBar(c);
    ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_MOVE)},
                           {"Enter", i18n::tr(i18n::K_LBL_OK)},
                           {"I", i18n::tr(i18n::K_LBL_VIDEO)},
                           {"C", i18n::tr(i18n::K_LBL_COMMENTS)},
                           {"Back", i18n::tr(i18n::K_LBL_BACK)}});
}

void WatchScreen::drawRelRow(lgfx::LGFX_Sprite& c, int idx, int y, bool focused) {
    if (idx < 0 || idx >= static_cast<int>(related.items.size())) return;
    const pt::net::FeedItem& it = related.items[idx];
    if (focused) c.fillRoundRect(2, y + 2, 316, kRelH - 4, 6, theme::FOCUS);

    // Thumbnail: FeedList's cache (80x45). requestThumb() starts the download
    // once and touches the cached pixels while the row is visible.
    const int tx = 6, ty = y + (kRelH - 45) / 2;
    related.requestThumb(idx);
    if (idx < static_cast<int>(related.thumbs.size()) && related.thumbs[idx].px) {
        c.pushImage(tx, ty, related.thumbs[idx].w, related.thumbs[idx].h,
                    (const lgfx::rgb565_t*)related.thumbs[idx].px);
    } else {
        c.fillRect(tx, ty, 80, 45, theme::DIVIDER);
    }

    std::string title, meta;
    switch (it.type) {
        case pt::net::FeedItemType::Video:
            title = it.video.title;
            meta = it.video.channelName;
            if (!it.video.views.empty()) meta += " \xC2\xB7 " + it.video.views;
            if (it.video.isShort) meta = std::string("[") + i18n::tr(i18n::K_SHORTS) + "] " + meta;
            break;
        case pt::net::FeedItemType::Channel:
            title = it.channel.name;
            meta = it.channel.subscribers;
            break;
        case pt::net::FeedItemType::Playlist:
            title = it.playlist.title;
            meta = it.playlist.videoCount;
            break;
        case pt::net::FeedItemType::Shorts:
            title = it.videos.empty() ? std::string() : it.videos[0].title;
            meta = std::string(i18n::tr(i18n::K_SHORTS)) + " x" + std::to_string(it.videos.size());
            break;
        default:
            break;
    }
    if (title.empty()) title = it.text;
    int ty2 = y + 6;
    for (auto& l : wrapText(c, f12(), title, 222, 2)) {
        theme::drawText(c, l, 92, ty2, theme::TEXT, f12());
        ty2 += 14;
    }
    theme::drawText(c, theme::fitText(c, f12(), meta, 222), 92, y + kRelH - 16, theme::META, f12());
}

// Reopens the stream of this video at the current position, in another mode or picture rate. The
// stream is stopped first (the picture goes back to the UI), so the new one starts clean.
void WatchScreen::reopenWith(player::PlayerMode mode, int fps) {
    auto& p = player::Player::instance();
    const float pos = (p.currentVideoId() == videoId) ? p.positionSec() : lastPos;
    p.stop();
    if (!p.open(videoId, playInfo, pos, mode, fps)) {
        fail(p.stateMessage(), false);
        return;
    }
    lastPos = pos;
    applyVideoLayer();
    app->markDirty();
}

// Loads the cues of one track of this video (a request; the cues come back on the UI task). Settings
// are not written here: the automatic choice at the start of a video must not write flash.
void WatchScreen::loadCaptionTrack(int track, const std::string& tlang) {
    if (playInfo.sid.empty()) return;
    if (track == capTrack && tlang == capTlang && (capLoading || !caps.cues.empty())) return;
    cancelReq(capReqId);
    capTrack = track;
    capTlang = tlang;
    caps = pt::net::CaptionList();   // the previous track's cues are freed
    capHint = 0;
    capShown = -2;
    capFailed = false;
    capLoading = true;
    auto tok = alive;
    capReqId = net::Api::captions(playInfo.sid, track, tlang,
        [this, tok](net::Result<pt::net::CaptionList> r) {
            if (!*tok) return;
            capReqId = 0;
            capLoading = false;
            if (!r.ok) {
                capFailed = true;
                app->markDirty();
                return;
            }
            caps = std::move(r.value);
            capHint = 0;
            capShown = -2;
            app->markDirty();
        });
}

// The user chooses a track or a translation: captions on, and the language is remembered.
void WatchScreen::selectCaptionTrack(int track, const std::string& tlang) {
    if (!capOn) {
        capOn = true;
        settings::setCaptionsOn(true);
    }
    if (tlang.empty()) {
        for (const auto& t : playInfo.captions) {
            if (t.index == track && !t.languageCode.empty() && settings::captionLang() != t.languageCode) {
                settings::setCaptionLang(t.languageCode);
            }
        }
    }
    loadCaptionTrack(track, tlang);
    updateCaptions();
    app->markDirty();
}

// Captions on or off (the info page button). On: the track of the remembered language.
void WatchScreen::toggleCaptions() {
    if (capOn) {
        capOn = false;
        settings::setCaptionsOn(false);
        updateCaptions();
        app->markDirty();
        return;
    }
    const int track = pt::playercore::pickCaptionTrack(playInfo.captions, settings::captionLang());
    if (track < 0) {
        app->toast(i18n::tr(i18n::K_CAPTIONS_NONE));
        return;
    }
    selectCaptionTrack(track, "");
}

// Once per tick (UI task). Finds the cue on the picture; the caption layer is rendered only when the
// cue changes, and the video task copies it into the picture from then on.
void WatchScreen::updateCaptions() {
    auto& p = player::Player::instance();
    int idx = -1;
    if (capOn && playStarted && !caps.cues.empty() && p.currentVideoId() == videoId) {
        const size_t i = pt::playercore::findCue(caps.cues, p.positionSec(), capHint);
        if (i != pt::playercore::kNoCue) {
            capHint = i;
            idx = static_cast<int>(i);
        }
    }
    if (idx == capShown) return;
    capShown = idx;
    int x = 0, y = 0, w = 0, h = 0;
    std::unique_ptr<lgfx::LGFX_Sprite> layer;
    if (idx >= 0) layer = player::overlay::renderCaption(caps.textOf(caps.cues[idx]), x, y, w, h);
    p.setOverlay(player::Overlay::Caption, std::move(layer), x, y, w, h);
}

// The large pause (or play) icon over the picture for a second, after a pause or a resume. It is a keyed
// layer: the picture shows round the disc. Video mode only (audio-only has no picture to draw on).
void WatchScreen::showStateIcon() {
    auto& p = player::Player::instance();
    const player::stateicon::Kind kind = p.state() == player::PlayerState::Paused
                                             ? player::stateicon::Kind::Pause
                                             : player::stateicon::Kind::Play;
    int x = 0, y = 0, w = 0, h = 0;
    auto layer = player::overlay::renderFlashIcon(kind, x, y, w, h);
    p.setOverlay(player::Overlay::Flash, std::move(layer), x, y, w, h, /*keyed=*/true);
    flashUntil = millis() + 1000;
}

void WatchScreen::clearStateIcon() {
    flashUntil = 0;
    player::Player::instance().setOverlay(player::Overlay::Flash, nullptr, 0, 0, 0, 0, false);
}

void WatchScreen::openMenu() {
    if (!playStarted || autoplayPending || loading || error) return;
    menuOpen = true;
    menuLevel = MenuLevel::Main;
    menuSheet.focus = 0;
    buildMenu();
    refreshMenuLayer();
    app->markDirty();
}

void WatchScreen::closeMenu() {
    menuOpen = false;
    menuLevel = MenuLevel::Main;
    menuSheet.focus = 0;
    menuSheet.items.clear();
    menuRows.clear();
    refreshMenuLayer();
    app->markDirty();
}

void WatchScreen::menuKey(const InputEvent& ev) {
    if (ev.type == InputEvent::Char) {
        if (scr::isLetter(ev, 'm')) closeMenu();   // the same key closes the menu
        return;                                     // other letters do nothing while it is open
    }
    if (ev.type != InputEvent::Key) return;
    // Up/Down move the focus; Enter/Click choose (menuSelect); Backspace/ESC go back (menuSelect(-1)).
    if (!menuSheet.handleEvent(ev)) return;
    if (menuOpen) refreshMenuLayer();
    app->markDirty();
}

void WatchScreen::menuSelect(int i) {
    if (i == -1) {   // Back
        if (menuLevel == MenuLevel::Main) closeMenu();
        else backToMain();
        return;
    }
    if (i < 0 || i >= static_cast<int>(menuRows.size())) return;
    const MenuRow row = menuRows[i];   // a copy: the rows are rebuilt below
    auto& p = player::Player::instance();
    switch (row.act) {
        case A_CAPTIONS: enterSubmenu(MenuLevel::Captions, i); return;
        case A_QUALITY:  enterSubmenu(MenuLevel::Quality, i); return;
        case A_SHARE:    enterSubmenu(MenuLevel::Share, i); return;
        case A_AUDIO: {
            const player::PlayerMode next = p.mode() == player::PlayerMode::Video
                                                ? player::PlayerMode::AudioOnly
                                                : player::PlayerMode::Video;
            closeMenu();
            reopenWith(next, 0);
            return;
        }
        case A_FPS:
            closeMenu();
            reopenWith(player::PlayerMode::Video, row.arg);
            return;
        case A_CHANNEL:
            closeMenu();
            if (!info.channel.id.empty()) nav::openChannel(info.channel.id);
            return;
        case A_CLOSE:
            closeMenu();
            return;
        case A_LATER:
            toggleWatchLater();
            break;
        case A_CAP_OFF:
            if (capOn) {
                capOn = false;
                settings::setCaptionsOn(false);
                updateCaptions();
            }
            backToMain();
            return;
        case A_CAP_TRACK:
            selectCaptionTrack(row.arg, "");
            backToMain();
            return;
        case A_CAP_TRANSLATE:
            selectCaptionTrack(row.arg, "ja");
            backToMain();
            return;
        default:
            return;   // A_NONE: a row that only shows something
    }
    // The rows that stay in the menu show their new state.
    buildMenu();
    refreshMenuLayer();
    app->markDirty();
}

void WatchScreen::enterSubmenu(MenuLevel level, int fromRow) {
    menuBackFocus = fromRow;
    menuLevel = level;
    menuSheet.focus = 0;
    buildMenu();
    refreshMenuLayer();
    app->markDirty();
}

void WatchScreen::backToMain() {
    menuLevel = MenuLevel::Main;
    buildMenu();
    menuSheet.focus = std::max(0, std::min(menuBackFocus, static_cast<int>(menuRows.size()) - 1));
    refreshMenuLayer();
    app->markDirty();
}

// The rows of the current menu level, with their labels (the current choices are marked with "* ").
void WatchScreen::buildMenu() {
    auto& p = player::Player::instance();
    const int curFps = p.stats().requestedFps;
    menuRows.clear();
    std::vector<std::string> labels;
    auto add = [this, &labels](int act, int arg, const std::string& label) {
        menuRows.push_back(MenuRow{act, arg});
        labels.push_back(label);
    };
    auto onOff = [](bool on) { return std::string(i18n::tr(on ? i18n::K_ON : i18n::K_OFF)); };
    auto captionsLabel = [this, &onOff]() -> std::string {
        const std::string head = std::string(i18n::tr(i18n::K_CAPTIONS)) + ": ";
        if (capFailed) return head + i18n::tr(i18n::K_CAPTIONS_FAILED);
        if (!capOn) return head + onOff(false);
        if (playInfo.captions.empty()) return head + i18n::tr(i18n::K_CAPTIONS_NONE);
        if (!capTlang.empty()) return head + i18n::tr(i18n::K_CAPTIONS_TRANSLATE);
        for (const auto& t : playInfo.captions) {
            if (t.index == capTrack) return head + pt::playercore::captionTrackLabel(t);
        }
        return head + onOff(false);
    };
    const char* mark = "* ";
    const char* none = "  ";
    switch (menuLevel) {
        case MenuLevel::Main:
            add(A_CAPTIONS, 0, captionsLabel());
            add(A_QUALITY, 0, std::string(i18n::tr(i18n::K_QUALITY)) + ": " + std::to_string(curFps) + " fps");
            add(A_AUDIO, 0, std::string(i18n::tr(i18n::K_AUDIO_ONLY)) + ": " +
                                onOff(p.mode() == player::PlayerMode::AudioOnly));
            add(A_LATER, 0, std::string(i18n::tr(i18n::K_WATCH_LATER)) + ": " + onOff(watchLater));
            add(A_CHANNEL, 0, i18n::tr(i18n::K_OPEN_CHANNEL));
            add(A_SHARE, 0, i18n::tr(i18n::K_SHARE));
            add(A_CLOSE, 0, i18n::tr(i18n::K_CLOSE));
            break;
        case MenuLevel::Captions: {
            add(A_CAP_OFF, 0, std::string(capOn ? none : mark) + i18n::tr(i18n::K_OFF));
            if (playInfo.captions.empty()) add(A_NONE, 0, i18n::tr(i18n::K_CAPTIONS_NONE));
            bool hasOther = false;
            for (const auto& t : playInfo.captions) {
                const bool cur = capOn && capTlang.empty() && t.index == capTrack;
                add(A_CAP_TRACK, t.index, std::string(cur ? mark : none) + pt::playercore::captionTrackLabel(t));
                if (!pt::playercore::captionLangMatches(t.languageCode, "ja")) hasOther = true;
            }
            if (hasOther) {
                int src = -1;
                for (const auto& t : playInfo.captions) {
                    if (!pt::playercore::captionLangMatches(t.languageCode, "ja")) { src = t.index; break; }
                }
                const bool cur = capOn && capTlang == "ja" && src == capTrack;
                add(A_CAP_TRANSLATE, src, std::string(cur ? mark : none) + i18n::tr(i18n::K_CAPTIONS_TRANSLATE));
            }
            break;
        }
        case MenuLevel::Quality:
            for (int fps : kFpsChoices) {
                add(A_FPS, fps, std::string(fps == curFps ? mark : none) + std::to_string(fps) + " fps");
            }
            break;
        case MenuLevel::Share:
            add(A_NONE, 0, "https://youtu.be/" + videoId);
            add(A_CLOSE, 0, i18n::tr(i18n::K_CLOSE));
            break;
    }
    menuSheet.items = labels;
    if (menuSheet.focus >= static_cast<int>(labels.size())) menuSheet.focus = static_cast<int>(labels.size()) - 1;
    if (menuSheet.focus < 0) menuSheet.focus = 0;
}

// The overlay layer of the menu (video mode). Empty when the menu is closed or the App draws the screen.
void WatchScreen::refreshMenuLayer() {
    auto& p = player::Player::instance();
    const int n = static_cast<int>(menuSheet.items.size());
    if (!menuOpen || n == 0 || p.mode() != player::PlayerMode::Video) {
        p.setOverlay(player::Overlay::Menu, nullptr, 0, 0, 0, 0);
        return;
    }
    const int first = menuFirstRow(n, menuSheet.focus);
    const int vis = std::min(n, kMenuVisibleRows);
    const std::vector<std::string> rows(menuSheet.items.begin() + first, menuSheet.items.begin() + first + vis);
    int x = 0, y = 0, w = 0, h = 0;
    player::overlay::menuPlacement(vis, x, y, w, h);
    auto layer = player::overlay::makeLayer(w, h);
    if (layer) player::overlay::drawMenu(*layer, 0, 0, rows, menuSheet.focus - first);
    p.setOverlay(player::Overlay::Menu, std::move(layer), x, y, w, h);
}

// The menu drawn by the App (audio-only mode: no picture, so no overlay).
void WatchScreen::drawMenuOnCanvas(lgfx::LGFX_Sprite& c) {
    const int n = static_cast<int>(menuSheet.items.size());
    if (!menuOpen || n == 0) return;
    const int first = menuFirstRow(n, menuSheet.focus);
    const int vis = std::min(n, kMenuVisibleRows);
    const std::vector<std::string> rows(menuSheet.items.begin() + first, menuSheet.items.begin() + first + vis);
    int x = 0, y = 0, w = 0, h = 0;
    player::overlay::menuPlacement(vis, x, y, w, h);
    player::overlay::drawMenu(c, x, y, rows, menuSheet.focus - first);
}

// Audio-only mode: no picture. The title band, the thumbnail in the picture area, the progress bar
// (the mini bar), the menu when it is open, and the hint line.
void WatchScreen::drawAudio(lgfx::LGFX_Sprite& c) {
    auto& p = player::Player::instance();
    c.fillRect(0, 0, 320, 30, theme::SURFACE);
    const std::string& shown = info.title.empty() ? playTitle : info.title;
    theme::drawText(c, theme::fitText(c, f12(), shown, 308), 6, 4, theme::TEXT, f12());
    theme::drawText(c, theme::fitText(c, f12(), info.channel.name, 308), 6, 17, theme::META, f12());
    c.fillRect(0, 30, 320, 180, theme::BLACK);
    if (p.thumbPixels() && p.thumbW() > 0 && p.thumbH() > 0) {
        const int tw = p.thumbW(), th = p.thumbH();
        c.pushImage((320 - tw) / 2, 30 + (180 - th) / 2, tw, th, (const lgfx::rgb565_t*)p.thumbPixels());
    }
    drawMiniBar(c);
    drawMenuOnCanvas(c);
    ui::drawFooterHint(c, {{"Enter", i18n::tr(i18n::K_LBL_PLAY_PAUSE)},
                           {"←→", i18n::tr(i18n::K_LBL_SEEK_10S)},
                           {"↑↓", i18n::tr(i18n::K_LBL_VOLUME)},
                           {"M", i18n::tr(i18n::K_LBL_MENU)},
                           {"Back", i18n::tr(i18n::K_LBL_BACK)}});
}

void WatchScreen::drawMiniBar(lgfx::LGFX_Sprite& c) {
    auto& p = player::Player::instance();
    const float dur = p.durationSec();
    const float pos = p.positionSec();
    // A live stream has no length: the elapsed time and a LIVE badge replace
    // "00:20 / 00:00", and there is no progress fill.
    const bool live = isLive || dur <= 0;
    c.fillRect(0, kMiniY, 320, kMiniH, theme::SURFACE);
    if (!live) {
        float frac = pos / dur;
        if (frac < 0) frac = 0;
        if (frac > 1) frac = 1;
        c.fillRect(0, kMiniY, static_cast<int>(320 * frac), 2, theme::ACCENT);
    }
    const std::string t = info.title.empty() ? app->nowPlaying() : info.title;
    // The state icon (play, pause, buffering, ...) at the left edge; the title starts after it. The
    // icon is drawn with primitives, so the 12 px text does not carry a state mark.
    const int spin = static_cast<int>((millis() / 125) & 7);
    player::stateicon::draw(c, player::iconOf(p.state()), kMiniIconX, kMiniY + 1, theme::TEXT, spin);
    const int titleX = kMiniIconX + player::stateicon::kSize + 4;
    // Text is 12 px in the 16 px bar: its top is 2 px down.
    if (live) {
        const std::string label = i18n::tr(i18n::K_LIVE);
        const int bw = textW(c, f12(), label) + 6;
        const int bx = 314 - bw;
        c.fillRect(bx, kMiniY + 1, bw, 14, theme::ACCENT);
        theme::drawText(c, label, bx + 3, kMiniY + 2, theme::WHITE, f12());
        const std::string tm = fmtTime(pos);
        const int tx = bx - 8 - textW(c, f12(), tm);
        theme::drawText(c, theme::fitText(c, f12(), t, tx - 12 - titleX), titleX, kMiniY + 2, theme::TEXT, f12());
        theme::drawText(c, tm, tx, kMiniY + 2, theme::META, f12());
        return;
    }
    const std::string tm = fmtTime(pos) + " / " + fmtTime(dur);
    const int tx = 282 - textW(c, f12(), tm);
    theme::drawText(c, theme::fitText(c, f12(), t, tx - 12 - titleX), titleX, kMiniY + 2, theme::TEXT, f12());
    theme::drawText(c, tm, tx, kMiniY + 2, theme::META, f12());
}
