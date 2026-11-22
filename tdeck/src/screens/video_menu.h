#pragma once
#include "core/app.h"
#include "ui/sheet.h"
#include "net/models.h"
#include <string>

// Action sheet for one video. The chosen action runs on the next tick, after
// this menu has been popped: a pushed screen (watch, channel) then sits on the
// screen that opened the menu, and Back returns there.
class VideoMenuScreen : public Screen {
public:
    const char* name() const override { return "VideoMenuScreen"; }
    VideoMenuScreen(const pt::net::VideoItem& v);
    void onEnter() override;
    void onLeave() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    pt::net::VideoItem video;
    ui::Sheet sheet;
    int chosen = -2;   // -2 none, -1 closed, otherwise the sheet row
};
