#include "screens/common.h"
#include "core/app.h"
#include "core/i18n.h"
#include "core/utf8.h"
#include "net/api.h"
#include "player/download.h"
#include "player/player.h"
#include "hal/sdcard.h"
#include "ui/footer.h"
#include "ui/theme.h"

namespace scr {

bool isBack(const InputEvent& ev) {
    return ev.type == InputEvent::Key &&
           (ev.key == InputEvent::K_BACKSPACE || ev.key == InputEvent::K_ESC);
}

bool isOk(const InputEvent& ev) {
    return ev.type == InputEvent::Key &&
           (ev.key == InputEvent::K_CLICK || ev.key == InputEvent::K_ENTER);
}

bool isLetter(const InputEvent& ev, char lower) {
    return ev.type == InputEvent::Char &&
           (ev.ch == lower || ev.ch == static_cast<char>(lower - 32));
}

void Watchdog::start() {
    active_ = true;
    since_ = millis();
}

bool Watchdog::expired() const {
    return active_ && static_cast<uint32_t>(millis() - since_) >= kLimitMs;
}

pt::net::ApiError timeoutError() {
    pt::net::ApiError e;
    e.code = "timeout";
    e.message = i18n::tr(i18n::K_TIMEOUT);
    e.status = 0;
    return e;
}

std::string errorText(const pt::net::ApiError& e) {
    if (!e.message.empty()) return e.message;
    if (!e.code.empty()) return e.code;
    return i18n::tr(i18n::K_ERROR_GENERIC);
}

std::string playFailedText() {
    std::string msg = i18n::tr(i18n::K_PLAY_START_FAILED);
    const std::string why = player::Player::instance().stateMessage();
    if (!why.empty()) msg += "\n" + why;
    return msg;
}

void drawLoading(lgfx::LGFX_Sprite& c, int x, int y) {
    theme::drawText(c, i18n::tr(i18n::K_LOADING), x, y, theme::META, &fonts::lgfxJapanGothicP_12);
}

int drawErrorView(lgfx::LGFX_Sprite& c, int x, int y, int w, const std::string& msg, bool botcheck) {
    const lgfx::IFont* f = &fonts::lgfxJapanGothicP_12;
    auto wfn = [&c, f](const char* p, size_t n) -> int { return theme::charWidth(c, f, p, n); };
    int ly = y;
    for (auto& l : pt::utf8::wrap(msg, w - 16, 3, wfn)) {
        theme::drawText(c, l, x + 8, ly, theme::TEXT, f);
        ly += 16;
    }
    if (botcheck) {
        ly += 4;
        for (auto& l : pt::utf8::wrap(i18n::tr(i18n::K_ERROR_BOTCHECK), w - 16, 3, wfn)) {
            theme::drawText(c, l, x + 8, ly, theme::META, f);
            ly += 16;
        }
    }
    ly += 8;
    ui::drawKeyHints(c, ly, {{"R", i18n::tr(i18n::K_LBL_RETRY)}}, x + 8, w - 16, theme::ACCENT, theme::ACCENT);
    return ly + 16;
}

void startDownload(const std::string& videoId) {
    if (!g_app || videoId.empty()) return;
    if (player::download::isDownloading()) {
        g_app->toast(i18n::tr(i18n::K_DOWNLOAD_BUSY));
        return;
    }
    if (!sdcard::mounted()) {
        g_app->toast(i18n::tr(i18n::K_SD_NOT_MOUNTED));
        return;
    }
    for (auto& it : player::download::list()) {
        if (it.videoId == videoId) {
            g_app->toast(i18n::tr(i18n::K_ALREADY_SAVED));
            return;
        }
    }
    g_app->toast(i18n::tr(i18n::K_DOWNLOAD_STARTED));
    net::Api::play(videoId, [videoId](net::Result<pt::net::PlayInfo> r) {
        if (!g_app) return;
        if (!r.ok) {
            g_app->toast(errorText(r.error));
            return;
        }
        uint32_t id = player::download::start(
            videoId, r.value, [](int) {},
            [](bool ok, const std::string&) {
                // Worker task: report on the UI thread.
                App* a = g_app;
                if (a) a->post([ok]() {
                    if (g_app) g_app->toast(i18n::tr(ok ? i18n::K_DOWNLOAD_DONE : i18n::K_DOWNLOAD_FAILED));
                });
            });
        if (!id) g_app->toast(i18n::tr(i18n::K_DOWNLOAD_BUSY));
    });
}

} // namespace scr
