#include "screens/search.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "net/api.h"
#include "core/store_codec.h"
#include <memory>

namespace {
constexpr int kRowsTop = 64;     // the first suggestion row
constexpr int kRowPitch = 22;
// Visible suggestion rows: the ones that end above the footer rule (7 rows, the last at y 216).
constexpr int kRows = (ui::kFooterRuleY - kRowsTop) / kRowPitch;
}

SearchScreen::SearchScreen(const std::string& prefill) {
    field.composer = &composer;
    field.text = prefill;
    field.cursor = (int)field.text.size();
    // TextField::handleEvent() commits any kana preedit and then calls this
    // on K_ENTER. Without it the key was consumed with no navigation, so
    // typing a query + Enter appeared to do nothing. The suggestion-zone
    // Enter path (zone == 0) still calls submit(rows[sel]) directly.
    field.onSubmit = [this](const std::string& q) { submit(q); };
    loadHistory();
}

void SearchScreen::onEnter() {
    app->markDirty();
}

void SearchScreen::onLeave() {
    if (sugReqId) {
        net::Api::cancel(sugReqId);
        sugReqId = 0;
    }
    sugWd.stop();
    loadingSug = false;
}

void SearchScreen::onResume() {
    // A search may have been stored by the results screen above.
    loadHistory();
    app->markDirty();
}

void SearchScreen::loadHistory() {
    pt::store::StoreData d = nav::loadStore();
    history = d.searchHistory;
}

void SearchScreen::keepSelVisible() {
    if (sel < firstRow) firstRow = sel;
    if (sel >= firstRow + kRows) firstRow = sel - kRows + 1;
    if (firstRow < 0) firstRow = 0;
}

void SearchScreen::fetchSuggestions(const std::string& q) {
    if (sugReqId) net::Api::cancel(sugReqId);
    loadingSug = true;
    sugWd.start();
    sugReqId = net::Api::suggest(q, [this, q](net::Result<pt::net::Suggestions> r) {
        sugReqId = 0;
        loadingSug = false;
        sugWd.stop();
        if (r.ok && field.fullText() == q) {
            suggestions = r.value.suggestions;
            sel = 0;
            firstRow = 0;
        }
        app->markDirty();
    });
}

void SearchScreen::submit(const std::string& qRaw) {
    std::string q = qRaw;
    // trim
    while (!q.empty() && (q.front()==' '||q.front()=='\t')) q.erase(q.begin());
    while (!q.empty() && (q.back()==' '||q.back()=='\t')) q.pop_back();
    if (q.empty()) return;
    // URL detection
    if (q.find("youtube.com/watch") != std::string::npos || q.find("youtu.be/") != std::string::npos) {
        // extract v
        std::string id;
        size_t pos = q.find("v=");
        if (pos != std::string::npos) {
            id = q.substr(pos+2);
            size_t amp = id.find('&'); if (amp != std::string::npos) id = id.substr(0, amp);
        } else {
            size_t pos2 = q.find("youtu.be/");
            if (pos2 != std::string::npos) {
                id = q.substr(pos2+9);
                size_t qm = id.find('?'); if (qm != std::string::npos) id = id.substr(0, qm);
            }
        }
        if (!id.empty()) {
            // save history
            pt::store::StoreData d = nav::loadStore();
            pt::store::searchHistoryAdd(d, q);
            nav::saveStore(d);
            nav::openVideo(id);
            return;
        }
    }
    // save history
    pt::store::StoreData d = nav::loadStore();
    pt::store::searchHistoryAdd(d, q);
    nav::saveStore(d);
    nav::openSearchResults(q);
}

void SearchScreen::onEvent(const InputEvent& ev) {
    // ESC always goes back. Backspace goes back when the field is empty.
    if (ev.type == InputEvent::Key && ev.key == InputEvent::K_ESC) {
        app->pop();
        return;
    }
    if (ev.type == InputEvent::Key && ev.key == InputEvent::K_MIC) {
        kanaMode = !kanaMode;
        if (kanaMode) field.composer = &composer; else field.composer = nullptr;
        app->markDirty();
        return;
    }
    if (ev.type == InputEvent::Key && ev.key == InputEvent::K_TAB) {
        kanaMode = !kanaMode;
        if (kanaMode) field.composer = &composer; else field.composer = nullptr;
        app->markDirty();
        return;
    }
    if (ev.type == InputEvent::Key && ev.key == InputEvent::K_BACKSPACE &&
        field.text.empty() && field.preedit.empty()) {
        app->pop();
        return;
    }
    // suggestions zone navigation
    std::vector<std::string> rows = field.fullText().empty() ? history : suggestions;
    if (zone == 0 && !rows.empty()) {
        if (ev.type == InputEvent::Key) {
            if (ev.key == InputEvent::K_DOWN) {
                if (sel + 1 < (int)rows.size()) ++sel; else zone = 1;
                keepSelVisible();
                app->markDirty(); return;
            }
            if (ev.key == InputEvent::K_UP) {
                if (sel > 0) --sel;
                keepSelVisible();
                app->markDirty(); return;
            }
            if (ev.key == InputEvent::K_CLICK || ev.key == InputEvent::K_ENTER) {
                submit(rows[sel]);
                return;
            }
            if (ev.key == InputEvent::K_BACKSPACE) { zone = 1; app->markDirty(); return; }
        }
    }
    bool handled = field.handleEvent(ev);
    if (handled) {
        std::string full = field.fullText();
        if (full.empty()) {
            suggestions.clear();
            sel = 0;
            firstRow = 0;
            zone = 1;
        } else {
            // debounce
            debounceUntil = millis() + 300;
            pendingQuery = full;
        }
        if (field.text.empty() && field.preedit.empty()) zone = (history.empty() ? 1 : 0);
        app->markDirty();
        return;
    }
    // switch to suggestions on up? handled by field? no. Use up arrow when empty?
    if (ev.type == InputEvent::Key && ev.key == InputEvent::K_UP && !rows.empty()) {
        zone = 0; sel = 0; firstRow = 0; app->markDirty(); return;
    }
}

void SearchScreen::tick() {
    if (debounceUntil && millis() >= debounceUntil) {
        debounceUntil = 0;
        if (!pendingQuery.empty()) {
            fetchSuggestions(pendingQuery);
            pendingQuery.clear();
        }
    }
    // A suggestion request that does not return must not leave the spinner on.
    if (loadingSug && sugWd.expired()) {
        if (sugReqId) { net::Api::cancel(sugReqId); sugReqId = 0; }
        sugWd.stop();
        loadingSug = false;
        app->markDirty();
    }
}

void SearchScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    c.fillScreen(theme::BG);
    theme::bodyFont(c);
    c.setTextColor(theme::META);
    // Reserve the top 16 px for the status bar.
    c.setCursor(4, 20);
    c.print(kanaMode ? "あ" : "A");
    // text field
    field.draw(c, 24, 18, 292, 22);
    // mode toggle hint
    ui::drawKeyHints(c, 46, {{"Mic/Tab", i18n::tr(i18n::K_LBL_KANA)}}, 4, 312);
    // suggestions/history
    std::vector<std::string> rows = field.fullText().empty() ? history : suggestions;
    if (loadingSug && rows.empty()) {
        // The suggestions are still on their way: say so where they will appear.
        theme::drawText(c, i18n::tr(i18n::K_SUGGEST_LOADING), 10, kRowsTop + 4, theme::META, &fonts::lgfxJapanGothicP_12);
    }
    for (int k = 0; k < kRows && firstRow + k < (int)rows.size(); ++k) {
        int i = firstRow + k;
        int y = kRowsTop + k * kRowPitch;
        bool selected = (zone == 0 && i == sel);
        if (selected) c.fillRoundRect(4, y, 312, 20, 4, theme::FOCUS);
        theme::drawText(c, theme::fitText(c, &fonts::lgfxJapanGothicP_12, rows[i], 296),
                        10, y + 4, theme::TEXT, &fonts::lgfxJapanGothicP_12);
    }
    ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_SUGGEST)}, {"Enter", i18n::tr(i18n::K_LBL_SEARCH)},
                           {"Tab", i18n::tr(i18n::K_LBL_KANA)}, {"Back", i18n::tr(i18n::K_LBL_BACK)}});
}
