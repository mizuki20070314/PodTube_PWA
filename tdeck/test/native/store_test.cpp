#include "test.h"
#include "core/store_codec.h"
#include "net/models.h"

using namespace pt::store;

TEST(store_roundtrip) {
    StoreData d;
    HistoryEntry h; h.id="v1"; h.title="t"; h.channel="c"; h.channelId="UC1"; h.durationSec=100; h.positionSec=50; h.watchedAt=123;
    historyAdd(d, h);
    Subscription s; s.channelId="UC1"; s.name="chan"; s.avatar="a";
    d.subscriptions.push_back(s);
    pt::net::VideoItem v; v.id="v2"; v.title="w"; v.channelName="c"; d.watchLater.push_back(v);
    searchHistoryAdd(d, "q1");
    std::string j = serialize(d);
    StoreData d2;
    ASSERT_TRUE(deserialize(j, d2));
    ASSERT_EQ(d2.history.size(), (size_t)1);
    ASSERT_STR_EQ(d2.history[0].id, "v1");
    ASSERT_EQ(d2.history[0].positionSec, 50);
    ASSERT_EQ(d2.subscriptions.size(), (size_t)1);
    ASSERT_EQ(d2.watchLater.size(), (size_t)1);
    ASSERT_EQ(d2.searchHistory.size(), (size_t)1);
}

TEST(store_history_dedup_cap) {
    StoreData d;
    for (int i = 0; i < 210; ++i) {
        HistoryEntry h; h.id = "v" + std::to_string(i); h.watchedAt = i;
        historyAdd(d, h);
    }
    ASSERT_EQ(d.history.size(), (size_t)200);
    // move-to-front dedup
    HistoryEntry h; h.id = "v209"; h.title = "dup";
    historyAdd(d, h);
    ASSERT_STR_EQ(d.history[0].id, "v209");
    ASSERT_STR_EQ(d.history[0].title, "dup");
}

TEST(store_search_cap) {
    StoreData d;
    for (int i = 0; i < 40; ++i) searchHistoryAdd(d, "q" + std::to_string(i));
    ASSERT_EQ(d.searchHistory.size(), (size_t)30);
    searchHistoryAdd(d, "q0"); // move to front
    ASSERT_STR_EQ(d.searchHistory[0], "q0");
}