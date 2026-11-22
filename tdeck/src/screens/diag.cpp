#include "screens/diag.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "core/settings.h"
#include "core/wifi_mgr.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "net/api.h"
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <algorithm>
#include <memory>

namespace {
constexpr int kLineH = 12;
constexpr int kFirstY = 56;
constexpr int kLinesPerPage = (ui::kFooterRuleY - kFirstY) / kLineH;  // 13 lines above the footer rule
}

void DiagScreen::run() {
    if (running) return;
    running = true;
    lines.clear();
    top = 0;
    wd.start();
    app->setBusy(true);
    app->markDirty();
    reqId = net::Api::diag([this](net::Result<net::Api::DiagInfo> r) {
        reqId = 0;
        wd.stop();
        if (!r.ok) finish(scr::errorText(r.error), false, nullptr);
        else finish("", true, &r.value);
    });
}

void DiagScreen::finish(const std::string& serverErr, bool haveServer, const net::Api::DiagInfo* info) {
    running = false;
    app->setBusy(false);
    char buf[160];
    const std::string ng = i18n::tr(i18n::K_NG);
    const std::string srv = i18n::tr(i18n::K_SERVER);
    if (!haveServer) {
        lines.push_back(ng + " " + srv + ": " + serverErr);
    } else {
        lines.push_back(srv + " " + info->version);
        for (auto& l : info->lines) {
            snprintf(buf, sizeof(buf), "%s %s %dms %s", l.ok ? "OK" : ng.c_str(), l.label.c_str(), l.ms, l.detail.c_str());
            lines.push_back(buf);
        }
    }
    // device info
    lines.push_back(std::string(i18n::tr(i18n::K_STATUS_WIFI)) + ": " +
                    i18n::tr(wifi_mgr::connected() ? i18n::K_CONNECTED_STATE : i18n::K_OFFLINE) +
                    "  " + i18n::tr(i18n::K_RSSI) + " " + std::to_string(wifi_mgr::rssi()) +
                    "  IP " + wifi_mgr::ip());
    snprintf(buf, sizeof(buf), "%s: %lu  %s: %lu", i18n::tr(i18n::K_FREE_HEAP), (unsigned long)ESP.getFreeHeap(),
             i18n::tr(i18n::K_FREE_PSRAM), (unsigned long)ESP.getFreePsram());
    lines.push_back(buf);
    snprintf(buf, sizeof(buf), "%s: %lu ms", i18n::tr(i18n::K_UPTIME), (unsigned long)millis());
    lines.push_back(buf);
    lines.push_back(std::string(i18n::tr(i18n::K_VISITOR_ID)) + ": " + settings::visitor());
    lines.push_back(std::string(i18n::tr(i18n::K_NTP)) + ": " +
                    i18n::tr(wifi_mgr::timeSynced() ? i18n::K_SYNCED : i18n::K_NOT_SYNCED));
    app->markDirty();
}

void DiagScreen::onEnter() {
    if (started) return;
    started = true;
    header1 = "PodTube T-Deck";
    header2 = "hl=" + settings::hl() + " gl=" + settings::gl();
    run();
}

void DiagScreen::onLeave() {
    if (reqId) { net::Api::cancel(reqId); reqId = 0; }
    wd.stop();
    app->setBusy(false);
}

void DiagScreen::onResume() { app->markDirty(); }

void DiagScreen::tick() {
    if (running && wd.expired()) {
        if (reqId) { net::Api::cancel(reqId); reqId = 0; }
        wd.stop();
        finish(i18n::tr(i18n::K_TIMEOUT), false, nullptr);
    }
}

void DiagScreen::onEvent(const InputEvent& ev) {
    if (scr::isBack(ev)) { app->pop(); return; }
    if (ev.type == InputEvent::Char) {
        if (scr::isLetter(ev, 'r')) { run(); return; }
        nav::handleGlobal(ev);
        return;
    }
    if (ev.type == InputEvent::Key) {
        const int maxTop = std::max(0, (int)lines.size() - kLinesPerPage);
        if (ev.key == InputEvent::K_DOWN) { if (top < maxTop) ++top; app->markDirty(); return; }
        if (ev.key == InputEvent::K_UP) { if (top > 0) --top; app->markDirty(); return; }
    }
    app->markDirty();
}

void DiagScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    c.fillScreen(theme::BG);
    theme::titleFont(c); c.setTextColor(theme::TEXT);
    c.setCursor(8, 20); c.print(i18n::tr(i18n::K_DIAGNOSTICS));
    theme::drawText(c, header1 + "  " + header2, 8, 38, theme::META, &fonts::lgfxJapanGothicP_12);
    int y = kFirstY;
    for (int i = top; i < (int)lines.size() && i < top + kLinesPerPage; ++i) {
        const bool bad = lines[i].rfind("NG", 0) == 0 || lines[i].rfind(i18n::tr(i18n::K_NG), 0) == 0;
        theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, lines[i], 306), 8, y,
                        bad ? theme::ACCENT : theme::TEXT, &fonts::lgfxJapanGothicP_12);
        y += kLineH;
    }
    if (running) scr::drawLoading(c, 8, kFirstY);   // the list is empty while the check runs
    ui::drawFooterHint(c, {{"R", i18n::tr(i18n::K_LBL_RUN)}, {"↑↓", i18n::tr(i18n::K_LBL_SCROLL)},
                           {"Back", i18n::tr(i18n::K_LBL_BACK)}});
}
