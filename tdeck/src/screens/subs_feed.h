#pragma once
#include "core/app.h"
#include "ui/feedlist.h"
#include "screens/common.h"
#include <string>
#include <vector>

// Latest videos of the subscribed channels (up to 40 channels per request).
class SubsFeedScreen : public Screen {
public:
    const char* name() const override { return "SubsFeedScreen"; }
    void onEnter() override;
    void onLeave() override;
    void onResume() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    ui::FeedList feed;
    bool started = false;
    bool loading = false;
    uint32_t chanReqId = 0;   // account subscriptions / channels
    uint32_t chanReqId2 = 0;  // fallback: account channels
    uint32_t feedReqId = 0;   // subsfeed
    scr::Watchdog wd;
    void load();
    void stopAll();
    void doLoad(const std::vector<pt::net::ChannelItem>& chans);
};
