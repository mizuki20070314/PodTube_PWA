#include "player/download.h"
#ifdef ARDUINO
#include "player/source.h"
#include "player/ptav.h"
#include "net/api.h"
#include "core/settings.h"
#include "hal/sdcard.h"
#include "hal/display.h"
#include <SD.h>
#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include "core/log.h"
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace player { namespace download {

static volatile bool g_cancel = false;
static volatile bool g_running = false;
static uint32_t g_nextId = 1;

static std::string manifestPath() { return "/podtube/downloads/manifest.json"; }
static std::string dlDir() { return "/podtube/downloads"; }

static void ensureDir() {
    if (!SD.exists("/podtube")) SD.mkdir("/podtube");
    if (!SD.exists(dlDir().c_str())) SD.mkdir(dlDir().c_str());
}

static std::vector<Item> readManifest() {
    std::vector<Item> out;
    if (!SD.exists(manifestPath().c_str())) return out;
    File f = SD.open(manifestPath().c_str(), FILE_READ);
    if (!f) return out;
    size_t sz = f.size();
    if (sz == 0 || sz > 64*1024) { f.close(); return out; }
    std::vector<char> buf(sz+1, 0);
    f.read((uint8_t*)buf.data(), sz);
    f.close();
    ArduinoJson::JsonDocument doc;
    if (deserializeJson(doc, buf.data())) return out;
    if (!doc.is<ArduinoJson::JsonArray>()) return out;
    for (auto v : doc.as<ArduinoJson::JsonArray>()) {
        Item it;
        it.videoId = v["videoId"] | std::string();
        it.title = v["title"] | std::string();
        it.author = v["author"] | std::string();
        it.path = v["path"] | std::string();
        it.duration = v["duration"] | 0.0f;
        out.push_back(it);
    }
    return out;
}

static void writeManifest(const std::vector<Item>& items) {
    ensureDir();
    ArduinoJson::JsonDocument doc;
    auto arr = doc.to<ArduinoJson::JsonArray>();
    for (auto& it : items) {
        auto o = arr.add<ArduinoJson::JsonObject>();
        o["videoId"] = it.videoId;
        o["title"] = it.title;
        o["author"] = it.author;
        o["path"] = it.path;
        o["duration"] = it.duration;
    }
    File f = SD.open(manifestPath().c_str(), FILE_WRITE);
    if (!f) return;
    serializeJson(doc, f);
    f.close();
}

static void dlTask(void* pv) {
    // params passed via struct pointer
    struct Params { std::string videoId; pt::net::PlayInfo info; std::function<void(int)> progress; std::function<void(bool,const std::string&)> done; uint32_t id; };
    Params* pp = (Params*)pv;
    g_running = true;
    g_cancel = false;

    std::string err;
    // get sid if missing
    pt::net::PlayInfo info = pp->info;
    if (info.sid.empty()) {
        SemaphoreHandle_t sem = xSemaphoreCreateBinary();
        bool ok = false;
        net::Api::play(pp->videoId, [sem, &info, &ok, &err](net::Result<pt::net::PlayInfo> r) {
            if (r.ok) { info = r.value; ok = true; }
            else err = r.error.message;
            xSemaphoreGive(sem);
        });
        if (xSemaphoreTake(sem, pdMS_TO_TICKS(20000)) != pdTRUE) err = "play timeout";
        vSemaphoreDelete(sem);
        if (!ok && info.sid.empty()) {
            if (pp->done) pp->done(false, err.empty() ? "play failed" : err);
            g_running = false;
            delete pp;
            vTaskDelete(nullptr);
            return;
        }
    }

    // open source
    source::HttpAvSource src;
    source::AvRequest req;
    req.sid = info.sid;
    req.startSec = 0;
    req.w = settings::videoW(); if (req.w <= 0) req.w = 320;
    req.h = settings::videoH(); if (req.h <= 0) req.h = 180;
    req.fps = settings::videoFps(); if (req.fps < 1) req.fps = 10;
    req.q = settings::videoQ();
    req.rate = settings::audioRate();
    req.video = true; req.audio = true;
    req.baseUrl = settings::baseUrl();
    if (!src.open(req, err)) {
        if (pp->done) pp->done(false, err);
        g_running = false;
        delete pp;
        vTaskDelete(nullptr);
        return;
    }

    ensureDir();
    std::string fpath = dlDir() + "/" + pp->videoId + ".ptav";
    // remove existing
    if (SD.exists(fpath.c_str())) SD.remove(fpath.c_str());
    File outf = SD.open(fpath.c_str(), FILE_WRITE);
    if (!outf) {
        if (pp->done) pp->done(false, "file create failed");
        g_running = false;
        delete pp;
        vTaskDelete(nullptr);
        return;
    }

    // 4 KB read buffer on the PSRAM heap, not on the 16 KB dl task stack.
    constexpr size_t kReadBufSize = 4096;
    uint8_t* buf = (uint8_t*)heap_caps_malloc(kReadBufSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) {
        LOGE("download: read buffer alloc failed");
        outf.close();
        src.close();
        SD.remove(fpath.c_str());
        if (pp->done) pp->done(false, "buffer alloc failed");
        g_running = false;
        delete pp;
        vTaskDelete(nullptr);
        return;
    }
    uint32_t lastPts = 0;
    while (!g_cancel) {
        int r = src.read(buf, kReadBufSize, 1000);
        if (r > 0) {
            outf.write(buf, r);
            // track pts via parser (best-effort) using a separate parser
            // We'll update progress based on bytes? Use lastPts from chunk headers by scanning buf? Skip; approximate by time.
            // Instead, parse with ptav parser to get pts:
            // Use a static parser? We'll create one per download and feed.
        } else if (r == 0) {
            // timeout
            continue;
        } else {
            // EOF
            break;
        }
        // progress: we don't have pts here; call with -1 (unknown) 
        if (pp->progress) pp->progress(-1);
    }

    outf.close();
    src.close();

    if (g_cancel) {
        heap_caps_free(buf);
        SD.remove(fpath.c_str());
        if (pp->done) pp->done(false, "cancelled");
        g_running = false;
        delete pp;
        vTaskDelete(nullptr);
        return;
    }

    // Build index by scanning file
    std::string ipath = fpath + ".idx";
    if (SD.exists(ipath.c_str())) SD.remove(ipath.c_str());
    File inf = SD.open(fpath.c_str(), FILE_READ);
    if (inf) {
        pt::ptav::Parser parser;
        uint32_t nextBoundary = 0;
        size_t bytePos = 0;
        std::vector<std::pair<uint32_t,size_t>> idx;
        parser.onChunkBegin = [&](pt::ptav::ChunkType type, uint32_t pts, uint32_t len) -> uint8_t* {
            if (pts >= nextBoundary) {
                while (pts >= nextBoundary) {
                    idx.push_back({nextBoundary/1000, bytePos});
                    nextBoundary += 5000;
                }
            }
            lastPts = pts;
            return nullptr;
        };
        // 4 KB index-scan buffer on the PSRAM heap, not on the dl task stack.
        constexpr size_t kScanBufSize = 4096;
        uint8_t* rbuf = (uint8_t*)heap_caps_malloc(kScanBufSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!rbuf) LOGE("download: index scan buffer alloc failed");
        while (rbuf && inf.available()) {
            size_t rr = inf.read(rbuf, kScanBufSize);
            if (rr == 0) break;
            parser.feed(rbuf, rr);
            bytePos += rr;
        }
        if (rbuf) heap_caps_free(rbuf);
        inf.close();
        // write idx
        File idxf = SD.open(ipath.c_str(), FILE_WRITE);
        if (idxf) {
            for (auto& e : idx) {
                char line[64];
                snprintf(line, sizeof(line), "%u %u\n", (unsigned)e.first, (unsigned)e.second);
                idxf.print(line);
            }
            idxf.close();
        }
    }

    // update manifest
    std::vector<Item> items = readManifest();
    // remove existing entry
    for (auto it = items.begin(); it != items.end();) {
        if (it->videoId == pp->videoId) it = items.erase(it); else ++it;
    }
    Item it;
    it.videoId = pp->videoId;
    it.title = info.title;
    it.author = info.author;
    it.path = fpath;
    it.duration = info.duration;
    items.push_back(it);
    writeManifest(items);

    heap_caps_free(buf);
    if (pp->done) pp->done(true, "");
    g_running = false;
    delete pp;
    vTaskDelete(nullptr);
}

void init() {}

uint32_t start(const std::string& videoId, const pt::net::PlayInfo& info,
               std::function<void(int)> progressCb,
               std::function<void(bool, const std::string&)> doneCb) {
    if (g_running) return 0;
    struct Params { std::string videoId; pt::net::PlayInfo info; std::function<void(int)> progress; std::function<void(bool,const std::string&)> done; uint32_t id; };
    Params* pp = new Params();
    pp->videoId = videoId;
    pp->info = info;
    pp->progress = progressCb;
    pp->done = doneCb;
    pp->id = ++g_nextId;
    // task
    xTaskCreate(dlTask, "dl", 16384, pp, 2, nullptr);
    return pp->id;
}

void cancel(uint32_t id) { g_cancel = true; }
bool isDownloading() { return g_running; }
std::vector<Item> list() { return readManifest(); }
bool removeItem(const std::string& videoId) {
    std::vector<Item> items = readManifest();
    bool removed = false;
    for (auto it = items.begin(); it != items.end();) {
        if (it->videoId == videoId) {
            if (SD.exists(it->path.c_str())) SD.remove(it->path.c_str());
            std::string ip = it->path + ".idx";
            if (SD.exists(ip.c_str())) SD.remove(ip.c_str());
            it = items.erase(it);
            removed = true;
        } else ++it;
    }
    writeManifest(items);
    return removed;
}

} } // namespace
#endif