#pragma once
#include "core/app.h"
#include "ui/feedlist.h"
#include "net/models.h"
#include "screens/common.h"
#include <string>

class ChannelScreen : public Screen {
public:
    const char* name() const override { return "ChannelScreen"; }
    ChannelScreen(const std::string& id);
    void onEnter() override;
    void onLeave() override;
    void onResume() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    std::string channelId;
    pt::net::ChannelInfo info{};
    bool started = false;
    bool loaded = false;
    bool loading = false;
    bool error = false;
    std::string errorMsg;
    bool botcheck = false;
    int tabSel = 0;
    ui::FeedList feed;
    uint32_t channelReqId = 0;
    uint32_t tabReqId = 0;
    uint32_t moreReqId = 0;
    scr::Watchdog wd;
    void loadChannel();
    void loadTab(int i);
    void loadMore();
};
