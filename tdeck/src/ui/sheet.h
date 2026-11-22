#pragma once
#include <LovyanGFX.hpp>
#include <Arduino.h>
#include <functional>
#include <string>
#include <vector>
#include "core/app.h"
#include "hal/input.h"

namespace ui {
class Sheet {
public:
    std::vector<std::string> items;
    int focus = 0;
    bool visible = true;
    std::function<void(int)> onSelect;
    bool handleEvent(const InputEvent& ev);
    void draw(lgfx::LGFX_Sprite& c, int x, int y, int w, int h);
};
} // namespace ui