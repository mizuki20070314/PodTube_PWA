#include "net/api.h"
#include "net/thumbs.h"
#include "core/settings.h"
#include "core/wifi_mgr.h"
#include "core/app.h"
#include "core/log.h"
#include <ArduinoJson.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <esp_heap_caps.h>
#include <set>
#include <mutex>
#include <memory>

namespace net {

static uint32_t s_nextId = 1;
static QueueHandle_t s_queue = nullptr;
static TaskHandle_t s_task = nullptr;
static std::mutex s_cancel_mtx;
static std::set<uint32_t> s_cancelled;

// Report real stack usage once a minute so the board can confirm the 16 KB
// API worker stack is enough for the mbedTLS handshake.
static void logStackHwmOnce_(const char* tag) {
    static unsigned long last = 0;
    unsigned long now = millis();
    if (now - last < 60000) return;
    last = now;
    UBaseType_t words = uxTaskGetStackHighWaterMark(NULL);
    LOGI("%s: stack high-water-mark %u words (%u bytes free)",
         tag, (unsigned)words, (unsigned)(words * sizeof(StackType_t)));
}

static void workerFn(void* pv) {
    for (;;) {
        void* ptr = nullptr;
        if (xQueueReceive(s_queue, &ptr, portMAX_DELAY) == pdTRUE && ptr) {
            auto* job = (std::function<void()>*)ptr;
            (*job)();
            delete job;
            logStackHwmOnce_("net_api");
        }
    }
}

void Api::init() {
    if (!s_queue) s_queue = xQueueCreate(64, sizeof(void*));
    if (!s_task && s_queue) {
        // 16 KB (was 12 KB). This is the only TLS user now, so give the
        // handshake plenty of stack; put both buffers in internal RAM
        // explicitly instead of relying on default malloc routing.
        static StaticTask_t* taskBuf = nullptr;
        static StackType_t* stackBuf = nullptr;
        if (!stackBuf) stackBuf = (StackType_t*)heap_caps_malloc(16384, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (!taskBuf) taskBuf = (StaticTask_t*)heap_caps_malloc(sizeof(StaticTask_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (stackBuf && taskBuf) {
            s_task = xTaskCreateStaticPinnedToCore(workerFn, "net_api",
                         16384 / sizeof(StackType_t), nullptr, 2, stackBuf, taskBuf, 0);
        }
        if (!s_task) LOGE("api: static task create failed (no internal RAM)");
    }
}

void Api::cancel(uint32_t id) {
    std::lock_guard<std::mutex> lk(s_cancel_mtx);
    s_cancelled.insert(id);
}

bool Api::isCancelled(uint32_t id) {
    std::lock_guard<std::mutex> lk(s_cancel_mtx);
    return s_cancelled.count(id) > 0;
}

static std::string jsonEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default: out.push_back(c); break;
        }
    }
    return out;
}

static std::string urlEncode(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') out.push_back((char)c);
        else { out.push_back('%'); out.push_back(hex[c >> 4]); out.push_back(hex[c & 15]); }
    }
    return out;
}

static std::string buildUrl(const std::string& route, const std::map<std::string, std::string>& params) {
    std::string base = settings::baseUrl();
    while (!base.empty() && base.back() == '/') base.pop_back();
    std::string url = base + "/api.cgi/" + route;
    bool first = true;
    for (auto& kv : params) {
        if (kv.second.empty()) continue;
        url += first ? "?" : "&";
        first = false;
        url += urlEncode(kv.first) + "=" + urlEncode(kv.second);
    }
    return url;
}

static std::map<std::string, std::string> baseHeaders() {
    std::map<std::string, std::string> h;
    h["X-PT-Key"] = settings::accessKey();
    h["X-PT-Hl"] = settings::hl();
    h["X-PT-Gl"] = settings::gl();
    std::string v = settings::visitor();
    if (!v.empty()) h["X-PT-Visitor"] = v;
    return h;
}

static std::string refreshAccessToken() {
    if (settings::refreshToken().empty()) return "";
    std::string url = buildUrl("auth/refresh", {});
    auto headers = baseHeaders();
    std::string body = "{\"refreshToken\":\"" + jsonEscape(settings::refreshToken()) + "\"}";
    std::vector<uint8_t> b(body.begin(), body.end());
    http::Response resp;
    std::string err;
    if (!http::request("POST", url, headers, b, resp, err, 64 * 1024, 20000)) return "";
    if (resp.status < 200 || resp.status >= 300) { http::freeResponse(resp); return ""; }
    ::pt::net::PsramAllocator alloc;
    pt::net::Tokens t;
    pt::net::ApiError ae;
    std::string vis;
    bool ok = parseTokens((const char*)resp.body, resp.bodyLen, t, &ae, &alloc, &vis);
    http::freeResponse(resp);
    if (!ok) return "";
    if (!t.accessToken.empty()) return t.accessToken;
    return "";
}

template <typename T>
static void doRequest(uint32_t id,
                      const std::string& method,
                      const std::string& route,
                      const std::map<std::string, std::string>& params,
                      const std::string& bodyJson,
                      bool auth,
                      const std::function<bool(const char*, size_t, T&, pt::net::ApiError*, ArduinoJson::Allocator*, std::string*)>& parser,
                      std::function<void(Result<T>)> cb) {
    if (Api::isCancelled(id)) return;
    if (!wifi_mgr::connected()) {
        Result<T> r; r.ok = false; r.error = {"offline", "offline", 0};
        if (!Api::isCancelled(id)) g_app->post([cb, r, id]() { if (!Api::isCancelled(id)) cb(r); });
        return;
    }
    std::string url = buildUrl(route, params);
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (Api::isCancelled(id)) return;
        auto headers = baseHeaders();
        if (auth) {
            std::string token = settings::accessToken();
            if (token.empty() && !settings::refreshToken().empty()) {
                token = refreshAccessToken();
                if (!token.empty()) settings::setAccessToken(token);
            }
            if (!token.empty()) headers["X-PT-Token"] = token;
        }
        std::vector<uint8_t> body(bodyJson.begin(), bodyJson.end());
        http::Response resp;
        std::string err;
        bool ok = http::request(method, url, headers, body, resp, err, 256 * 1024, 20000);
        if (!ok) {
            Result<T> r; r.ok = false;
            r.error.code = wifi_mgr::connected() ? "timeout" : "offline";
            r.error.message = err;
            r.error.status = resp.status;
            if (!Api::isCancelled(id)) g_app->post([cb, r, id]() { if (!Api::isCancelled(id)) cb(r); });
            http::freeResponse(resp);
            return;
        }
        // 401 refresh
        if (resp.status == 401 && auth && !settings::refreshToken().empty()) {
            ::pt::net::PsramAllocator alloc;
            pt::net::ApiError ae;
            parseApiError((const char*)resp.body, resp.bodyLen, ae, &alloc);
            if (ae.code == "auth" && attempt == 0) {
                std::string nt = refreshAccessToken();
                http::freeResponse(resp);
                if (!nt.empty()) { settings::setAccessToken(nt); continue; }
                Result<T> r; r.ok = false; r.error = ae.code.empty() ? pt::net::ApiError{"auth", "auth", 401} : ae;
                if (!Api::isCancelled(id)) g_app->post([cb, r, id]() { if (!Api::isCancelled(id)) cb(r); });
                return;
            }
        }
        std::string newVisitor;
        ::pt::net::PsramAllocator alloc;
        T value{};
        pt::net::ApiError ae;
        bool parsed = parser ? parser((const char*)resp.body, resp.bodyLen, value, &ae, &alloc, &newVisitor) : true;
        if (!newVisitor.empty() && newVisitor != settings::visitor()) settings::setVisitor(newVisitor);

        Result<T> r;
        if (resp.status >= 200 && resp.status < 300 && parsed) {
            r.ok = true;
            r.value = std::move(value);
        } else {
            r.ok = false;
            if (resp.body && resp.bodyLen > 0) {
                ::pt::net::PsramAllocator alloc2;
                pt::net::ApiError e2;
                if (parseApiError((const char*)resp.body, resp.bodyLen, e2, &alloc2)) ae = e2;
            }
            if (ae.code.empty()) { ae.code = "http"; ae.message = "HTTP " + std::to_string(resp.status); ae.status = resp.status; }
            if (ae.status == 0) ae.status = resp.status;
            r.error = ae;
        }
        http::freeResponse(resp);
        if (!Api::isCancelled(id)) g_app->post([cb, r, id]() { if (!Api::isCancelled(id)) cb(r); });
        return;
    }
}

static void enqueue(std::function<void()>* job) {
    if (!s_queue) Api::init();
    xQueueSend(s_queue, &job, portMAX_DELAY);
}

// ---------- public methods ----------

uint32_t Api::init(std::function<void(Result<InitInfo>)> cb) {
    uint32_t id = s_nextId++;
    auto job = new std::function<void()>([id, cb]() {
        auto parser = [](const char* json, size_t len, InitInfo& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            std::unique_ptr<ArduinoJson::JsonDocument> doc(alloc ? new ArduinoJson::JsonDocument(alloc) : new ArduinoJson::JsonDocument());
            auto e = deserializeJson(*doc, json, len);
            if (e) { if (err) { err->code = "parse"; err->message = e.c_str(); } return false; }
            InitInfo info;
            info.version = (*doc)["version"] | "";
            info.visitor = (*doc)["visitor"] | "";
            info.hl = (*doc)["hl"] | "";
            info.gl = (*doc)["gl"] | "";
            info.time = (*doc)["time"] | 0;
            if (vis && !info.visitor.empty()) *vis = info.visitor;
            out = info;
            return true;
        };
        doRequest<InitInfo>(id, "GET", "init", {}, "", false, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::home(const std::vector<std::string>& seenIds, bool fresh, std::function<void(Result<pt::net::FeedPage>)> cb) {
    uint32_t id = s_nextId++;
    std::vector<std::string> seen = seenIds;
    bool fr = fresh;
    bool auth = !settings::accessToken().empty() || !settings::refreshToken().empty();
    auto job = new std::function<void()>([id, seen, fr, auth, cb]() {
        std::string body = "{\"seen\":[";
        for (size_t i = 0; i < seen.size(); ++i) { if (i) body += ","; body += "\"" + jsonEscape(seen[i]) + "\""; }
        body += "],\"fresh\":" + std::string(fr ? "true" : "false") + "}";
        auto parser = [](const char* json, size_t len, pt::net::FeedPage& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            return parseFeedPage(json, len, out, err, alloc, vis);
        };
        doRequest<pt::net::FeedPage>(id, "POST", "home", {}, body, auth, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::continuation(const std::string& token, const std::string& endpoint, std::function<void(Result<pt::net::FeedPage>)> cb) {
    uint32_t id = s_nextId++;
    std::string tok = token, ep = endpoint;
    bool auth = (endpoint == "tv");
    auto job = new std::function<void()>([id, tok, ep, auth, cb]() {
        std::string body = "{\"token\":\"" + jsonEscape(tok) + "\",\"endpoint\":\"" + jsonEscape(ep) + "\"}";
        auto parser = [](const char* json, size_t len, pt::net::FeedPage& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            return parseFeedPage(json, len, out, err, alloc, vis);
        };
        doRequest<pt::net::FeedPage>(id, "POST", "continuation", {}, body, auth, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::search(const std::string& q, const SearchFilters& f, std::function<void(Result<pt::net::FeedPage>)> cb) {
    uint32_t id = s_nextId++;
    SearchFilters ff = f;
    std::string qq = q;
    auto job = new std::function<void()>([id, qq, ff, cb]() {
        std::map<std::string, std::string> params;
        params["q"] = qq;
        if (ff.sort) params["sort"] = std::to_string(ff.sort);
        if (ff.date) params["date"] = std::to_string(ff.date);
        if (ff.kind) params["kind"] = std::to_string(ff.kind);
        if (ff.dur) params["dur"] = std::to_string(ff.dur);
        if (ff.live) params["live"] = "1";
        if (ff.hd) params["hd"] = "1";
        if (ff.subtitles) params["cc"] = "1";
        if (ff.fourK) params["4k"] = "1";
        auto parser = [](const char* json, size_t len, pt::net::FeedPage& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            return parseFeedPage(json, len, out, err, alloc, vis);
        };
        doRequest<pt::net::FeedPage>(id, "GET", "search", params, "", false, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::suggest(const std::string& q, std::function<void(Result<pt::net::Suggestions>)> cb) {
    uint32_t id = s_nextId++;
    std::string qq = q;
    auto job = new std::function<void()>([id, qq, cb]() {
        std::map<std::string, std::string> params; params["q"] = qq;
        auto parser = [](const char* json, size_t len, pt::net::Suggestions& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            return parseSuggestions(json, len, out, err, alloc, vis);
        };
        doRequest<pt::net::Suggestions>(id, "GET", "suggest", params, "", false, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::watch(const std::string& v, const std::string& list, std::function<void(Result<pt::net::WatchInfo>)> cb) {
    uint32_t id = s_nextId++;
    std::string vv = v, ll = list;
    auto job = new std::function<void()>([id, vv, ll, cb]() {
        std::map<std::string, std::string> params; params["v"] = vv; if (!ll.empty()) params["list"] = ll;
        auto parser = [](const char* json, size_t len, pt::net::WatchInfo& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            return parseWatchInfo(json, len, out, err, alloc, vis);
        };
        doRequest<pt::net::WatchInfo>(id, "GET", "watch", params, "", false, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::play(const std::string& v, std::function<void(Result<pt::net::PlayInfo>)> cb) {
    uint32_t id = s_nextId++;
    std::string vv = v;
    auto job = new std::function<void()>([id, vv, cb]() {
        std::map<std::string, std::string> params; params["v"] = vv;
        auto parser = [](const char* json, size_t len, pt::net::PlayInfo& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            return parsePlayInfo(json, len, out, err, alloc, vis);
        };
        doRequest<pt::net::PlayInfo>(id, "GET", "play", params, "", false, parser, cb);
    });
    enqueue(job);
    return id;
}

bool Api::playBlocking(const std::string& v, pt::net::PlayInfo& out, pt::net::ApiError& err) {
    // Must be called off the UI thread.
    SemaphoreHandle_t sem = xSemaphoreCreateBinary();
    bool ok = false;
    uint32_t id = Api::play(v, [sem, &out, &ok, &err](Result<pt::net::PlayInfo> r) {
        if (r.ok) { out = r.value; ok = true; }
        else { err = r.error; }
        xSemaphoreGive(sem);
    });
    (void)id;
    if (xSemaphoreTake(sem, pdMS_TO_TICKS(20000)) != pdTRUE) {
        err.code = "timeout"; err.message = "play timeout"; err.status = 0;
    }
    vSemaphoreDelete(sem);
    return ok;
}

uint32_t Api::captions(const std::string& sid, int index, const std::string& tlang,
                       std::function<void(Result<pt::net::CaptionList>)> cb) {
    uint32_t id = s_nextId++;
    std::string ss = sid, tl = tlang;
    auto job = new std::function<void()>([id, ss, index, tl, cb]() {
        std::map<std::string, std::string> params;
        params["sid"] = ss;
        params["i"] = std::to_string(index);
        if (!tl.empty()) params["tlang"] = tl;
        auto parser = [](const char* json, size_t len, pt::net::CaptionList& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            return parseCaptionCues(json, len, out, err, alloc, vis);
        };
        doRequest<pt::net::CaptionList>(id, "GET", "captions", params, "", false, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::channel(const std::string& id_, std::function<void(Result<pt::net::ChannelInfo>)> cb) {
    uint32_t id = s_nextId++;
    std::string ii = id_;
    auto job = new std::function<void()>([id, ii, cb]() {
        std::map<std::string, std::string> params; params["id"] = ii;
        auto parser = [](const char* json, size_t len, pt::net::ChannelInfo& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            return parseChannelInfo(json, len, out, err, alloc, vis);
        };
        doRequest<pt::net::ChannelInfo>(id, "GET", "channel", params, "", false, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::channelTab(const std::string& id_, const std::string& params_, std::function<void(Result<pt::net::FeedPage>)> cb) {
    uint32_t id = s_nextId++;
    std::string ii = id_, pp = params_;
    auto job = new std::function<void()>([id, ii, pp, cb]() {
        std::map<std::string, std::string> params; params["id"] = ii; params["params"] = pp;
        auto parser = [](const char* json, size_t len, pt::net::FeedPage& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            return parseFeedPage(json, len, out, err, alloc, vis);
        };
        doRequest<pt::net::FeedPage>(id, "GET", "channeltab", params, "", false, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::playlist(const std::string& id_, std::function<void(Result<pt::net::PlaylistInfo>)> cb) {
    uint32_t id = s_nextId++;
    std::string ii = id_;
    auto job = new std::function<void()>([id, ii, cb]() {
        std::map<std::string, std::string> params; params["id"] = ii;
        auto parser = [](const char* json, size_t len, pt::net::PlaylistInfo& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            return parsePlaylistInfo(json, len, out, err, alloc, vis);
        };
        doRequest<pt::net::PlaylistInfo>(id, "GET", "playlist", params, "", false, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::comments(const std::string& token, std::function<void(Result<pt::net::CommentsPage>)> cb) {
    uint32_t id = s_nextId++;
    std::string tok = token;
    auto job = new std::function<void()>([id, tok, cb]() {
        std::string body = "{\"token\":\"" + jsonEscape(tok) + "\"}";
        auto parser = [](const char* json, size_t len, pt::net::CommentsPage& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            return parseCommentsPage(json, len, out, err, alloc, vis);
        };
        doRequest<pt::net::CommentsPage>(id, "POST", "comments", {}, body, false, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::reelSeq(const std::string& seed, std::function<void(Result<std::vector<std::string>>)> cb) {
    uint32_t id = s_nextId++;
    std::string ss = seed;
    auto job = new std::function<void()>([id, ss, cb]() {
        std::map<std::string, std::string> params; params["seed"] = ss;
        auto parser = [](const char* json, size_t len, std::vector<std::string>& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            std::unique_ptr<ArduinoJson::JsonDocument> doc(alloc ? new ArduinoJson::JsonDocument(alloc) : new ArduinoJson::JsonDocument());
            auto e = deserializeJson(*doc, json, len);
            if (e) { if (err) { err->code = "parse"; err->message = e.c_str(); } return false; }
            std::vector<std::string> ids;
            for (JsonVariant v : (*doc)["ids"].as<JsonArray>()) ids.push_back(v.as<std::string>());
            if (vis && doc->containsKey("_visitor")) *vis = (*doc)["_visitor"].as<std::string>();
            out = ids;
            return true;
        };
        doRequest<std::vector<std::string>>(id, "GET", "reel/seq", params, "", false, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::reelItem(const std::string& v, std::function<void(Result<pt::net::VideoItem>)> cb) {
    uint32_t id = s_nextId++;
    std::string vv = v;
    auto job = new std::function<void()>([id, vv, cb]() {
        std::map<std::string, std::string> params; params["v"] = vv;
        auto parser = [](const char* json, size_t len, pt::net::VideoItem& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            std::unique_ptr<ArduinoJson::JsonDocument> doc(alloc ? new ArduinoJson::JsonDocument(alloc) : new ArduinoJson::JsonDocument());
            auto e = deserializeJson(*doc, json, len);
            if (e) { if (err) { err->code = "parse"; err->message = e.c_str(); } return false; }
            pt::net::VideoItem vi;
            // The server returns a video object; fields may be nested under "video"
            JsonObject o = doc->as<JsonObject>();
            if (o.containsKey("video")) o = o["video"].as<JsonObject>();
            vi.id = o["id"] | "";
            vi.title = o["title"] | "";
            vi.channelName = o["channelName"] | "";
            vi.channelId = o["channelId"] | "";
            vi.views = o["views"] | "";
            vi.published = o["published"] | "";
            vi.duration = o["duration"] | "";
            vi.thumbnail = o["thumbnail"] | "";
            vi.isShort = o["isShort"] | false;
            vi.isLive = o["isLive"] | false;
            if (vis && doc->containsKey("_visitor")) *vis = (*doc)["_visitor"].as<std::string>();
            out = vi;
            return true;
        };
        doRequest<pt::net::VideoItem>(id, "GET", "reel/item", params, "", false, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::authDevice(std::function<void(Result<pt::net::DeviceCode>)> cb) {
    uint32_t id = s_nextId++;
    auto job = new std::function<void()>([id, cb]() {
        auto parser = [](const char* json, size_t len, pt::net::DeviceCode& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            return parseDeviceCode(json, len, out, err, alloc, vis);
        };
        doRequest<pt::net::DeviceCode>(id, "POST", "auth/device", {}, "{}", false, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::authPoll(const std::string& deviceCode, std::function<void(Result<pt::net::Tokens>)> cb) {
    uint32_t id = s_nextId++;
    std::string dc = deviceCode;
    auto job = new std::function<void()>([id, dc, cb]() {
        std::string body = "{\"deviceCode\":\"" + jsonEscape(dc) + "\"}";
        auto parser = [](const char* json, size_t len, pt::net::Tokens& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            return parseTokens(json, len, out, err, alloc, vis);
        };
        doRequest<pt::net::Tokens>(id, "POST", "auth/poll", {}, body, false, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::authRefresh(const std::string& refreshToken, std::function<void(Result<pt::net::Tokens>)> cb) {
    uint32_t id = s_nextId++;
    std::string rt = refreshToken;
    auto job = new std::function<void()>([id, rt, cb]() {
        std::string body = "{\"refreshToken\":\"" + jsonEscape(rt) + "\"}";
        auto parser = [](const char* json, size_t len, pt::net::Tokens& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            return parseTokens(json, len, out, err, alloc, vis);
        };
        doRequest<pt::net::Tokens>(id, "POST", "auth/refresh", {}, body, false, parser, cb);
    });
    enqueue(job);
    return id;
}

// acct/*
uint32_t Api::acctBrowse(const std::string& browseId, std::function<void(Result<pt::net::FeedPage>)> cb) {
    uint32_t id = s_nextId++;
    std::string bid = browseId;
    auto job = new std::function<void()>([id, bid, cb]() {
        std::string body = "{\"browseId\":\"" + jsonEscape(bid) + "\"}";
        auto parser = [](const char* json, size_t len, pt::net::FeedPage& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            return parseFeedPage(json, len, out, err, alloc, vis);
        };
        doRequest<pt::net::FeedPage>(id, "POST", "acct/browse", {}, body, true, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::acctLike(const std::string& v, const std::string& status, std::function<void(Result<bool>)> cb) {
    uint32_t id = s_nextId++;
    std::string vv = v, st = status;
    auto job = new std::function<void()>([id, vv, st, cb]() {
        std::string body = "{\"v\":\"" + jsonEscape(vv) + "\",\"status\":\"" + jsonEscape(st) + "\"}";
        auto parser = [](const char* json, size_t len, bool& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            out = true; return true;
        };
        doRequest<bool>(id, "POST", "acct/like", {}, body, true, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::acctSubscribe(const std::string& id_, bool on, std::function<void(Result<bool>)> cb) {
    uint32_t id = s_nextId++;
    std::string ii = id_;
    auto job = new std::function<void()>([id, ii, on, cb]() {
        std::string body = "{\"id\":\"" + jsonEscape(ii) + "\",\"on\":" + std::string(on ? "true" : "false") + "}";
        auto parser = [](const char* json, size_t len, bool& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            out = true; return true;
        };
        doRequest<bool>(id, "POST", "acct/subscribe", {}, body, true, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::acctSubscriptions(std::function<void(Result<std::vector<pt::net::ChannelItem>>)> cb) {
    uint32_t id = s_nextId++;
    auto job = new std::function<void()>([id, cb]() {
        auto parser = [](const char* json, size_t len, std::vector<pt::net::ChannelItem>& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            std::unique_ptr<ArduinoJson::JsonDocument> doc(alloc ? new ArduinoJson::JsonDocument(alloc) : new ArduinoJson::JsonDocument());
            auto e = deserializeJson(*doc, json, len);
            if (e) { if (err) { err->code = "parse"; err->message = e.c_str(); } return false; }
            std::vector<pt::net::ChannelItem> list;
            for (JsonVariant v : (*doc)["channels"].as<JsonArray>()) {
                pt::net::ChannelItem ci;
                if (v.is<JsonObject>()) {
                    ci.id = v["id"] | "";
                    ci.name = v["name"] | "";
                    ci.handle = v["handle"] | "";
                    ci.avatar = v["avatar"] | "";
                    ci.subscribers = v["subscribers"] | "";
                    ci.videoCount = v["videoCount"] | "";
                }
                list.push_back(ci);
            }
            if (vis && doc->containsKey("_visitor")) *vis = (*doc)["_visitor"].as<std::string>();
            out = list;
            return true;
        };
        doRequest<std::vector<pt::net::ChannelItem>>(id, "GET", "acct/subscriptions", {}, "", true, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::acctChannels(std::function<void(Result<std::vector<pt::net::ChannelItem>>)> cb) {
    uint32_t id = s_nextId++;
    auto job = new std::function<void()>([id, cb]() {
        auto parser = [](const char* json, size_t len, std::vector<pt::net::ChannelItem>& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            std::unique_ptr<ArduinoJson::JsonDocument> doc(alloc ? new ArduinoJson::JsonDocument(alloc) : new ArduinoJson::JsonDocument());
            auto e = deserializeJson(*doc, json, len);
            if (e) { if (err) { err->code = "parse"; err->message = e.c_str(); } return false; }
            std::vector<pt::net::ChannelItem> list;
            JsonArray arr = (*doc)["channels"].as<JsonArray>();
            for (JsonObject o : arr) {
                pt::net::ChannelItem ci;
                ci.id = o["id"] | "";
                ci.name = o["name"] | "";
                ci.handle = o["handle"] | "";
                ci.avatar = o["avatar"] | "";
                ci.subscribers = o["subscribers"] | "";
                ci.videoCount = o["videoCount"] | "";
                list.push_back(ci);
            }
            if (vis && doc->containsKey("_visitor")) *vis = (*doc)["_visitor"].as<std::string>();
            out = list;
            return true;
        };
        doRequest<std::vector<pt::net::ChannelItem>>(id, "GET", "acct/channels", {}, "", true, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::acctPlaylist(const std::string& id_, std::function<void(Result<pt::net::PlaylistInfo>)> cb) {
    uint32_t id = s_nextId++;
    std::string ii = id_;
    auto job = new std::function<void()>([id, ii, cb]() {
        std::map<std::string, std::string> params; params["id"] = ii;
        auto parser = [](const char* json, size_t len, pt::net::PlaylistInfo& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            return parsePlaylistInfo(json, len, out, err, alloc, vis);
        };
        doRequest<pt::net::PlaylistInfo>(id, "GET", "acct/playlist", params, "", true, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::acctEditPlaylist(const std::string& id_, const std::string& v, bool add, std::function<void(Result<bool>)> cb) {
    uint32_t id = s_nextId++;
    std::string ii = id_, vv = v;
    bool aa = add;
    auto job = new std::function<void()>([id, ii, vv, aa, cb]() {
        std::string body = "{\"id\":\"" + jsonEscape(ii) + "\",\"v\":\"" + jsonEscape(vv) + "\",\"add\":" + std::string(aa ? "true" : "false") + "}";
        auto parser = [](const char* json, size_t len, bool& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            out = true; return true;
        };
        doRequest<bool>(id, "POST", "acct/editplaylist", {}, body, true, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::acctTrackStart(const std::string& v, const std::string& cpn, int position, std::function<void(Result<bool>)> cb) {
    uint32_t id = s_nextId++;
    std::string vv = v, cc = cpn;
    int pos = position;
    auto job = new std::function<void()>([id, vv, cc, pos, cb]() {
        std::string body = "{\"v\":\"" + jsonEscape(vv) + "\",\"cpn\":\"" + jsonEscape(cc) + "\",\"position\":" + std::to_string(pos) + "}";
        auto parser = [](const char* json, size_t len, bool& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            out = true; return true;
        };
        doRequest<bool>(id, "POST", "acct/track/start", {}, body, true, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::acctTrackEnd(const std::string& wt, const std::string& cpn, int from, int to, std::function<void(Result<bool>)> cb) {
    uint32_t id = s_nextId++;
    std::string ww = wt, cc = cpn;
    int f = from, t = to;
    auto job = new std::function<void()>([id, ww, cc, f, t, cb]() {
        std::string body = "{\"wt\":" + (ww.empty() ? "null" : "\"" + jsonEscape(ww) + "\"") + ",\"cpn\":\"" + jsonEscape(cc) + "\",\"from\":" + std::to_string(f) + ",\"to\":" + std::to_string(t) + "}";
        auto parser = [](const char* json, size_t len, bool& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            out = true; return true;
        };
        doRequest<bool>(id, "POST", "acct/track/end", {}, body, true, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::acctProfile(std::function<void(Result<pt::net::ChannelItem>)> cb) {
    uint32_t id = s_nextId++;
    auto job = new std::function<void()>([id, cb]() {
        auto parser = [](const char* json, size_t len, pt::net::ChannelItem& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            std::unique_ptr<ArduinoJson::JsonDocument> doc(alloc ? new ArduinoJson::JsonDocument(alloc) : new ArduinoJson::JsonDocument());
            auto e = deserializeJson(*doc, json, len);
            if (e) { if (err) { err->code = "parse"; err->message = e.c_str(); } return false; }
            pt::net::ChannelItem ci;
            ci.id = (*doc)["id"] | "";
            ci.name = (*doc)["name"] | "";
            ci.handle = (*doc)["handle"] | "";
            ci.avatar = (*doc)["avatar"] | "";
            if (vis && doc->containsKey("_visitor")) *vis = (*doc)["_visitor"].as<std::string>();
            out = ci;
            return true;
        };
        doRequest<pt::net::ChannelItem>(id, "GET", "acct/profile", {}, "", true, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::acctWatchState(const std::string& v, std::function<void(Result<std::string>)> cb) {
    uint32_t id = s_nextId++;
    std::string vv = v;
    auto job = new std::function<void()>([id, vv, cb]() {
        std::map<std::string, std::string> params; params["v"] = vv;
        auto parser = [](const char* json, size_t len, std::string& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            out = "ok"; return true;
        };
        doRequest<std::string>(id, "GET", "acct/watchstate", params, "", true, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::acctSubscribed(const std::string& id_, std::function<void(Result<bool>)> cb) {
    uint32_t id = s_nextId++;
    std::string ii = id_;
    auto job = new std::function<void()>([id, ii, cb]() {
        std::map<std::string, std::string> params; params["id"] = ii;
        auto parser = [](const char* json, size_t len, bool& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            // parse {"subscribed": bool}
            std::unique_ptr<ArduinoJson::JsonDocument> doc(alloc ? new ArduinoJson::JsonDocument(alloc) : new ArduinoJson::JsonDocument());
            auto e = deserializeJson(*doc, json, len);
            if (e) { if (err) { err->code = "parse"; err->message = e.c_str(); } return false; }
            out = (*doc)["subscribed"] | false;
            if (vis && doc->containsKey("_visitor")) *vis = (*doc)["_visitor"].as<std::string>();
            return true;
        };
        doRequest<bool>(id, "GET", "acct/subscribed", params, "", true, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::subsFeed(const std::vector<pt::net::ChannelItem>& channels, std::function<void(Result<pt::net::FeedPage>)> cb) {
    uint32_t id = s_nextId++;
    std::vector<pt::net::ChannelItem> chs = channels;
    auto job = new std::function<void()>([id, chs, cb]() {
        // build body
        std::string body = "{\"channels\":[";
        for (size_t i = 0; i < chs.size(); ++i) {
            if (i) body += ",";
            body += "{\"id\":\"" + jsonEscape(chs[i].id) + "\",\"name\":\"" + jsonEscape(chs[i].name) + "\",\"avatar\":\"" + jsonEscape(chs[i].avatar) + "\"}";
        }
        body += "]}";
        auto parser = [](const char* json, size_t len, pt::net::FeedPage& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            std::unique_ptr<ArduinoJson::JsonDocument> doc(alloc ? new ArduinoJson::JsonDocument(alloc) : new ArduinoJson::JsonDocument());
            auto e = deserializeJson(*doc, json, len);
            if (e) { if (err) { err->code = "parse"; err->message = e.c_str(); } return false; }
            pt::net::FeedPage page;
            for (JsonVariant v : (*doc)["videos"].as<JsonArray>()) {
                pt::net::FeedItem fi;
                fi.type = pt::net::FeedItemType::Video;
                pt::net::VideoItem vi;
                if (v.is<JsonObject>()) {
                    JsonObject o = v.as<JsonObject>();
                    vi.id = o["id"] | "";
                    vi.title = o["title"] | "";
                    vi.channelName = o["channelName"] | "";
                    vi.channelId = o["channelId"] | "";
                    vi.views = o["views"] | "";
                    vi.published = o["published"] | "";
                    vi.duration = o["duration"] | "";
                    vi.thumbnail = o["thumbnail"] | "";
                    vi.isShort = o["isShort"] | false;
                    vi.isLive = o["isLive"] | false;
                    if (o.containsKey("durationSec")) vi.durationSec = o["durationSec"] | 0;
                }
                fi.video = vi;
                page.items.push_back(fi);
            }
            if (vis && doc->containsKey("_visitor")) *vis = (*doc)["_visitor"].as<std::string>();
            out = page;
            return true;
        };
        doRequest<pt::net::FeedPage>(id, "POST", "subsfeed", {}, body, false, parser, cb);
    });
    enqueue(job);
    return id;
}

uint32_t Api::diag(std::function<void(Result<Api::DiagInfo>)> cb) {
    uint32_t id = s_nextId++;
    auto job = new std::function<void()>([id, cb]() {
        auto parser = [](const char* json, size_t len, Api::DiagInfo& out, pt::net::ApiError* err, ArduinoJson::Allocator* alloc, std::string* vis) -> bool {
            std::unique_ptr<ArduinoJson::JsonDocument> doc(alloc ? new ArduinoJson::JsonDocument(alloc) : new ArduinoJson::JsonDocument());
            auto e = deserializeJson(*doc, json, len);
            if (e) { if (err) { err->code = "parse"; err->message = e.c_str(); } return false; }
            DiagInfo info;
            info.version = (*doc)["version"] | "";
            info.visitor = (*doc)["visitor"] | "";
            info.hl = (*doc)["hl"] | "";
            info.gl = (*doc)["gl"] | "";
            for (JsonVariant v : (*doc)["lines"].as<JsonArray>()) {
                Api::DiagLine l;
                l.label = v["label"] | "";
                l.ok = v["ok"] | false;
                l.ms = v["ms"] | 0;
                l.detail = v["detail"] | "";
                info.lines.push_back(l);
            }
            if (vis && doc->containsKey("_visitor")) *vis = (*doc)["_visitor"].as<std::string>();
            out = info;
            return true;
        };
        doRequest<DiagInfo>(id, "GET", "diag", {}, "", false, parser, cb);
    });
    enqueue(job);
    return id;
}

void Api::debugCommand(const std::string& cmd) {
    // handled by free function net::debugCommand
}

void debugCommand(const std::string& cmd) {
    // Parse "HTTPGET <url>" (direct http/https fetch via the public http API)
    // or "API home" / "API search <q>" / "API play <id>".
    std::string c = cmd;
    // trim leading spaces
    while (!c.empty() && (c.front() == ' ')) c.erase(c.begin());
    if (c.rfind("HTTPGET ", 0) == 0) {
        std::string url = c.substr(8);
        while (!url.empty() && (url.back() == ' ' || url.back() == '\r' || url.back() == '\n')) url.pop_back();
        if (url.empty()) { Serial.println("HTTPGET: usage: HTTPGET <url>"); return; }
        bool secure = url.rfind("https://", 0) == 0;
        std::string scheme = secure ? "https" : "http";
        // Extract host for the DNS lookup log (strip scheme, port, path).
        std::string s = url;
        if (s.rfind("https://", 0) == 0) s.erase(0, 8);
        else if (s.rfind("http://", 0) == 0) s.erase(0, 7);
        size_t slash = s.find('/');
        std::string host = (slash == std::string::npos) ? s : s.substr(0, slash);
        size_t colon = host.find(':');
        if (colon != std::string::npos) host = host.substr(0, colon);
        std::string ip = http::resolvedIp(host);
        uint32_t t0 = millis();
        std::string err;
        http::Response resp;
        bool ok = http::request("GET", url, {}, {}, resp, err, 4 * 1024 * 1024, 20000);
        uint32_t dt = millis() - t0;
        std::string ct = "none";
        auto itCT = resp.headers.find("content-type");
        if (itCT != resp.headers.end()) ct = itCT->second;
        Serial.printf("HTTPGET %s: status=%d content-type=%s bytes=%u ms=%u scheme=%s ip=%s%s%s\n",
                      url.c_str(), resp.status, ct.c_str(), (unsigned)resp.bodyLen,
                      (unsigned)dt, scheme.c_str(), ip.empty() ? "-" : ip.c_str(),
                      ok ? "" : " err=", ok ? "" : err.c_str());
        http::freeResponse(resp);
        return;
    }
    if (c.rfind("THUMB ", 0) == 0) {
        // Fetch + decode one thumbnail through the real thumbs worker and log
        // the decoded geometry plus a checksum, so the conductor can prove the
        // decode path independently of the draw path.
        std::string vid = c.substr(6);
        while (!vid.empty() && (vid.back() == ' ' || vid.back() == '\r' || vid.back() == '\n')) vid.pop_back();
        if (vid.empty()) { Serial.println("THUMB: usage: THUMB <videoId>"); return; }
        std::string url = "https://i.ytimg.com/vi/" + vid + "/mqdefault.jpg";
        Serial.printf("THUMB: request %s 80x45\n", url.c_str());
        net::thumbs::request(url, 80, 45, [vid](uint32_t, uint16_t* px, int w, int h) {
            if (!px || w <= 0 || h <= 0) {
                Serial.printf("THUMB %s: FAILED (no decoded pixels)\n", vid.c_str());
                return;
            }
            uint32_t sum = 0;
            for (int i = 0; i < w * h; ++i) sum += px[i];
            Serial.printf("THUMB %s: w=%d h=%d pixels=%d checksum=%u first=%04x last=%04x\n",
                          vid.c_str(), w, h, w * h, (unsigned)sum,
                          (unsigned)px[0], (unsigned)px[w * h - 1]);
        });
        return;
    }
    if (c.rfind("API ", 0) != 0) { Serial.println("debug: not an API command"); return; }
    c.erase(0, 4);
    uint32_t t0 = millis();
    if (c == "home" || c.rfind("home", 0) == 0) {
        std::vector<std::string> seen;
        Api::home(seen, false, [t0](Result<pt::net::FeedPage> r) {
            uint32_t dt = millis() - t0;
            if (r.ok) {
                Serial.printf("API home: items=%u first=%s time=%ums heap=%lu psram=%lu\n",
                    (unsigned)r.value.items.size(),
                    r.value.items.empty() ? "" : r.value.items[0].text.empty() ? (r.value.items[0].type == pt::net::FeedItemType::Video ? r.value.items[0].video.title.c_str() : "") : r.value.items[0].text.c_str(),
                    (unsigned)dt, (unsigned long)ESP.getFreeHeap(), (unsigned long)ESP.getFreePsram());
            } else {
                Serial.printf("API home: ERR %s %s time=%ums\n", r.error.code.c_str(), r.error.message.c_str(), (unsigned)dt);
            }
        });
    } else if (c.rfind("search ", 0) == 0) {
        std::string q = c.substr(7);
        SearchFilters f;
        Api::search(q, f, [t0, q](Result<pt::net::FeedPage> r) {
            uint32_t dt = millis() - t0;
            if (r.ok) {
                Serial.printf("API search '%s': items=%u first=%s time=%ums heap=%lu\n",
                    q.c_str(), (unsigned)r.value.items.size(),
                    r.value.items.empty() ? "" : (r.value.items[0].type == pt::net::FeedItemType::Video ? r.value.items[0].video.title.c_str() : ""),
                    (unsigned)dt, (unsigned long)ESP.getFreeHeap());
            } else {
                Serial.printf("API search: ERR %s %s\n", r.error.code.c_str(), r.error.message.c_str());
            }
        });
    } else if (c.rfind("play ", 0) == 0) {
        std::string vid = c.substr(5);
        Api::play(vid, [t0, vid](Result<pt::net::PlayInfo> r) {
            uint32_t dt = millis() - t0;
            if (r.ok) {
                Serial.printf("API play '%s': sid=%s dur=%.1f heights=%u time=%ums\n",
                    vid.c_str(), r.value.sid.c_str(), r.value.duration, (unsigned)r.value.heights.size(), (unsigned)dt);
            } else {
                Serial.printf("API play: ERR %s %s\n", r.error.code.c_str(), r.error.message.c_str());
            }
        });
    } else {
        Serial.println("debug: unknown API command");
    }
}

} // namespace net