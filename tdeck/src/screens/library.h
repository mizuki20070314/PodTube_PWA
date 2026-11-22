#pragma once
#include "core/app.h"
#include "screens/common.h"
#include "ui/menulist.h"

class LibraryScreen : public Screen {
public:
    LibraryScreen();
    const char* name() const override { return "LibraryScreen"; }
    void onEnter() override;
    void onLeave() override;
    void onResume() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    ui::MenuList menu_;   // row id = one of the A_* actions in library.cpp
    void rebuild();
    void activate(int action);
};
