#pragma once
#include "core/app.h"

class AboutScreen : public Screen {
public:
    const char* name() const override { return "AboutScreen"; }
    void onEnter() override;
    void onLeave() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
};