#pragma once
#include "core/app.h"
#include "net/models.h"
#include "player/player.h"
#include "screens/common.h"
#include <string>
#include <vector>

// Shorts player. Up/Down move to the previous/next short (at the end the next
// batch is requested), Enter/Space play or pause, r reloads, Backspace/ESC leave.
class ShortsScreen : public Screen {
public:
    const char* name() const override { return "ShortsScreen"; }
    ShortsScreen(const std::vector<std::string>& ids, int index = 0);
    void onEnter() override;
    void onLeave() override;
    void onPause() override;
    void onResume() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    std::vector<std::string> ids;
    int index = 0;
    pt::net::VideoItem current{};
    bool loading = false;
    bool error = false;
    bool botcheck = false;
    bool covered = false;
    bool playStarted = false;
    std::string errorMsg;
    uint32_t reqId = 0;
    uint32_t playReqId = 0;
    uint32_t seqReqId = 0;
    scr::Watchdog wd;
    void loadCurrent();
    void cancelCurrent();
    void fail(const std::string& msg, bool bot);
    void applyVideoLayer();
};
