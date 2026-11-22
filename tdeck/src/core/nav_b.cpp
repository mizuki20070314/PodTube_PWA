#include "core/nav.h"
#include "core/app.h"
#include "core/i18n.h"
#include "screens/library.h"
#include "screens/settings.h"
#include "screens/subscriptions.h"
#include "screens/subs_feed.h"
#include <memory>
#include <string>

// Top-level entry screens. Pressing the same shortcut again on that screen
// does nothing, so the stack never fills up with copies of one screen.
namespace nav {
void openLibrary() {
    if (!g_app || std::string(g_app->screenName()) == "LibraryScreen") return;
    g_app->push(std::make_unique<LibraryScreen>());
}
void openSettings() {
    if (!g_app || std::string(g_app->screenName()) == "SettingsScreen") return;
    g_app->push(std::make_unique<SettingsScreen>());
}
void openSubscriptions() {
    if (!g_app || std::string(g_app->screenName()) == "SubscriptionsScreen") return;
    g_app->push(std::make_unique<SubscriptionsScreen>());
}
void openSubsFeed() {
    if (!g_app || std::string(g_app->screenName()) == "SubsFeedScreen") return;
    g_app->push(std::make_unique<SubsFeedScreen>());
}
} // namespace nav
