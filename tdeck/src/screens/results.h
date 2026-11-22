#pragma once
#include "core/app.h"
#include "ui/feedlist.h"
#include "net/api.h"
#include "ui/sheet.h"
#include "screens/common.h"
#include <string>

class ResultsScreen : public Screen {
public:
    const char* name() const override { return "ResultsScreen"; }
    ResultsScreen(const std::string& q);
    void onEnter() override;
    void onLeave() override;
    void onResume() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    std::string query;
    ui::FeedList feed;
    bool started = false;
    bool loading = false;
    bool showFilters = false;
    ui::Sheet sheet;
    net::SearchFilters filters;
    uint32_t reqId = 0;
    uint32_t moreReqId = 0;
    scr::Watchdog wd;
    void load();
    void loadMore();
    void applyFilters();
};
