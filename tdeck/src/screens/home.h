#pragma once
#include "core/app.h"
#include "ui/feedlist.h"
#include "ui/sheet.h"
#include "screens/common.h"
#include <string>
#include <vector>

class HomeScreen : public Screen {
public:
    HomeScreen();
    const char* name() const override { return "HomeScreen"; }
    void onEnter() override;
    void onLeave() override;
    void onResume() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    std::vector<std::string> chips;
    int chipSel = 0;
    int zone = 1; // 0 chips, 1 list
    ui::FeedList feed;
    bool started = false;
    bool loading = false;
    uint32_t lastRefresh = 0;
    uint32_t homeReqId = 0;
    uint32_t moreReqId = 0;
    scr::Watchdog wd;
    scr::Watchdog moreWd;
    // Wi-Fi is associated asynchronously. A fetch issued during setup() used
    // to fail with "offline" before the link was up and cache that error.
    bool waitingForWifi = false;
    uint32_t waitingSince = 0;
    uint32_t lastWifiPoll = 0;
    void load(bool fresh);
    void loadMore();
};
