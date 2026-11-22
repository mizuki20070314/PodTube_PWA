#pragma once
#include "core/app.h"
#include "screens/common.h"
#ifdef ARDUINO
#include "player/download.h"
#endif
#include <string>
#include <vector>

class DownloadsScreen : public Screen {
public:
    const char* name() const override { return "DownloadsScreen"; }
    void onEnter() override;
    void onLeave() override;
    void onPause() override;
    void onResume() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    std::vector<player::download::Item> items;
    int sel = 0;
    int firstRow = 0;
    bool playing = false;
    bool covered = false;
    bool failed = false;        // the file did not start: the error view is shown
    std::string failMsg;
    void reload();
    void applyVideoLayer();
    void keepSelVisible();
    void startItem(int index);  // opens items[index]: playing, or failed with a message
};
