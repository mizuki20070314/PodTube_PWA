#pragma once
#include "core/app.h"
#include "net/models.h"
#include "screens/common.h"
#include <memory>
#include <string>
#include <vector>

// Watch history: this app's plays when signed out, the account's list merged with them when
// signed in. A row is a 64x36 thumbnail, the title, the channel and a progress bar under the
// thumbnail. Enter plays the row; 'm' or Sym+Enter opens its video menu.
class HistoryScreen : public Screen {
public:
    const char* name() const override { return "HistoryScreen"; }
    void onEnter() override;
    void onLeave() override;
    void onResume() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    struct ThumbSlot;   // the thumbnail of one row (defined in history.cpp)
    struct Row {
        std::string id, title, channel, channelId, thumbUrl;
        int dur = 0;
        int pos = 0;
        bool fromAccount = false;
        std::shared_ptr<ThumbSlot> thumb;
    };
    std::vector<Row> rows;
    int sel = 0;
    int firstRow = 0;
    bool started = false;
    bool confirmClear = false;
    bool loading = false;
    uint32_t accountReqId = 0;
    scr::Watchdog wd;
    void refreshLocal();
    void loadAccount();
    void keepSelVisible();
    void finishAccount(bool ok, const std::vector<pt::net::FeedItem>* merged);
    void openMenu();
    void requestThumb(Row& r);
    void drawRow(lgfx::LGFX_Sprite& c, Row& r, bool focused, int y);
};
