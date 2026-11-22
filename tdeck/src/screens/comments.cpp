#include "screens/comments.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "net/api.h"
#include "core/utf8.h"
#include <memory>

CommentsScreen::CommentsScreen(const std::string& t) : token(t) {}

void CommentsScreen::onEnter() {
    if (!started) {
        started = true;
        load();
    }
}

void CommentsScreen::onLeave() {
    if (reqId) { net::Api::cancel(reqId); reqId = 0; }
    wd.stop();
    app->setBusy(false);
}

void CommentsScreen::onResume() { app->markDirty(); }

void CommentsScreen::load() {
    if (reqId) { net::Api::cancel(reqId); reqId = 0; }
    loading = true;
    error = false;
    app->setBusy(true);
    wd.start();
    reqId = net::Api::comments(token, [this](net::Result<pt::net::CommentsPage> r) {
        reqId = 0;
        loading = false;
        wd.stop();
        app->setBusy(false);
        if (!r.ok) {
            error = true;
            errorMsg = scr::errorText(r.error);
            botcheck = r.error.code == "botcheck";
        } else {
            comments = r.value.comments;
            continuation = r.value.continuation;
            totalText = r.value.totalText;
        }
        app->markDirty();
    });
}

void CommentsScreen::loadMore() {
    if (reqId || continuation.empty()) return;
    loading = true;
    app->setBusy(true);
    wd.start();
    std::string tok = continuation;
    reqId = net::Api::comments(tok, [this](net::Result<pt::net::CommentsPage> r) {
        reqId = 0;
        loading = false;
        wd.stop();
        app->setBusy(false);
        if (r.ok) {
            for (auto& cmt : r.value.comments) comments.push_back(cmt);
            continuation = r.value.continuation;
        } else {
            // Keep the comments already shown; the next scroll to the end retries.
            app->toast(scr::errorText(r.error));
        }
        app->markDirty();
    });
}

void CommentsScreen::onEvent(const InputEvent& ev) {
    if (scr::isBack(ev)) { app->pop(); return; }
    if (ev.type == InputEvent::Char) {
        if (scr::isLetter(ev, 'r')) {
            comments.clear();
            continuation.clear();
            load();
            app->markDirty();
            return;
        }
        nav::handleGlobal(ev);
        return;
    }
    if (ev.type == InputEvent::Key) {
        if (ev.key == InputEvent::K_DOWN) {
            if (scroll + 1 < (int)comments.size()) ++scroll;
            if (scroll >= (int)comments.size() - 2) loadMore();
            app->markDirty();
            return;
        }
        if (ev.key == InputEvent::K_UP) {
            if (scroll > 0) --scroll;
            app->markDirty();
            return;
        }
    }
}

void CommentsScreen::tick() {
    if (loading && wd.expired()) {
        if (reqId) { net::Api::cancel(reqId); reqId = 0; }
        loading = false;
        wd.stop();
        app->setBusy(false);
        if (comments.empty()) {
            error = true;
            errorMsg = i18n::tr(i18n::K_TIMEOUT);
            botcheck = false;
        }
        app->markDirty();
    }
}

void CommentsScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    c.fillScreen(theme::BG);
    theme::drawText(c, i18n::tr(i18n::K_COMMENTS), 4, 20, theme::TEXT, &fonts::lgfxJapanGothicP_16);
    // Server text (totals, authors, bodies): filtered and fitted before drawing.
    theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, totalText, 190), 120, 22,
                    theme::META, &fonts::lgfxJapanGothicP_12);
    if (loading && comments.empty()) {
        scr::drawLoading(c, 8, 40);
        ui::drawFooterHint(c, {{"Back", i18n::tr(i18n::K_LBL_BACK)}});
        return;
    }
    if (error && comments.empty()) {
        scr::drawErrorView(c, 0, 40, 320, errorMsg, botcheck);
        ui::drawFooterHint(c, {{"R", i18n::tr(i18n::K_LBL_RETRY)}, {"Back", i18n::tr(i18n::K_LBL_BACK)}});
        return;
    }
    if (comments.empty()) {
        theme::drawText(c, i18n::tr(i18n::K_NO_COMMENTS), 8, 40, theme::META, &fonts::lgfxJapanGothicP_12);
        ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_SCROLL)}, {"Back", i18n::tr(i18n::K_LBL_BACK)}});
        return;
    }
    // The comments are clipped above the "more" line, which sits just above the footer rule.
    constexpr int kListBottom = ui::kFooterRuleY - 16;   // 207
    const lgfx::IFont* f12 = &fonts::lgfxJapanGothicP_12;
    c.setClipRect(0, 40, 320, kListBottom - 40);
    int y = 44;
    int start = scroll;
    for (int i = 0; i < 6; ++i) {
        int idx = start + i;
        if (idx >= (int)comments.size()) break;
        auto& cm = comments[idx];
        theme::drawText(c, theme::fitText(c, f12, cm.author, 312), 4, y, theme::TEXT, f12);
        theme::drawText(c, theme::fitText(c, f12, cm.published, 190), 4, y + 12, theme::META, f12);
        if (!cm.likes.empty()) {
            theme::drawText(c, theme::fitText(c, f12, cm.likes, 110), 200, y + 12, theme::META, f12);
        }
        // Body: filtered for the font, paragraph breaks kept, then wrapped to three lines.
        const std::string body = ui::drawableText(cm.text, f12, false);
        auto wfn = [&c, f12](const char* s, size_t len) -> int { return theme::charWidth(c, f12, s, len); };
        std::vector<std::string> lines = pt::utf8::wrap(body, 312, 3, wfn);
        int ty = y + 26;
        for (auto& l : lines) { theme::drawText(c, l, 4, ty, theme::TEXT, f12); ty += 12; }
        y = ty + 6;
        if (y > kListBottom) break;
    }
    c.clearClipRect();
    if (!continuation.empty()) {
        theme::drawText(c, i18n::tr(loading ? i18n::K_LOADING : i18n::K_COMMENTS_LOAD_MORE), 4,
                        kListBottom + 1, theme::META, &fonts::lgfxJapanGothicP_12);
    }
    ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_SCROLL)}, {"Back", i18n::tr(i18n::K_LBL_BACK)}});
}
