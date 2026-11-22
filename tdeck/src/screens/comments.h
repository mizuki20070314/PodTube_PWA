#pragma once
#include "core/app.h"
#include "net/models.h"
#include "screens/common.h"
#include <string>
#include <vector>

class CommentsScreen : public Screen {
public:
    const char* name() const override { return "CommentsScreen"; }
    CommentsScreen(const std::string& token);
    void onEnter() override;
    void onLeave() override;
    void onResume() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    std::string token;
    std::vector<pt::net::Comment> comments;
    std::string continuation;
    std::string totalText;
    int scroll = 0;
    bool started = false;
    bool loading = false;
    bool error = false;
    std::string errorMsg;
    bool botcheck = false;
    uint32_t reqId = 0;
    scr::Watchdog wd;
    void load();
    void loadMore();
};
