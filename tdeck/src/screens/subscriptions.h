#pragma once
#include "core/app.h"
#include "net/models.h"
#include "screens/common.h"
#include <string>
#include <vector>

// Local subscriptions (plus the account's channels when signed in).
class SubscriptionsScreen : public Screen {
public:
    const char* name() const override { return "SubscriptionsScreen"; }
    void onEnter() override;
    void onLeave() override;
    void onResume() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    struct Row { std::string id; std::string name; };
    std::vector<Row> rows;
    int sel = 0;
    int firstRow = 0;
    bool started = false;
    uint32_t channelsReqId = 0;
    uint32_t subsReqId = 0;
    scr::Watchdog wd;
    void rebuild();
    void fetchAccount();
    void mergeAccount(const std::vector<pt::net::ChannelItem>& list);
    void stopFetch();
    void keepSelVisible();
    void importFromSd();
};
