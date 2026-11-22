#pragma once
#include "core/app.h"
#include "ui/feedlist.h"
#include "net/models.h"
#include "screens/common.h"
#include <string>
#include <vector>

class PlaylistScreen : public Screen {
public:
    const char* name() const override { return "PlaylistScreen"; }
    PlaylistScreen(const std::string& id);
    void onEnter() override;
    void onLeave() override;
    void onResume() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    std::string playlistId;
    pt::net::PlaylistInfo info{};
    bool started = false;
    bool loaded = false;
    bool loading = false;
    bool error = false;
    std::string errorMsg;
    bool botcheck = false;
    uint32_t reqId = 0;
    uint32_t moreReqId = 0;
    scr::Watchdog wd;
    ui::FeedList feed;
    void load();
    void loadMore();
};
