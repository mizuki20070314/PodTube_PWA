#include "core/store_codec.h"

#include <ArduinoJson.h>
#include <string>

namespace pt { namespace store {

namespace {
namespace AJ = ArduinoJson;
}

std::string serialize(const StoreData& d) {
    AJ::JsonDocument doc;
    auto arr = doc["history"].to<AJ::JsonArray>();
    for (auto& h : d.history) {
        auto o = arr.add<AJ::JsonObject>();
        o["id"] = h.id;
        o["title"] = h.title;
        o["channel"] = h.channel;
        o["channelId"] = h.channelId;
        o["durationSec"] = h.durationSec;
        o["positionSec"] = h.positionSec;
        o["watchedAt"] = h.watchedAt;
    }
    auto sarr = doc["subscriptions"].to<AJ::JsonArray>();
    for (auto& s : d.subscriptions) {
        auto o = sarr.add<AJ::JsonObject>();
        o["channelId"] = s.channelId;
        o["name"] = s.name;
        o["avatar"] = s.avatar;
    }
    auto warr = doc["watchLater"].to<AJ::JsonArray>();
    for (auto& v : d.watchLater) {
        auto o = warr.add<AJ::JsonObject>();
        o["id"] = v.id;
        o["title"] = v.title;
        o["channelName"] = v.channelName;
        o["channelId"] = v.channelId;
        o["thumbnail"] = v.thumbnail;
        o["duration"] = v.duration;
        o["durationSec"] = v.durationSec;
        o["isShort"] = v.isShort;
        o["isLive"] = v.isLive;
    }
    auto sh = doc["searchHistory"].to<AJ::JsonArray>();
    for (auto& q : d.searchHistory) sh.add(q);
    std::string out;
    AJ::serializeJson(doc, out);
    return out;
}

bool deserialize(const std::string& json, StoreData& out) {
    out = StoreData();
    if (json.empty()) return true;
    AJ::JsonDocument doc;
    AJ::DeserializationError e = AJ::deserializeJson(doc, json);
    if (e) return false;
    if (doc["history"].is<AJ::JsonArray>()) {
        for (auto h : doc["history"].as<AJ::JsonArray>()) {
            HistoryEntry he;
            he.id = h["id"] | std::string();
            he.title = h["title"] | std::string();
            he.channel = h["channel"] | std::string();
            he.channelId = h["channelId"] | std::string();
            he.durationSec = h["durationSec"] | 0;
            he.positionSec = h["positionSec"] | 0;
            he.watchedAt = h["watchedAt"] | 0LL;
            out.history.push_back(he);
        }
    }
    if (doc["subscriptions"].is<AJ::JsonArray>()) {
        for (auto s : doc["subscriptions"].as<AJ::JsonArray>()) {
            Subscription su;
            su.channelId = s["channelId"] | std::string();
            su.name = s["name"] | std::string();
            su.avatar = s["avatar"] | std::string();
            out.subscriptions.push_back(su);
        }
    }
    if (doc["watchLater"].is<AJ::JsonArray>()) {
        for (auto v : doc["watchLater"].as<AJ::JsonArray>()) {
            net::VideoItem vi;
            vi.id = v["id"] | std::string();
            vi.title = v["title"] | std::string();
            vi.channelName = v["channelName"] | std::string();
            vi.channelId = v["channelId"] | std::string();
            vi.thumbnail = v["thumbnail"] | std::string();
            vi.duration = v["duration"] | std::string();
            vi.durationSec = v["durationSec"] | 0;
            vi.isShort = v["isShort"] | false;
            vi.isLive = v["isLive"] | false;
            out.watchLater.push_back(vi);
        }
    }
    if (doc["searchHistory"].is<AJ::JsonArray>()) {
        for (auto q : doc["searchHistory"].as<AJ::JsonArray>()) {
            if (q.is<const char*>()) out.searchHistory.push_back(std::string(q.as<const char*>()));
        }
    }
    return true;
}

void historyAdd(StoreData& d, const HistoryEntry& e) {
    for (size_t i = 0; i < d.history.size(); ++i) {
        if (d.history[i].id == e.id) { d.history.erase(d.history.begin() + i); break; }
    }
    d.history.insert(d.history.begin(), e);
    if (d.history.size() > 200) d.history.resize(200);
}

void watchLaterAdd(StoreData& d, const net::VideoItem& v) {
    for (auto& x : d.watchLater) if (x.id == v.id) return;
    d.watchLater.push_back(v);
}

void watchLaterRemove(StoreData& d, const std::string& id) {
    for (size_t i = 0; i < d.watchLater.size(); ++i) {
        if (d.watchLater[i].id == id) { d.watchLater.erase(d.watchLater.begin() + i); break; }
    }
}

bool watchLaterContains(const StoreData& d, const std::string& id) {
    for (auto& x : d.watchLater) if (x.id == id) return true;
    return false;
}

void searchHistoryAdd(StoreData& d, const std::string& q) {
    if (q.empty()) return;
    for (size_t i = 0; i < d.searchHistory.size(); ++i) {
        if (d.searchHistory[i] == q) { d.searchHistory.erase(d.searchHistory.begin() + i); break; }
    }
    d.searchHistory.insert(d.searchHistory.begin(), q);
    if (d.searchHistory.size() > 30) d.searchHistory.resize(30);
}

}} // namespace pt::store