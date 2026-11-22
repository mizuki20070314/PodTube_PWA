#pragma once
#include "core/app.h"
#include "screens/common.h"
#include "ui/menulist.h"

class SettingsScreen : public Screen {
public:
    SettingsScreen();
    const char* name() const override { return "SettingsScreen"; }
    void onEnter() override;
    void onLeave() override;
    void onResume() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    // Row ids (MenuRow::id). Section headers carry no id.
    enum Item { I_LANG, I_BRIGHT, I_KBDBL, I_AUTOSLEEP,
                I_MODE, I_VOLUME, I_VIDEOSIZE, I_FPS, I_QUALITY, I_AUDIORATE,
                I_REGION, I_WIFI, I_SERVER,
                I_HISTPAUSE, I_TOUCH, I_HWTEST, I_DIAG, I_ABOUT };
    ui::MenuList menu_;
    void rebuild();
    void change(int id, int delta);   // Left/Right, or Enter on a value row
    void open(int id);                // Enter on a row with a chevron
};
