#pragma once
#include "core/app.h"
#include "ui/widgets.h"
#include "ui/kana.h"
#include "screens/common.h"
#include <string>
#include <vector>

// Search: a text field (no global letter shortcuts), suggestions or history below it.
// Backspace on an empty field and ESC go back.
class SearchScreen : public Screen {
public:
    const char* name() const override { return "SearchScreen"; }
    SearchScreen(const std::string& prefill = "");
    void onEnter() override;
    void onLeave() override;
    void onResume() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    ui::TextField field;
    ui::RomajiKana composer;
    bool kanaMode = true; // true = kana composer active
    std::vector<std::string> suggestions;
    std::vector<std::string> history;
    int sel = 0;
    int firstRow = 0;
    int zone = 1; // 0 suggestions, 1 field
    uint32_t debounceUntil = 0;
    std::string pendingQuery;
    bool loadingSug = false;
    uint32_t sugReqId = 0;
    scr::Watchdog sugWd;
    void fetchSuggestions(const std::string& q);
    void submit(const std::string& q);
    void loadHistory();
    void keepSelVisible();
};
