#include "screens/library.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "core/account.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "screens/history.h"
#include "screens/watch_later.h"
#include "screens/downloads.h"
#include "screens/settings.h"
#include "screens/signin.h"
#include "screens/about.h"
#include "screens/common.h"
#include <memory>
#include <string>
#include <utility>
#include <vector>

enum { A_HISTORY=0, A_WATCHLATER, A_SUBSFEED, A_SUBS, A_DOWNLOADS, A_PLAYLISTS, A_SETTINGS, A_SIGNIN, A_ABOUT };

namespace {
constexpr int kListTop = 40;   // the title ends at y 36
}

LibraryScreen::LibraryScreen() {
    menu_.onSelect = [this](int idx) {
        if (idx >= 0 && idx < static_cast<int>(menu_.rows.size())) activate(menu_.rows[idx].id);
    };
}

void LibraryScreen::rebuild() {
    std::vector<ui::MenuRow> rows;
    auto add = [&rows](const std::string& label, int action, ui::Icon icon) {
        ui::MenuRow r;
        r.label = label;
        r.id = action;
        r.icon = icon;
        r.chevron = true;
        rows.push_back(r);
    };
    add(i18n::tr(i18n::K_HISTORY), A_HISTORY, ui::Icon::History);
    add(i18n::tr(i18n::K_WATCH_LATER), A_WATCHLATER, ui::Icon::Bookmark);
    add(i18n::tr(i18n::K_SUBS_FEED), A_SUBSFEED, ui::Icon::Bell);
    add(i18n::tr(i18n::K_SUBSCRIBED_CHANNELS), A_SUBS, ui::Icon::People);
    add(i18n::tr(i18n::K_DOWNLOAD), A_DOWNLOADS, ui::Icon::Download);
    if (account::signedIn()) add(i18n::tr(i18n::K_PLAYLISTS), A_PLAYLISTS, ui::Icon::Playlist);
    add(i18n::tr(i18n::K_SETTINGS), A_SETTINGS, ui::Icon::Gear);
    if (account::signedIn()) {
        // Signed in: the row shows the account name (sign-in can change it).
        const std::string name = account::displayName();
        add(name.empty() ? std::string(i18n::tr(i18n::K_SIGNIN)) : name, A_SIGNIN, ui::Icon::Person);
    } else {
        add(i18n::tr(i18n::K_SIGNIN), A_SIGNIN, ui::Icon::Key);
    }
    add(i18n::tr(i18n::K_ABOUT), A_ABOUT, ui::Icon::Info);
    menu_.setRows(std::move(rows));
}

void LibraryScreen::activate(int a) {
    if (a == A_HISTORY) app->push(std::make_unique<HistoryScreen>());
    else if (a == A_WATCHLATER) app->push(std::make_unique<WatchLaterScreen>());
    else if (a == A_SUBSFEED) nav::openSubsFeed();
    else if (a == A_SUBS) nav::openSubscriptions();
    else if (a == A_DOWNLOADS) app->push(std::make_unique<DownloadsScreen>());
    else if (a == A_PLAYLISTS) app->toast(i18n::tr(i18n::K_COMING_SOON));
    else if (a == A_SETTINGS) nav::openSettings();
    else if (a == A_SIGNIN) app->push(std::make_unique<SignInScreen>());
    else if (a == A_ABOUT) app->push(std::make_unique<AboutScreen>());
    app->markDirty();
}

void LibraryScreen::onEnter() {
    rebuild();
    app->markDirty();
}

void LibraryScreen::onLeave() {}

// Sign-in can change the list (playlists, account name): rebuild, keep the selection.
void LibraryScreen::onResume() {
    rebuild();
    app->markDirty();
}

void LibraryScreen::tick() {
    if (menu_.animate()) app->markDirty();
}

void LibraryScreen::onEvent(const InputEvent& ev) {
    if (scr::isBack(ev)) { app->pop(); return; }
    if (ev.type == InputEvent::Char) {
        nav::handleGlobal(ev);
        return;
    }
    menu_.handleEvent(ev);   // Up/Down move, Enter opens (onSelect)
    app->markDirty();
}

void LibraryScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    c.fillScreen(theme::BG);
    theme::drawText(c, i18n::tr(i18n::K_LIBRARY), 8, 20, theme::TEXT, &fonts::lgfxJapanGothicP_16);
    menu_.draw(c, 0, kListTop, 320, ui::kFooterRuleY - kListTop);
    ui::drawFooterHint(c, {{"↑↓", i18n::tr(i18n::K_LBL_SELECT)}, {"Enter", i18n::tr(i18n::K_LBL_OPEN)},
                           {"Back", i18n::tr(i18n::K_LBL_BACK)}});
}
