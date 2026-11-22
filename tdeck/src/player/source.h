#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <map>
#include <functional>

#ifdef ARDUINO
#include <Arduino.h>
#include <FS.h>
#include "net/http.h"
#include "net/models.h"
#include "core/settings.h"
#endif

namespace player { namespace source {

// Abstract byte source for PTAV streams (HTTP or file).
class ByteSource {
public:
    virtual ~ByteSource() = default;
    // read up to n bytes; >0 bytes, 0 timeout/no data, <0 EOF/error
    virtual int read(uint8_t* buf, size_t n, uint32_t timeoutMs) = 0;
    virtual void close() = 0;
    virtual bool isOpen() const = 0;
    // Diagnostics for the net task: why the last read() returned <= 0 and the
    // HTTP status of the underlying connection (0 for non-HTTP sources).
    virtual const char* lastReadReason() const { return "n/a"; }
    virtual int httpStatus() const { return 0; }
};

#ifdef ARDUINO

struct AvRequest {
    std::string baseUrl;
    std::string sid;
    float startSec = 0.0f;
    int w = 320, h = 180, fps = 10, q = 8, rate = 22050;
    bool video = true, audio = true;
    // Audio codec asked of the server. "adpcm" (~11 KB/s, 'P' chunks) is the
    // default; "pcm" (~44 KB/s, 'A' chunks) starves video and is only useful
    // for A/B debugging. Anything else falls back to adpcm in open().
    std::string acodec = "adpcm";
};

class HttpAvSource : public ByteSource {
public:
    HttpAvSource();
    ~HttpAvSource() override;
    // Open the av stream. Returns true on HTTP 200. On 410 sets sessionExpired().
    bool open(const AvRequest& req, std::string& err);
    int read(uint8_t* buf, size_t n, uint32_t timeoutMs) override;
    void close() override;
    bool isOpen() const override;
    int httpStatus() const override { return status_; }
    const char* lastReadReason() const override { return readReason_.c_str(); }
    bool sessionExpired() const { return expired_; }
    const pt::net::ApiError& apiError() const { return apiErr_; }
    const std::string& errorMessage() const { return errMsg_; }
    const std::string& scheme() const { return scheme_; }
    const std::string& host() const { return host_; }
private:
    net::http::Stream stream_;
    bool opened_ = false;
    int status_ = 0;
    bool expired_ = false;
    pt::net::ApiError apiErr_;
    std::string errMsg_;
    std::string scheme_ = "-", host_ = "-";
    std::string readReason_ = "none";
};

class FileAvSource : public ByteSource {
public:
    FileAvSource();
    ~FileAvSource() override;
    // Open a .ptav file, optionally seeking to startSec using index/scan.
    bool open(const std::string& path, float startSec, std::string& err);
    int read(uint8_t* buf, size_t n, uint32_t timeoutMs) override;
    void close() override;
    bool isOpen() const override;
    bool seekTime(float startSec, std::string& err);
private:
    std::string path_;
    File file_;
    bool hasFile_ = false;
    bool opened_ = false;
    std::vector<int> indexSecs_;
    std::vector<size_t> indexOffsets_;
    void loadIndex();
    bool scanTo(float startSec);
};

#endif // ARDUINO

} } // namespace player::source