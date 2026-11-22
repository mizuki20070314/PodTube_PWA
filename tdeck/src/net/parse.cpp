#include "net/parse.h"

#include <ArduinoJson.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <new>
#include <string>
#include <vector>

namespace pt { namespace net {

namespace {
std::string gs(ArduinoJson::JsonVariantConst v, const char* key) {
    if (v[key].is<const char*>()) return std::string(v[key].as<const char*>());
    if (v[key].is<std::string>()) return v[key].as<std::string>();
    return std::string();
}
int gi(ArduinoJson::JsonVariantConst v, const char* key, int d = 0) {
    if (v[key].is<int>()) return v[key].as<int>();
    if (v[key].is<long>()) return (int)v[key].as<long>();
    if (v[key].is<double>()) return (int)v[key].as<double>();
    if (v[key].is<const char*>()) {
        try { return std::stoi(std::string(v[key].as<const char*>())); } catch (...) {}
    }
    return d;
}
double gd(ArduinoJson::JsonVariantConst v, const char* key, double d = 0) {
    if (v[key].is<double>()) return v[key].as<double>();
    if (v[key].is<int>()) return (double)v[key].as<int>();
    if (v[key].is<const char*>()) {
        try { return std::stod(std::string(v[key].as<const char*>())); } catch (...) {}
    }
    return d;
}
bool gb(ArduinoJson::JsonVariantConst v, const char* key, bool d = false) {
    if (v[key].is<bool>()) return v[key].as<bool>();
    return d;
}

ArduinoJson::JsonDocument makeDoc(ArduinoJson::Allocator* alloc) {
    if (alloc) return ArduinoJson::JsonDocument(alloc);
    return ArduinoJson::JsonDocument();
}

void setErr(ApiError* err, const std::string& code, const std::string& msg, int status) {
    if (!err) return;
    err->code = code;
    err->message = msg;
    err->status = status;
}

void extractVisitor(ArduinoJson::JsonVariantConst root, std::string* visitor) {
    if (!visitor) return;
    std::string v = gs(root, "_visitor");
    if (!v.empty()) *visitor = v;
}

VideoItem parseVideo(ArduinoJson::JsonVariantConst v) {
    VideoItem vi;
    vi.id = gs(v, "id");
    vi.title = gs(v, "title");
    vi.channelName = gs(v, "channelName");
    vi.channelId = gs(v, "channelId");
    vi.views = gs(v, "views");
    vi.published = gs(v, "published");
    vi.duration = gs(v, "duration");
    vi.thumbnail = gs(v, "thumbnail");
    vi.durationSec = gi(v, "durationSec", 0);
    vi.isShort = gb(v, "isShort", false);
    vi.isLive = gb(v, "isLive", false);
    return vi;
}

ChannelItem parseChannel(ArduinoJson::JsonVariantConst v) {
    ChannelItem c;
    c.id = gs(v, "id");
    c.name = gs(v, "name");
    c.handle = gs(v, "handle");
    c.avatar = gs(v, "avatar");
    c.subscribers = gs(v, "subscribers");
    c.videoCount = gs(v, "videoCount");
    return c;
}

PlaylistItem parsePlaylist(ArduinoJson::JsonVariantConst v) {
    PlaylistItem p;
    p.id = gs(v, "id");
    p.title = gs(v, "title");
    p.channelName = gs(v, "channelName");
    p.thumbnail = gs(v, "thumbnail");
    p.videoCount = gs(v, "videoCount");
    return p;
}

FeedItem parseFeedItem(ArduinoJson::JsonVariantConst it) {
    FeedItem fi;
    std::string type = gs(it, "type");
    if (type == "video") { fi.type = FeedItemType::Video; fi.video = parseVideo(it["video"]); }
    else if (type == "channel") { fi.type = FeedItemType::Channel; fi.channel = parseChannel(it["channel"]); }
    else if (type == "playlist") { fi.type = FeedItemType::Playlist; fi.playlist = parsePlaylist(it["playlist"]); }
    else if (type == "shorts") {
        fi.type = FeedItemType::Shorts;
        if (it["videos"].is<ArduinoJson::JsonArrayConst>()) {
            for (auto v : it["videos"].as<ArduinoJson::JsonArrayConst>()) {
                fi.videos.push_back(parseVideo(v));
            }
        }
    } else {
        fi.type = FeedItemType::Text;
        fi.text = gs(it, "text");
    }
    return fi;
}

} // namespace

bool parseFeedPage(const char* json, size_t len, FeedPage& out, ApiError* err,
                   ArduinoJson::Allocator* alloc, std::string* visitor) {
    out = FeedPage();
    if (!json) { setErr(err, "bad", "null", 400); return false; }
    ArduinoJson::JsonDocument filter = makeDoc(alloc);
    filter["items"] = true;
    filter["continuation"] = true;
    filter["endpoint"] = true;
    ArduinoJson::JsonDocument doc = makeDoc(alloc);
    ArduinoJson::DeserializationError e = ArduinoJson::deserializeJson(doc, json, len,
        ArduinoJson::DeserializationOption::Filter(filter));
    if (e) { setErr(err, "parse", e.c_str(), 502); return false; }
    extractVisitor(doc.as<ArduinoJson::JsonVariantConst>(), visitor);
    if (doc["items"].is<ArduinoJson::JsonArrayConst>()) {
        for (auto it : doc["items"].as<ArduinoJson::JsonArrayConst>()) {
            out.items.push_back(parseFeedItem(it));
        }
    }
    out.continuation = gs(doc.as<ArduinoJson::JsonVariantConst>(), "continuation");
    out.endpoint = gs(doc.as<ArduinoJson::JsonVariantConst>(), "endpoint");
    return true;
}

bool parseWatchInfo(const char* json, size_t len, WatchInfo& out, ApiError* err,
                    ArduinoJson::Allocator* alloc, std::string* visitor) {
    out = WatchInfo();
    if (!json) { setErr(err, "bad", "null", 400); return false; }
    ArduinoJson::JsonDocument filter = makeDoc(alloc);
    // allow all (filter true recursively) but still filter? We'll allow all for watch (complex nested).
    filter = true;
    ArduinoJson::JsonDocument doc = makeDoc(alloc);
    ArduinoJson::DeserializationError e = ArduinoJson::deserializeJson(doc, json, len,
        ArduinoJson::DeserializationOption::Filter(filter));
    if (e) { setErr(err, "parse", e.c_str(), 502); return false; }
    extractVisitor(doc.as<ArduinoJson::JsonVariantConst>(), visitor);
    auto r = doc.as<ArduinoJson::JsonVariantConst>();
    out.videoId = gs(r, "videoId");
    out.title = gs(r, "title");
    out.views = gs(r, "views");
    out.viewsShort = gs(r, "viewsShort");
    out.date = gs(r, "date");
    out.description = gs(r, "description");
    // chapters parsed from description timestamps
    {
        // helper lambda
        auto parseDur = [](const std::string& tok) -> int {
            // returns seconds or -1
            int h=0,m=0,s=0;
            // count colons
            int colons = 0;
            for (char ch : tok) if (ch == ':') ++colons;
            if (colons == 1) {
                if (sscanf(tok.c_str(), "%d:%d", &m, &s) != 2) return -1;
            } else if (colons == 2) {
                if (sscanf(tok.c_str(), "%d:%d:%d", &h, &m, &s) != 3) return -1;
            } else return -1;
            return h*3600 + m*60 + s;
        };
        std::vector<Chapter> cands;
        std::string desc = out.description;
        // split by \n
        size_t pos = 0;
        while (true) {
            size_t nl = desc.find('\n', pos);
            std::string line = (nl == std::string::npos) ? desc.substr(pos) : desc.substr(pos, nl - pos);
            // trim
            size_t a = line.find_first_not_of(" \t\r");
            size_t b = line.find_last_not_of(" \t\r");
            if (a != std::string::npos) line = line.substr(a, b - a + 1);
            else line.clear();
            if (!line.empty()) {
                std::string s = line;
                if (!s.empty() && (s[0]=='['||s[0]=='(')) s = s.substr(1);
                std::string token;
                size_t i = 0;
                while (i < s.size() && (isdigit((unsigned char)s[i]) || s[i]==':')) { token.push_back(s[i]); ++i; }
                if (token.find(':') != std::string::npos && token.size() <= 8) {
                    int secs = parseDur(token);
                    if (secs >= 0) {
                        std::string rest = s.substr(i);
                        if (!rest.empty() && (rest[0]==']'||rest[0]==')')) rest = rest.substr(1);
                        // trim separators
                        size_t ra = rest.find_first_not_of(" \t-–—:|・.)( ");
                        size_t rb = rest.find_last_not_of(" \t-–—:|・.)( ");
                        std::string title = (ra==std::string::npos) ? std::string() : rest.substr(ra, rb-ra+1);
                        if (title.empty()) title = std::to_string(secs); // placeholder
                        Chapter ch; ch.startSec = secs; ch.title = title;
                        cands.push_back(ch);
                    }
                }
            }
            if (nl == std::string::npos) break;
            pos = nl + 1;
        }
        if (cands.size() >= 2 && cands[0].startSec == 0) {
            bool ok = true;
            for (size_t k = 1; k < cands.size(); ++k) if (cands[k].startSec <= cands[k-1].startSec) { ok = false; break; }
            if (ok) out.chapters = cands;
        }
    }
    out.likeText = gs(r, "likeText");
    if (r["likeCount"].is<int>() || r["likeCount"].is<double>()) {
        out.hasLikeCount = true;
        out.likeCount = gi(r, "likeCount", 0);
    }
    if (r["channel"].is<ArduinoJson::JsonObjectConst>()) {
        out.hasChannel = true;
        out.channel = parseChannel(r["channel"]);
    }
    // chapters parsed from description? Server doesn't provide; leave empty (app parses).
    // related
    if (r["related"].is<ArduinoJson::JsonObjectConst>()) {
        // parse as feed page manually
        FeedPage fp;
        auto rel = r["related"];
        if (rel["items"].is<ArduinoJson::JsonArrayConst>()) {
            for (auto it : rel["items"].as<ArduinoJson::JsonArrayConst>()) {
                fp.items.push_back(parseFeedItem(it));
            }
        }
        fp.continuation = gs(rel, "continuation");
        fp.endpoint = gs(rel, "endpoint");
        out.related = fp;
    }
    out.commentsToken = gs(r, "commentsToken");
    out.commentCount = gs(r, "commentCount");
    if (r["commentSortTokens"].is<ArduinoJson::JsonArrayConst>()) {
        for (auto t : r["commentSortTokens"].as<ArduinoJson::JsonArrayConst>()) {
            WatchInfo::SortToken st;
            st.title = gs(t, "title");
            st.token = gs(t, "token");
            out.commentSortTokens.push_back(st);
        }
    }
    out.queueTitle = gs(r, "queueTitle");
    out.queueIndex = gi(r, "queueIndex", 0);
    if (r["queue"].is<ArduinoJson::JsonArrayConst>()) {
        out.hasPlaylist = true;
        for (auto v : r["queue"].as<ArduinoJson::JsonArrayConst>()) {
            out.queue.push_back(parseVideo(v));
        }
    }
    // chapters: if server provided? no; parse from description in app. But field exists. Leave empty.
    return true;
}

bool parsePlayInfo(const char* json, size_t len, PlayInfo& out, ApiError* err,
                   ArduinoJson::Allocator* alloc, std::string* visitor) {
    out = PlayInfo();
    if (!json) { setErr(err, "bad", "null", 400); return false; }
    ArduinoJson::JsonDocument filter = makeDoc(alloc);
    filter = true;
    ArduinoJson::JsonDocument doc = makeDoc(alloc);
    ArduinoJson::DeserializationError e = ArduinoJson::deserializeJson(doc, json, len,
        ArduinoJson::DeserializationOption::Filter(filter));
    if (e) { setErr(err, "parse", e.c_str(), 502); return false; }
    extractVisitor(doc.as<ArduinoJson::JsonVariantConst>(), visitor);
    auto r = doc.as<ArduinoJson::JsonVariantConst>();
    out.sid = gs(r, "sid");
    out.title = gs(r, "title");
    out.author = gs(r, "author");
    out.channelId = gs(r, "channelId");
    out.thumbnail = gs(r, "thumbnail");
    out.duration = gd(r, "duration", 0);
    out.isLive = gb(r, "isLive", false);
    out.maxHeight = gi(r, "maxHeight", 0);
    out.storyboardSpec = gs(r, "storyboardSpec");
    out.client = gs(r, "client");
    out.hls = gb(r, "hls", false);
    out.progressive = gb(r, "progressive", false);
    if (r["heights"].is<ArduinoJson::JsonArrayConst>()) {
        for (auto h : r["heights"].as<ArduinoJson::JsonArrayConst>()) {
            if (h.is<int>()) out.heights.push_back(h.as<int>());
        }
    }
    if (r["captions"].is<ArduinoJson::JsonArrayConst>()) {
        for (auto c : r["captions"].as<ArduinoJson::JsonArrayConst>()) {
            PlayInfo::Caption cap;
            cap.index = gi(c, "i", 0);
            cap.languageCode = gs(c, "languageCode");
            cap.name = gs(c, "name");
            cap.isAuto = gb(c, "isAuto", false);
            out.captions.push_back(cap);
        }
    }
    if (r["audioTracks"].is<ArduinoJson::JsonArrayConst>()) {
        for (auto a : r["audioTracks"].as<ArduinoJson::JsonArrayConst>()) {
            PlayInfo::AudioTrack at;
            at.id = gs(a, "id");
            at.name = gs(a, "name");
            at.isDefault = gb(a, "isDefault", false);
            out.audioTracks.push_back(at);
        }
    }
    if (r["sizes"].is<ArduinoJson::JsonArrayConst>()) {
        for (auto s : r["sizes"].as<ArduinoJson::JsonArrayConst>()) {
            PlayInfo::Size sz;
            sz.height = gi(s, "height", 0);
            sz.bytes = gi(s, "bytes", 0);
            out.sizes.push_back(sz);
        }
    }
    return true;
}

namespace {
bool numberOf(ArduinoJson::JsonVariantConst v, double& out) {
    if (v.is<double>()) { out = v.as<double>(); return true; }
    if (v.is<int>()) { out = (double)v.as<int>(); return true; }
    return false;
}
}

bool parseCaptionCues(const char* json, size_t len, CaptionList& out, ApiError* err,
                      ArduinoJson::Allocator* alloc, std::string* visitor) {
    out = CaptionList();
    if (!json) { setErr(err, "bad", "null", 400); return false; }
    ArduinoJson::JsonDocument doc = makeDoc(alloc);
    ArduinoJson::DeserializationError e = ArduinoJson::deserializeJson(doc, json, len);
    if (e) { setErr(err, "parse", e.c_str(), 502); return false; }
    extractVisitor(doc.as<ArduinoJson::JsonVariantConst>(), visitor);
    auto r = doc.as<ArduinoJson::JsonVariantConst>();
    if (!r["cues"].is<ArduinoJson::JsonArrayConst>()) { setErr(err, "parse", "no cues", 502); return false; }
    try {
        for (auto c : r["cues"].as<ArduinoJson::JsonArrayConst>()) {
            if (out.cues.size() >= kMaxCaptionCues) break;
            if (!c.is<ArduinoJson::JsonArrayConst>()) continue;
            auto a = c.as<ArduinoJson::JsonArrayConst>();
            if (a.size() < 3) continue;
            double start = 0, end = 0;
            if (!numberOf(a[0], start) || !numberOf(a[1], end)) continue;
            if (!(start >= 0 && start < 1e6)) continue;   // also refuses NaN
            if (!(end >= start)) end = start;
            if (end > 1e6) end = 1e6;
            if (!a[2].is<const char*>()) continue;
            const char* s = a[2].as<const char*>();
            const size_t n = s ? std::strlen(s) : 0;
            if (n == 0) continue;
            CaptionCue cue;
            cue.start = (float)start;
            cue.end = (float)end;
            cue.textOff = (uint32_t)out.text.size();
            cue.textLen = (uint32_t)n;
            out.text.insert(out.text.end(), s, s + n);
            out.cues.push_back(cue);
        }
        std::stable_sort(out.cues.begin(), out.cues.end(),
                         [](const CaptionCue& x, const CaptionCue& y) { return x.start < y.start; });
    } catch (const std::bad_alloc&) {
        out = CaptionList();
        setErr(err, "memory", "out of memory", 0);
        return false;
    }
    return true;
}

bool parseCommentsPage(const char* json, size_t len, CommentsPage& out, ApiError* err,
                       ArduinoJson::Allocator* alloc, std::string* visitor) {
    out = CommentsPage();
    if (!json) { setErr(err, "bad", "null", 400); return false; }
    ArduinoJson::JsonDocument filter = makeDoc(alloc);
    filter = true;
    ArduinoJson::JsonDocument doc = makeDoc(alloc);
    ArduinoJson::DeserializationError e = ArduinoJson::deserializeJson(doc, json, len,
        ArduinoJson::DeserializationOption::Filter(filter));
    if (e) { setErr(err, "parse", e.c_str(), 502); return false; }
    extractVisitor(doc.as<ArduinoJson::JsonVariantConst>(), visitor);
    auto r = doc.as<ArduinoJson::JsonVariantConst>();
    if (r["comments"].is<ArduinoJson::JsonArrayConst>()) {
        for (auto c : r["comments"].as<ArduinoJson::JsonArrayConst>()) {
            Comment cm;
            cm.id = gs(c, "id");
            cm.author = gs(c, "author");
            cm.authorId = gs(c, "authorId");
            cm.avatar = gs(c, "avatar");
            cm.text = gs(c, "text");
            cm.published = gs(c, "published");
            cm.likes = gs(c, "likes");
            cm.isOwner = gb(c, "isOwner", false);
            cm.isPinned = gb(c, "isPinned", false);
            cm.replyCount = gi(c, "replyCount", 0);
            out.comments.push_back(cm);
        }
    }
    out.continuation = gs(r, "continuation");
    out.totalText = gs(r, "totalText");
    if (r["sortTokens"].is<ArduinoJson::JsonArrayConst>()) {
        for (auto t : r["sortTokens"].as<ArduinoJson::JsonArrayConst>()) {
            CommentsPage::SortToken st;
            st.title = gs(t, "title");
            st.token = gs(t, "token");
            out.sortTokens.push_back(st);
        }
    }
    return true;
}

bool parseChannelInfo(const char* json, size_t len, ChannelInfo& out, ApiError* err,
                      ArduinoJson::Allocator* alloc, std::string* visitor) {
    out = ChannelInfo();
    if (!json) { setErr(err, "bad", "null", 400); return false; }
    ArduinoJson::JsonDocument filter = makeDoc(alloc);
    filter = true;
    ArduinoJson::JsonDocument doc = makeDoc(alloc);
    ArduinoJson::DeserializationError e = ArduinoJson::deserializeJson(doc, json, len,
        ArduinoJson::DeserializationOption::Filter(filter));
    if (e) { setErr(err, "parse", e.c_str(), 502); return false; }
    extractVisitor(doc.as<ArduinoJson::JsonVariantConst>(), visitor);
    auto r = doc.as<ArduinoJson::JsonVariantConst>();
    out.id = gs(r, "id");
    out.name = gs(r, "name");
    out.handle = gs(r, "handle");
    out.avatar = gs(r, "avatar");
    out.banner = gs(r, "banner");
    out.subscribers = gs(r, "subscribers");
    out.videoCount = gs(r, "videoCount");
    out.verified = gb(r, "verified", false);
    if (r["tabs"].is<ArduinoJson::JsonArrayConst>()) {
        for (auto t : r["tabs"].as<ArduinoJson::JsonArrayConst>()) {
            ChannelInfo::Tab tab;
            tab.title = gs(t, "title");
            tab.params = gs(t, "params");
            tab.selected = gb(t, "selected", false);
            out.tabs.push_back(tab);
        }
    }
    if (r["firstPage"].is<ArduinoJson::JsonObjectConst>()) {
        // parse firstPage as feed page
        FeedPage fp;
        auto fpv = r["firstPage"];
        if (fpv["items"].is<ArduinoJson::JsonArrayConst>()) {
            for (auto it : fpv["items"].as<ArduinoJson::JsonArrayConst>()) {
                fp.items.push_back(parseFeedItem(it));
            }
        }
        fp.continuation = gs(fpv, "continuation");
        fp.endpoint = gs(fpv, "endpoint");
        out.firstPage = fp;
    }
    return true;
}

bool parsePlaylistInfo(const char* json, size_t len, PlaylistInfo& out, ApiError* err,
                       ArduinoJson::Allocator* alloc, std::string* visitor) {
    out = PlaylistInfo();
    if (!json) { setErr(err, "bad", "null", 400); return false; }
    ArduinoJson::JsonDocument filter = makeDoc(alloc);
    filter = true;
    ArduinoJson::JsonDocument doc = makeDoc(alloc);
    ArduinoJson::DeserializationError e = ArduinoJson::deserializeJson(doc, json, len,
        ArduinoJson::DeserializationOption::Filter(filter));
    if (e) { setErr(err, "parse", e.c_str(), 502); return false; }
    extractVisitor(doc.as<ArduinoJson::JsonVariantConst>(), visitor);
    auto r = doc.as<ArduinoJson::JsonVariantConst>();
    out.id = gs(r, "id");
    out.title = gs(r, "title");
    out.owner = gs(r, "owner");
    out.ownerId = gs(r, "ownerId");
    out.thumbnail = gs(r, "thumbnail");
    if (r["stats"].is<ArduinoJson::JsonArrayConst>()) {
        for (auto s : r["stats"].as<ArduinoJson::JsonArrayConst>()) {
            if (s.is<const char*>()) out.stats.push_back(std::string(s.as<const char*>()));
        }
    }
    if (r["firstPage"].is<ArduinoJson::JsonObjectConst>()) {
        FeedPage fp;
        auto fpv = r["firstPage"];
        if (fpv["items"].is<ArduinoJson::JsonArrayConst>()) {
            for (auto it : fpv["items"].as<ArduinoJson::JsonArrayConst>()) {
                fp.items.push_back(parseFeedItem(it));
            }
        }
        fp.continuation = gs(fpv, "continuation");
        fp.endpoint = gs(fpv, "endpoint");
        out.firstPage = fp;
    }
    return true;
}

bool parseSuggestions(const char* json, size_t len, Suggestions& out, ApiError* err,
                      ArduinoJson::Allocator* alloc, std::string* visitor) {
    out = Suggestions();
    if (!json) { setErr(err, "bad", "null", 400); return false; }
    ArduinoJson::JsonDocument filter = makeDoc(alloc);
    filter["suggestions"] = true;
    ArduinoJson::JsonDocument doc = makeDoc(alloc);
    ArduinoJson::DeserializationError e = ArduinoJson::deserializeJson(doc, json, len,
        ArduinoJson::DeserializationOption::Filter(filter));
    if (e) { setErr(err, "parse", e.c_str(), 502); return false; }
    extractVisitor(doc.as<ArduinoJson::JsonVariantConst>(), visitor);
    auto r = doc.as<ArduinoJson::JsonVariantConst>();
    if (r["suggestions"].is<ArduinoJson::JsonArrayConst>()) {
        for (auto s : r["suggestions"].as<ArduinoJson::JsonArrayConst>()) {
            if (s.is<const char*>()) out.suggestions.push_back(std::string(s.as<const char*>()));
        }
    }
    return true;
}

bool parseDeviceCode(const char* json, size_t len, DeviceCode& out, ApiError* err,
                     ArduinoJson::Allocator* alloc, std::string* visitor) {
    out = DeviceCode();
    if (!json) { setErr(err, "bad", "null", 400); return false; }
    ArduinoJson::JsonDocument filter = makeDoc(alloc);
    filter = true;
    ArduinoJson::JsonDocument doc = makeDoc(alloc);
    ArduinoJson::DeserializationError e = ArduinoJson::deserializeJson(doc, json, len,
        ArduinoJson::DeserializationOption::Filter(filter));
    if (e) { setErr(err, "parse", e.c_str(), 502); return false; }
    extractVisitor(doc.as<ArduinoJson::JsonVariantConst>(), visitor);
    auto r = doc.as<ArduinoJson::JsonVariantConst>();
    out.deviceCode = gs(r, "deviceCode");
    out.userCode = gs(r, "userCode");
    out.verificationUrl = gs(r, "verificationURL");
    if (out.verificationUrl.empty()) out.verificationUrl = gs(r, "verificationUrl");
    out.expiresIn = gi(r, "expiresIn", 0);
    out.interval = gi(r, "interval", 0);
    return true;
}

bool parseTokens(const char* json, size_t len, Tokens& out, ApiError* err,
                 ArduinoJson::Allocator* alloc, std::string* visitor) {
    out = Tokens();
    if (!json) { setErr(err, "bad", "null", 400); return false; }
    ArduinoJson::JsonDocument filter = makeDoc(alloc);
    filter = true;
    ArduinoJson::JsonDocument doc = makeDoc(alloc);
    ArduinoJson::DeserializationError e = ArduinoJson::deserializeJson(doc, json, len,
        ArduinoJson::DeserializationOption::Filter(filter));
    if (e) { setErr(err, "parse", e.c_str(), 502); return false; }
    extractVisitor(doc.as<ArduinoJson::JsonVariantConst>(), visitor);
    auto r = doc.as<ArduinoJson::JsonVariantConst>();
    out.accessToken = gs(r, "accessToken");
    out.refreshToken = gs(r, "refreshToken");
    out.status = gs(r, "status");
    // {"status":"error","message":...} keeps its text, so sign-in can show why the poll failed.
    out.message = gs(r, "message");
    out.expiresIn = gi(r, "expiresIn", 0);
    return true;
}

bool parseApiError(const char* json, size_t len, ApiError& out, ArduinoJson::Allocator* alloc) {
    out = ApiError();
    if (!json) return false;
    ArduinoJson::JsonDocument doc = makeDoc(alloc);
    ArduinoJson::DeserializationError e = ArduinoJson::deserializeJson(doc, json, len);
    if (e) return false;
    auto r = doc.as<ArduinoJson::JsonVariantConst>();
    if (r["error"].is<ArduinoJson::JsonObjectConst>()) {
        auto er = r["error"];
        out.code = gs(er, "code");
        out.message = gs(er, "message");
        out.status = gi(er, "status", 0);
        return true;
    }
    return false;
}

}} // namespace pt::net