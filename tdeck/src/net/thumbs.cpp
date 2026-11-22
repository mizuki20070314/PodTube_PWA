#ifdef ARDUINO
#include "net/thumbs.h"
#include "net/http.h"
#include "core/app.h"
#include "core/log.h"
#include "core/settings.h"
#include "net/urlenc.h"
#include <JPEGDEC.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_heap_caps.h>
#include <algorithm>
#include <deque>
#include <map>
#include <mutex>
#include <new>
#include <string>
#include <vector>

namespace net { namespace thumbs {

static size_t s_budget = (size_t)(1.5 * 1024 * 1024);
void setBudget(size_t bytes) { s_budget = bytes; }
size_t budget() { return s_budget; }

struct CacheEntry {
    std::string key;
    uint16_t* pixels = nullptr;
    int w = 0, h = 0;
    size_t bytes = 0;
    unsigned long lastUse = 0;
    int pins = 0;          // > 0: a list row or a posted callback still uses the pixels
};

struct PendingCb {
    uint32_t id;
    std::function<void(uint32_t, uint16_t*, int, int)> cb;
    bool cancelled = false;
};

struct InFlight {
    std::string key;
    std::vector<PendingCb> cbs;
};

struct Job {
    uint32_t id = 0;
    std::string url;
    std::string key;               // url#WxH, plus "c" for a cover crop
    int w = 0, h = 0;
    bool cover = false;
    int attempts = 0;              // failed tries so far
    unsigned long notBefore = 0;   // millis() before which the worker leaves the job alone
    std::string relay;             // server image relay URL for a path the host refuses over HTTP; "" = direct
};

// A transient failure is tried this many times in total (the first try included).
static constexpr int kMaxAttempts = 3;

static std::mutex s_mtx;
static std::vector<CacheEntry> s_cache;
static size_t s_cacheBytes = 0;
static std::vector<InFlight> s_inflight;
static std::deque<Job> s_queue;
static TaskHandle_t s_task = nullptr;
static uint32_t s_nextId = 1;
static bool s_schemeLogged = false;

// Thumbnails/avatars are fetched over plain HTTP only. TLS in this worker is
// forbidden: a client handshake needs 6-10 KB of stack and ~57 KB of internal
// RAM, and two concurrent TLS connections were enough to corrupt adjacent
// internal RAM (crypto-DMA LoadProhibited). Only the API host uses TLS. If the
// URL host is not in this allowlist, or the plain fetch fails, the job is
// SKIPPED — there is no https fallback. The skipped URL is logged so we can
// extend this list later (all image hosts seen in the fixtures are covered).
static bool isPlainHttpImageHost_(const std::string& host) {
    return host == "i.ytimg.com" || host == "yt3.ggpht.com"
        || host == "yt3.googleusercontent.com" || host == "lh3.googleusercontent.com";
}

static bool isHttpsUrl_(const std::string& url) {
    return url.rfind("https://", 0) == 0;
}

static std::string toPlainHttp_(const std::string& url) {
    const std::string kHttps = "https://";
    if (url.rfind(kHttps, 0) != 0) return url;
    std::string rest = url.substr(kHttps.size());
    size_t slash = rest.find('/');
    std::string host = (slash == std::string::npos) ? rest : rest.substr(0, slash);
    size_t colon = host.find(':');
    if (colon != std::string::npos) host = host.substr(0, colon);
    if (isPlainHttpImageHost_(host)) return "http://" + rest;
    return url;
}

// The /ytc/ image paths (newer channel and comment avatars) answer HTTP 400 on plain
// http:// on yt3.ggpht.com, yt3.googleusercontent.com and lh3.googleusercontent.com,
// while https:// serves them (GET from the PC, 2026-11-21). The worker has no TLS, so
// such a job is fetched through the server's keyless image relay instead (request()
// builds the relay URL). Avatar paths without /ytc/ answer 200 over plain HTTP.
static bool plainHttpRefusesYtc_(const std::string& httpUrl) {
    const std::string kHttp = "http://";
    if (httpUrl.rfind(kHttp, 0) != 0) return false;
    const std::string rest = httpUrl.substr(kHttp.size());
    const size_t slash = rest.find('/');
    if (slash == std::string::npos) return false;
    const std::string host = rest.substr(0, slash);
    if (rest.compare(slash, 5, "/ytc/") != 0) return false;
    return host == "yt3.ggpht.com" || host == "yt3.googleusercontent.com"
        || host == "lh3.googleusercontent.com";
}

// Logs once per boot which way an image is fetched: directly over plain HTTP, or through the
// server's relay. The route is logged without its query (the image URL is in the query).
static void logPathOnce_(bool relay, const std::string& fetchUrl) {
    static bool s_directLogged = false;
    static bool s_relayLogged = false;
    const std::string route = fetchUrl.substr(0, fetchUrl.find('?'));
    if (relay) {
        if (s_relayLogged) return;
        s_relayLogged = true;
        LOGI("thumbs: image path = server relay %s (keyless; the image host refuses /ytc/ over plain HTTP)",
             route.c_str());
    } else {
        if (s_directLogged) return;
        s_directLogged = true;
        LOGI("thumbs: image path = direct plain HTTP %s", route.c_str());
    }
}

static std::string keyOf_(const std::string& url, int w, int h, bool cover) {
    return url + "#" + std::to_string(w) + "x" + std::to_string(h) + (cover ? "c" : "");
}

// Evict least-recently-used entries that nobody holds. Pinned entries stay: a list
// row or a posted callback still points at their pixels. The budget is then soft.
static void evictIfNeeded(size_t needed) {
    while (s_cacheBytes + needed > s_budget) {
        int idx = -1;
        unsigned long oldest = 0;
        for (size_t i = 0; i < s_cache.size(); ++i) {
            if (s_cache[i].pins > 0) continue;
            if (idx < 0 || s_cache[i].lastUse < oldest) { oldest = s_cache[i].lastUse; idx = (int)i; }
        }
        if (idx < 0) break;
        if (s_cache[idx].pixels) heap_caps_free(s_cache[idx].pixels);
        s_cacheBytes -= s_cache[idx].bytes;
        s_cache.erase(s_cache.begin() + idx);
    }
}

// JPEGDEC holds ~17.8 KB of state. It MUST NOT be a local on the 16 KB thumbs
// worker stack: openRAM() on a stack-resident instance is what blew the stack
// canary right after Home rendered. Allocate exactly ONE instance in PSRAM,
// owned by this single worker, and reuse it for every job. No lock is needed
// because workerFn() is the only caller.
static JPEGDEC* s_jpeg = nullptr;

static JPEGDEC* jpegInstance_() {
    if (s_jpeg) return s_jpeg;
    void* mem = heap_caps_malloc(sizeof(JPEGDEC), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!mem) {
        LOGE("thumbs: PSRAM JPEGDEC alloc failed (%u bytes)", (unsigned)sizeof(JPEGDEC));
        return nullptr;
    }
    s_jpeg = new (mem) JPEGDEC();   // placement new: construct the object in PSRAM
    return s_jpeg;
}

// JPEGDEC is left at its default RGB565_LITTLE_ENDIAN, so pDraw->pPixels is
// native rgb565_t (uint16_t*). The cache therefore holds native little-endian
// RGB565 -- the same convention every pushImage site expects. Do NOT swap bytes
// here: LGFX converts per destination (sprite or panel) at the push site.
struct DecodeCtx { uint16_t* buf; int w; int h; };
static int jpegDrawCb(JPEGDRAW* pDraw) {
    DecodeCtx* ctx = (DecodeCtx*)pDraw->pUser;
    if (!ctx || !ctx->buf) return 1;
    for (int y = 0; y < pDraw->iHeight; ++y) {
        for (int x = 0; x < pDraw->iWidth; ++x) {
            int dx = pDraw->x + x;
            int dy = pDraw->y + y;
            if (dx >= 0 && dy >= 0 && dx < ctx->w && dy < ctx->h) {
                ctx->buf[dy * ctx->w + dx] = pDraw->pPixels[y * pDraw->iWidth + x];
            }
        }
    }
    return 1;
}

// Box-filter the rectangle (rx, ry, rw, rh) of src (sw x sh) into dst (dw x dh).
static void boxScaleRegion(const uint16_t* src, int sw, int sh,
                           int rx, int ry, int rw, int rh,
                           uint16_t* dst, int dw, int dh) {
    for (int y = 0; y < dh; ++y) {
        int sy0 = ry + y * rh / dh;
        int sy1 = ry + (y + 1) * rh / dh;
        if (sy1 <= sy0) sy1 = sy0 + 1;
        for (int x = 0; x < dw; ++x) {
            int sx0 = rx + x * rw / dw;
            int sx1 = rx + (x + 1) * rw / dw;
            if (sx1 <= sx0) sx1 = sx0 + 1;
            long r = 0, g = 0, b = 0, n = 0;
            for (int yy = sy0; yy < sy1 && yy < sh; ++yy) {
                for (int xx = sx0; xx < sx1 && xx < sw; ++xx) {
                    uint16_t p = src[yy * sw + xx];
                    r += (p >> 11) & 31;
                    g += (p >> 5) & 63;
                    b += p & 31;
                    n++;
                }
            }
            if (n == 0) n = 1;
            r /= n; g /= n; b /= n;
            dst[y * dw + x] = (uint16_t)((r << 11) | (g << 5) | b);
        }
    }
}

// Largest centred rectangle of an sw x sh image that has the dw:dh aspect ratio.
static void coverRect(int sw, int sh, int dw, int dh, int& rx, int& ry, int& rw, int& rh) {
    if ((long long)sw * dh > (long long)sh * dw) {   // wider than the target: crop the sides
        rh = sh;
        rw = (int)((long long)sh * dw / dh);
        ry = 0;
        rx = (sw - rw) / 2;
    } else {                                          // taller: crop top and bottom
        rw = sw;
        rh = (int)((long long)sw * dh / dw);
        rx = 0;
        ry = (sh - rh) / 2;
    }
    if (rw < 1) rw = 1;
    if (rh < 1) rh = 1;
}

// Delay before try number `attempt` (1 = first retry).
static unsigned long retryDelayMs_(int attempt) {
    return attempt <= 1 ? 3000UL : 10000UL;
}

// Post one result to the UI thread. Caller holds s_mtx. The pixels are pinned until
// the callback has returned, so the cache cannot free them while the post waits.
static void postResult_(uint32_t id, const std::function<void(uint32_t, uint16_t*, int, int)>& cb,
                        uint16_t* px, int w, int h) {
    if (px) {
        for (auto& e : s_cache) {
            if (e.pixels == px) { e.pins++; break; }
        }
        g_app->post([id, cb, px, w, h]() { cb(id, px, w, h); unpin(px); });
    } else {
        g_app->post([id, cb]() { cb(id, nullptr, 0, 0); });
    }
}

static bool hasLiveWaitersLocked_(const std::string& key) {
    for (auto& inf : s_inflight) {
        if (inf.key != key) continue;
        for (auto& pc : inf.cbs) if (!pc.cancelled) return true;
    }
    return false;
}

// Fail a job for good: every live callback gets nullptr and the in-flight entry goes.
static void failJob_(const std::string& key) {
    std::lock_guard<std::mutex> lk(s_mtx);
    for (auto& inf : s_inflight) {
        if (inf.key != key) continue;
        for (auto& pc : inf.cbs) {
            if (!pc.cancelled) postResult_(pc.id, pc.cb, nullptr, 0, 0);
        }
    }
    s_inflight.erase(std::remove_if(s_inflight.begin(), s_inflight.end(),
                                    [&key](const InFlight& f) { return f.key == key; }),
                     s_inflight.end());
}

// A transient failure (network, timeout, decode): queue another try after a delay
// while somebody still waits for the image. Otherwise the job fails.
static void retryOrFail_(Job job) {
    bool requeue = false;
    {
        std::lock_guard<std::mutex> lk(s_mtx);
        if (job.attempts + 1 < kMaxAttempts && hasLiveWaitersLocked_(job.key)) {
            job.attempts++;
            job.notBefore = millis() + retryDelayMs_(job.attempts);
            LOGW("thumbs: retry %d in %u ms: %s", job.attempts,
                 (unsigned)retryDelayMs_(job.attempts), job.url.c_str());
            s_queue.push_back(job);
            requeue = true;
        }
    }
    if (!requeue) failJob_(job.key);
}

// Answer a job from the cache if the image is there (queued twice, or cached since
// the job was queued). Returns false when the image is not cached.
static bool serveFromCache_(const std::string& key) {
    std::lock_guard<std::mutex> lk(s_mtx);
    for (auto& e : s_cache) {
        if (e.key != key) continue;
        e.lastUse = millis();
        for (auto& inf : s_inflight) {
            if (inf.key != key) continue;
            for (auto& pc : inf.cbs) {
                if (!pc.cancelled) postResult_(pc.id, pc.cb, e.pixels, e.w, e.h);
            }
        }
        s_inflight.erase(std::remove_if(s_inflight.begin(), s_inflight.end(),
                                        [&key](const InFlight& f) { return f.key == key; }),
                         s_inflight.end());
        return true;
    }
    return false;
}

static void processJob(const Job& job) {
    const std::string& key = job.key;

    // Nobody waits any more (cancelled while queued): do not fetch.
    {
        std::lock_guard<std::mutex> lk(s_mtx);
        if (!hasLiveWaitersLocked_(key)) {
            s_inflight.erase(std::remove_if(s_inflight.begin(), s_inflight.end(),
                                            [&key](const InFlight& f) { return f.key == key; }),
                             s_inflight.end());
            return;
        }
    }
    if (serveFromCache_(key)) return;

    // Plain HTTP only. An https URL from an un-rewritten host is skipped —
    // starting a TLS handshake here is what corrupted internal RAM.
    std::string fetchUrl = toPlainHttp_(job.url);
    if (isHttpsUrl_(job.url) && fetchUrl == job.url) {
        LOGW("thumbs: SKIP https thumb (host not in plain-HTTP allowlist): %s", job.url.c_str());
        failJob_(key);
        return;
    }
    if (plainHttpRefusesYtc_(fetchUrl)) {
        // The host refuses this path over plain HTTP: the server's keyless relay fetches it over https
        // (srv/podtube/api.py, route img). Without a relay base there is nothing to try.
        if (job.relay.empty()) {
            LOGW("thumbs: SKIP /ytc/ avatar (no server relay base): %s", job.url.c_str());
            failJob_(key);
            return;
        }
        fetchUrl = job.relay;
        logPathOnce_(true, fetchUrl);
    } else {
        logPathOnce_(false, fetchUrl);
    }

    http::Response resp;
    std::string err;
    std::map<std::string, std::string> hdrs;
    bool ok = http::request("GET", fetchUrl, hdrs, {}, resp, err, 4 * 1024 * 1024, 20000);
    const int status = resp.status;
    if (!ok || status < 200 || status >= 300 || resp.bodyLen == 0) {
        LOGW("thumbs: fetch failed (try %d): %s err=%s status=%d",
             job.attempts + 1, job.url.c_str(), err.c_str(), status);
        http::freeResponse(resp);
        if (status >= 400 && status < 500) failJob_(key);   // gone (404 and friends): retrying will not help
        else retryOrFail_(job);
        return;
    }
    if (!s_schemeLogged) {
        LOGI("thumbs: image fetch scheme = http (TLS never used in thumbs worker)");
        s_schemeLogged = true;
    }

    // decode -- ONE worker-owned JPEGDEC in PSRAM, never on the task stack.
    uint16_t* scaledBuf = nullptr;
    int scaledW = 0, scaledH = 0;
    JPEGDEC* dec = jpegInstance_();
    if (dec && dec->openRAM(resp.body, (int)resp.bodyLen, jpegDrawCb)) {
        // openRAM() memsets the whole JPEGIMAGE, but be explicit about the
        // output format so the reused PSRAM instance can never inherit a
        // different pixel type from an earlier job.
        dec->setPixelType(RGB565_LITTLE_ENDIAN);
        int imgW = dec->getWidth();
        int imgH = dec->getHeight();
        int scale = 1;
        int opts = 0;
        // A cover crop is at least job.w x job.h whenever the decoded image is, so the
        // same test keeps the crop large enough.
        if (imgW / 2 >= job.w && imgH / 2 >= job.h) { scale = 2; opts = JPEG_SCALE_HALF; }
        if (imgW / 4 >= job.w && imgH / 4 >= job.h) { scale = 4; opts = JPEG_SCALE_QUARTER; }
        if (imgW / 8 >= job.w && imgH / 8 >= job.h) { scale = 8; opts = JPEG_SCALE_EIGHTH; }
        // JPEGDEC computes its output size as ceil(imgW / scale) (see iCurW in
        // DecodeJPEG). Match that here; floor would under-allocate by one row
        // or column for images whose dimensions are not divisible by scale.
        scaledW = (imgW + scale - 1) / scale;
        scaledH = (imgH + scale - 1) / scale;
        if (scaledW < 1) scaledW = 1;
        if (scaledH < 1) scaledH = 1;
        scaledBuf = (uint16_t*)heap_caps_malloc((size_t)scaledW * scaledH * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (scaledBuf) {
            DecodeCtx ctx{ scaledBuf, scaledW, scaledH };
            dec->setUserPointer(&ctx);
            dec->decode(0, 0, opts);
        }
        dec->close();
    }

    uint16_t* targetBuf = nullptr;
    if (scaledBuf) {
        targetBuf = (uint16_t*)heap_caps_malloc((size_t)job.w * job.h * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (targetBuf) {
            if (job.cover) {
                int rx = 0, ry = 0, rw = scaledW, rh = scaledH;
                coverRect(scaledW, scaledH, job.w, job.h, rx, ry, rw, rh);
                boxScaleRegion(scaledBuf, scaledW, scaledH, rx, ry, rw, rh, targetBuf, job.w, job.h);
            } else {
                boxScaleRegion(scaledBuf, scaledW, scaledH, 0, 0, scaledW, scaledH, targetBuf, job.w, job.h);
            }
        }
        heap_caps_free(scaledBuf);
        scaledBuf = nullptr;
    }

    http::freeResponse(resp);

    if (!targetBuf) {
        // Decode failed or PSRAM ran out: treated as transient.
        retryOrFail_(job);
        return;
    }

    // cache store, then deliver to every live waiter, in one critical section
    {
        std::lock_guard<std::mutex> lk(s_mtx);
        size_t bytes = (size_t)job.w * job.h * 2;
        evictIfNeeded(bytes);
        CacheEntry e;
        e.key = key;
        e.pixels = targetBuf;
        e.w = job.w;
        e.h = job.h;
        e.bytes = bytes;
        e.lastUse = millis();
        s_cache.push_back(e);
        s_cacheBytes += bytes;
        for (auto& inf : s_inflight) {
            if (inf.key != key) continue;
            for (auto& pc : inf.cbs) {
                if (!pc.cancelled) postResult_(pc.id, pc.cb, targetBuf, job.w, job.h);
            }
        }
        s_inflight.erase(std::remove_if(s_inflight.begin(), s_inflight.end(),
                                        [&key](const InFlight& f) { return f.key == key; }),
                         s_inflight.end());
    }
}

// Real stack usage, reported once a minute so the board can confirm the
// 16 KB worker stack is enough (and that no hidden recursion is eating it).
static void logStackHwmOnce_(const char* tag) {
    static unsigned long last = 0;
    unsigned long now = millis();
    if (now - last < 60000) return;
    last = now;
    UBaseType_t words = uxTaskGetStackHighWaterMark(NULL);
    LOGI("%s: stack high-water-mark %u words (%u bytes free)",
         tag, (unsigned)words, (unsigned)(words * sizeof(StackType_t)));
}

// The first job whose delay has passed. Jobs waiting for a retry stay queued.
static bool popDueJob_(Job& out) {
    std::lock_guard<std::mutex> lk(s_mtx);
    const unsigned long now = millis();
    for (auto it = s_queue.begin(); it != s_queue.end(); ++it) {
        if (it->notBefore <= now) {
            out = *it;
            s_queue.erase(it);
            return true;
        }
    }
    return false;
}

static void workerFn(void* pv) {
    for (;;) {
        Job job;
        if (!popDueJob_(job)) { vTaskDelay(pdMS_TO_TICKS(5)); continue; }
        processJob(job);
        logStackHwmOnce_("thumbs");
    }
}

void init() {
    if (!s_task) {
        // 16 KB (was 8 KB): a mbedTLS client handshake needs ~6-10 KB. The
        // worker no longer does TLS, but the extra headroom is cheap insurance
        // alongside the larger JPEG decode frames. Explicitly internal static
        // buffers — never let these silently land in PSRAM.
        static StaticTask_t* taskBuf = nullptr;
        static StackType_t* stackBuf = nullptr;
        if (!stackBuf) stackBuf = (StackType_t*)heap_caps_malloc(16384, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (!taskBuf) taskBuf = (StaticTask_t*)heap_caps_malloc(sizeof(StaticTask_t), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
        if (stackBuf && taskBuf) {
            s_task = xTaskCreateStaticPinnedToCore(workerFn, "thumbs",
                         16384 / sizeof(StackType_t), nullptr, 1, stackBuf, taskBuf, 0);
        }
        if (!s_task) LOGE("thumbs: static task create failed (no internal RAM)");
    }
}

uint32_t request(const std::string& url, int w, int h, std::function<void(uint32_t, uint16_t*, int, int)> cb, bool cover) {
    uint32_t id = s_nextId++;
    std::string key = keyOf_(url, w, h, cover);
    // Built here, on the UI task: settings::baseUrl() reads the NVS settings, which the worker never touches.
    // Only the paths the image host refuses over plain HTTP need a relay base.
    std::string relay;
    if (plainHttpRefusesYtc_(toPlainHttp_(url))) relay = net::imageRelayUrl(settings::baseUrl(), url);
    std::lock_guard<std::mutex> lk(s_mtx);
    // cache hit?
    for (auto& e : s_cache) {
        if (e.key == key) {
            e.lastUse = millis();
            uint16_t* p = e.pixels;
            int ew = e.w, eh = e.h;
            e.pins++;   // released by the posted callback once it has run
            g_app->post([id, cb, p, ew, eh]() { cb(id, p, ew, eh); unpin(p); });
            return id;
        }
    }
    // in-flight dedup?
    for (auto& inf : s_inflight) {
        if (inf.key == key) {
            inf.cbs.push_back({id, cb, false});
            return id;
        }
    }
    // new
    s_inflight.push_back({key, {{id, cb, false}}});
    Job job;
    job.id = id;
    job.url = url;
    job.key = key;
    job.w = w;
    job.h = h;
    job.cover = cover;
    job.relay = relay;
    // FIFO: requests arrive in visible-row order, so process them in that
    // order. push_front() starved the first rows behind dozens of
    // off-screen thumbnails and made the home list look permanently grey.
    s_queue.push_back(job);
    return id;
}

void touch(const std::string& url, int w, int h, bool cover) {
    std::string key = keyOf_(url, w, h, cover);
    std::lock_guard<std::mutex> lk(s_mtx);
    for (auto& e : s_cache) {
        if (e.key == key) { e.lastUse = millis(); return; }
    }
}

void pin(const uint16_t* px) {
    if (!px) return;
    std::lock_guard<std::mutex> lk(s_mtx);
    for (auto& e : s_cache) {
        if (e.pixels == px) { e.pins++; return; }
    }
}

void unpin(const uint16_t* px) {
    if (!px) return;
    std::lock_guard<std::mutex> lk(s_mtx);
    for (auto& e : s_cache) {
        if (e.pixels == px) {
            if (e.pins > 0) e.pins--;
            return;
        }
    }
}

bool isPending(uint32_t id) {
    if (!id) return false;
    std::lock_guard<std::mutex> lk(s_mtx);
    for (auto& inf : s_inflight) {
        for (auto& pc : inf.cbs) {
            if (pc.id == id && !pc.cancelled) return true;
        }
    }
    return false;
}

void cancel(uint32_t id) {
    if (!id) return;
    std::lock_guard<std::mutex> lk(s_mtx);
    for (size_t k = 0; k < s_inflight.size(); ++k) {
        InFlight& inf = s_inflight[k];
        bool mine = false;
        for (auto& pc : inf.cbs) {
            if (pc.id == id && !pc.cancelled) { pc.cancelled = true; mine = true; }
        }
        if (!mine) continue;
        if (!hasLiveWaitersLocked_(inf.key)) {
            // Nobody waits for this image any more. Drop its queued job (a job that
            // is already fetching finishes on its own) and forget the entry, so a
            // later request for the same URL starts a fresh job. Before this fix the
            // entry stayed, and that later request attached to a job that never ran:
            // the row stayed grey forever.
            const std::string key = inf.key;
            s_queue.erase(std::remove_if(s_queue.begin(), s_queue.end(),
                                         [&key](const Job& j) { return j.key == key; }),
                          s_queue.end());
            s_inflight.erase(s_inflight.begin() + (long)k);
        }
        break;
    }
}

void cancelAll() {
    std::lock_guard<std::mutex> lk(s_mtx);
    s_queue.clear();
    for (auto& inf : s_inflight) for (auto& pc : inf.cbs) pc.cancelled = true;
    s_inflight.clear();
}

} } // namespace
#endif
