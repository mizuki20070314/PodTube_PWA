#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include "net/models.h"

namespace pt { namespace store {

struct HistoryEntry {
    std::string id, title, channel, channelId;
    int durationSec = 0;
    int positionSec = 0;
    long long watchedAt = 0;
};

struct Subscription {
    std::string channelId, name, avatar;
};

struct StoreData {
    std::vector<HistoryEntry> history;
    std::vector<Subscription> subscriptions;
    std::vector<net::VideoItem> watchLater;
    std::vector<std::string> searchHistory;
};

// Serialize to JSON.
std::string serialize(const StoreData& d);

// Deserialize; returns true on success (missing keys tolerated).
bool deserialize(const std::string& json, StoreData& out);

// Mutators with de-dup / caps.
void historyAdd(StoreData& d, const HistoryEntry& e);       // move-to-front by id, cap 200
void watchLaterAdd(StoreData& d, const net::VideoItem& v);   // de-dup by id, append if new
void watchLaterRemove(StoreData& d, const std::string& id);
bool watchLaterContains(const StoreData& d, const std::string& id);
void searchHistoryAdd(StoreData& d, const std::string& q);   // move-to-front, cap 30

}} // namespace pt::store