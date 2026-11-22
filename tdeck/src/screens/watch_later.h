#pragma once
#include "core/app.h"
#include "net/models.h"
#include "screens/common.h"
#include <string>
#include <vector>

// Watch later: the local list, plus the account's list when signed in (merged, not stored).
class WatchLaterScreen : public Screen {
public:
    const char* name() const override { return "WatchLaterScreen"; }
    void onEnter() override;
    void onLeave() override;
    void onResume() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    struct Row { std::string id; std::string title; std::string channel; };
    std::vector<Row> rows;
    int sel = 0;
    int firstRow = 0;
    bool started = false;
    uint32_t reqId = 0;
    scr::Watchdog wd;
    void rebuild();
    void loadAccount();
    void keepSelVisible();
};
