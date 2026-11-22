#pragma once
#include "core/app.h"

class TouchCalibScreen : public Screen {
public:
    const char* name() const override { return "TouchCalibScreen"; }
    void onEnter() override;
    void onLeave() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    int sel = 0; // 0 swap,1 invX,2 invY
};