#include "player/source.h"
#ifdef ARDUINO
#include "net/api.h"
#include "net/parse.h"
#include "hal/sdcard.h"
#include "hal/display.h"
#include "player/ptav.h"
#include <SD.h>
#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include "core/log.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace player { namespace source {

HttpAvSource::HttpAvSource() {}
HttpAvSource::~HttpAvSource() { close(); }

bool HttpAvSource::open(const AvRequest& req, std::string& err) {
    close();
    expired_ = false;
    apiErr_ = pt::net::ApiError();
    errMsg_.clear();
    readReason_ = "none";

    std::string base = req.baseUrl;
    if (base.empty()) base = settings::baseUrl();
    while (!base.empty() && base.back() == '/') base.pop_back();

    // Session media is keyless by design: the server's /av/<sid> handler looks
    // only at the session id. Force plain HTTP here because a second TLS
    // handshake alongside the API connection exhausts the ESP32-S3's internal
    // RAM (largest free block drops to ~8 KB and the stream cannot open).
    // Example: https://my-dev.sakura.ne.jp/podtube
    //       -> http://my-dev.sakura.ne.jp/podtube
    std::string streamBase = base;
    const std::string kHttps = "https://";
    if (streamBase.rfind(kHttps, 0) == 0) {
        streamBase = "http://" + streamBase.substr(kHttps.size());
    }

    // Build the query. The server accepts only "pcm" and "adpcm" (default pcm
    // on the server side), so sanitize and always send the field explicitly.
    const char* acodec = (req.acodec == "pcm") ? "pcm" : "adpcm";
    char buf[256];
    std::snprintf(buf, sizeof(buf), "/api.cgi/av/%s?t=%.3f&w=%d&h=%d&fps=%d&q=%d&rate=%d&video=%d&audio=%d&acodec=%s",
                  req.sid.c_str(), (double)req.startSec, req.w, req.h, req.fps, req.q, req.rate,
                  req.video ? 1 : 0, req.audio ? 1 : 0, acodec);
    std::string path = buf;
    std::string url = streamBase + path;

    // Log the exact scheme + host once per open. Never log the key or the
    // full URL (the path contains the session id).
    const size_t sep = streamBase.find("://");
    scheme_ = (sep == std::string::npos) ? "-" : streamBase.substr(0, sep);
    host_ = (sep == std::string::npos) ? streamBase : streamBase.substr(sep + 3);
    size_t slash = host_.find('/');
    if (slash != std::string::npos) host_.erase(slash);
    size_t colon = host_.find(':');
    if (colon != std::string::npos) host_.erase(colon);
    LOGI("player: av stream %s://%s (keyless plain HTTP)", scheme_.c_str(), host_.c_str());
    LOGI("player: acodec=%s", acodec);

    // No auth headers at all: X-PT-Key / X-PT-Token / X-PT-Visitor are neither
    // required nor checked for session media.
    std::map<std::string, std::string> h;

    std::string oerr;
    bool ok = stream_.open(url, h, oerr);
    if (!ok) { err = oerr.empty() ? "open failed" : oerr; errMsg_ = err; return false; }
    status_ = stream_.status();
    if (status_ != 200) {
        // read body for JSON error
        std::vector<uint8_t> body;
        body.reserve(1024);
        uint8_t tmp[256];
        uint32_t start = millis();
        while (millis() - start < 3000) {
            int r = stream_.read(tmp, sizeof(tmp), 1000);
            if (r > 0) { body.insert(body.end(), tmp, tmp + r); if (body.size() > 4096) break; }
            else if (r == 0) { /* EOF */ break; }
            else { /* timeout */ break; }
        }
        if (!body.empty()) {
            pt::net::parseApiError((const char*)body.data(), body.size(), apiErr_);
        }
        if (status_ == 410) {
            expired_ = true;
            if (apiErr_.message.empty()) apiErr_.message = "session expired";
            if (apiErr_.code.empty()) apiErr_.code = "session_expired";
        }
        if (apiErr_.code == "botcheck") {
            if (apiErr_.message.empty()) apiErr_.message = "YouTube blocks the server's IP (botcheck).";
        }
        if (!apiErr_.message.empty()) err = apiErr_.message;
        else err = "HTTP " + std::to_string(status_);
        errMsg_ = err;
        stream_.close();
        opened_ = false;
        return false;
    }
    opened_ = true;
    return true;
}

int HttpAvSource::read(uint8_t* buf, size_t n, uint32_t timeoutMs) {
    if (!opened_) { readReason_ = "not-open"; return -1; }
    int r = stream_.read(buf, n, timeoutMs);
    // Map stream semantics (0 EOF, -1 timeout/error) to ByteSource semantics
    // (0 timeout, <0 EOF/error), recording a human-readable reason on the way.
    if (r > 0) { readReason_ = "ok"; return r; }
    const bool connected = stream_.connected();
    if (r == 0) {
        // Stream::read only returns 0 once it has seen the terminating chunk
        // (or the socket closed).
        readReason_ = connected ? "eof" : "disconnected";
        return -1;
    }
    // A timeout is "no data yet" (0). A transport error on a socket that is no longer connected is a cut:
    // it must reach the net task as <0, or the reader waits forever (the stall watch only runs while playing).
    if (connected) { readReason_ = "timeout"; return 0; }
    readReason_ = "transport-error";
    return -1;
}

void HttpAvSource::close() {
    stream_.close();
    opened_ = false;
}

bool HttpAvSource::isOpen() const { return opened_; }

// ---------- FileAvSource ----------
FileAvSource::FileAvSource() {}
FileAvSource::~FileAvSource() { close(); }

static std::string idxPathFor(const std::string& p) {
    return p + ".idx";
}

void FileAvSource::loadIndex() {
    indexSecs_.clear();
    indexOffsets_.clear();
    if (!sdcard::mounted()) return;
    std::string ip = idxPathFor(path_);
    File f = SD.open(ip.c_str(), FILE_READ);
    if (!f) return;
    // format: lines "sec offset"
    while (f.available()) {
        String line = f.readStringUntil('\n');
        std::string s = line.c_str();
        // parse
        const char* c = s.c_str();
        int sec = 0; long off = 0;
        if (std::sscanf(c, "%d %ld", &sec, &off) == 2) {
            indexSecs_.push_back(sec);
            indexOffsets_.push_back((size_t)off);
        }
    }
    f.close();
}

bool FileAvSource::open(const std::string& path, float startSec, std::string& err) {
    close();
    path_ = path;
    if (!sdcard::mounted()) { err = "sd not mounted"; return false; }
    display::busLock();
    file_ = SD.open(path.c_str(), FILE_READ);
    display::busUnlock();
    if (!file_) { err = "file open failed"; return false; }
    hasFile_ = true;
    opened_ = true;
    loadIndex();
    if (startSec > 0.0f) {
        std::string e;
        if (!scanTo(startSec)) { /* ignore */ }
    }
    return true;
}

bool FileAvSource::scanTo(float startSec) {
    if (!hasFile_) return false;
    // if index available, find nearest
    int targetMs = (int)(startSec * 1000.0f);
    size_t off = 0;
    bool found = false;
    for (size_t i = 0; i < indexSecs_.size(); i++) {
        if (indexSecs_[i] * 1000 <= targetMs) { off = indexOffsets_[i]; found = true; }
        else break;
    }
    display::busLock();
    if (found) file_.seek(off);
    else file_.seek(0);
    // scan chunks until pts >= target
    // We need parse; but simpler: if not found, scan from 0
    display::busUnlock();

    if (found && indexSecs_.size() > 0) {
        // refine by scanning from off
    }
    // Generic scan: read from current pos, feed parser, track file position; stop when chunk pts >= targetMs
    // Reopen file at off first
    display::busLock();
    file_.seek(found ? off : 0);
    display::busUnlock();

    // parse
    pt::ptav::Parser parser;
    bool done = false;
    int target = targetMs;
    // 4 KB scan buffer on the PSRAM heap, not on the av_net task stack.
    constexpr size_t kBufSize = 4096;
    uint8_t* buf = (uint8_t*)heap_caps_malloc(kBufSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) { LOGE("player: scanTo buffer alloc failed"); return false; }
    // track current file position
    // Use a lambda to capture
    parser.onChunkBegin = [&](pt::ptav::ChunkType type, uint32_t pts, uint32_t len) -> uint8_t* {
        if ((int)pts >= target) { done = true; }
        return nullptr;
    };
    // feed until done
    while (!done && file_.available()) {
        display::busLock();
        int r = file_.read(buf, kBufSize);
        display::busUnlock();
        if (r <= 0) break;
        parser.feed(buf, r);
        if (done) {
            // seek back to start of this chunk? We don't know offset. Approx: seek back r? 
            // We'll accept approximate: seek to current pos - r (start of last read) then rescan? 
            // For simplicity, leave position at end of read; playback starts slightly late.
        }
    }
    heap_caps_free(buf);
    // Reset to beginning of file if target 0
    if (startSec <= 0.0f) {
        display::busLock();
        file_.seek(0);
        display::busUnlock();
    }
    return true;
}

int FileAvSource::read(uint8_t* buf, size_t n, uint32_t timeoutMs) {
    if (!opened_ || !hasFile_) return -1;
    display::busLock();
    int r = file_.read(buf, n);
    bool avail = file_.available();
    size_t pos = file_.position();
    size_t sz = file_.size();
    display::busUnlock();
    if (r > 0) return r;
    // EOF?
    if (pos >= sz) return -1;
    if (!avail) return -1;
    return 0;
}

void FileAvSource::close() {
    if (hasFile_) {
        display::busLock();
        file_.close();
        display::busUnlock();
        hasFile_ = false;
    }
    opened_ = false;
}

bool FileAvSource::isOpen() const { return opened_; }

bool FileAvSource::seekTime(float startSec, std::string& err) {
    if (!opened_) { err = "not open"; return false; }
    // reopen
    std::string p = path_;
    close();
    return open(p, startSec, err);
}

} } // namespace

#endif // ARDUINO