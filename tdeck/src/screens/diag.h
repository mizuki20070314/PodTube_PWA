#pragma once
#include "core/app.h"
#include "net/api.h"
#include "screens/common.h"
#include <string>
#include <vector>

class DiagScreen : public Screen {
public:
    const char* name() const override { return "DiagScreen"; }
    void onEnter() override;
    void onLeave() override;
    void onResume() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    std::vector<std::string> lines;   // results (the header is kept separately)
    std::string header1, header2;
    int top = 0;                      // first visible line (Up/Down scroll)
    bool started = false;
    bool running = false;
    uint32_t reqId = 0;
    scr::Watchdog wd;
    void run();
    void finish(const std::string& serverErr, bool haveServer, const net::Api::DiagInfo* info);
};
