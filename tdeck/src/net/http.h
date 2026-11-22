#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>
#include <map>
#include <memory>

#ifdef ARDUINO
#include <Arduino.h>
#include <NetworkClient.h>        // plain HTTP (scheme "http://")
#include <NetworkClientSecure.h>  // HTTPS (scheme "https://")
#include <WiFi.h>
#include "core/wifi_mgr.h"
#endif

namespace net { namespace http {

// Portable: decode a chunked transfer-encoded body. Returns true on success.
bool decodeChunked(const std::vector<uint8_t>& in, std::vector<uint8_t>& out);

#ifdef ARDUINO

// Resolve a host once (cached) and return its IP as a dotted string.
// Empty string on failure. The first successful resolution is logged at LOGI.
std::string resolvedIp(const std::string& host);

struct Response {
    int status = 0;
    std::map<std::string, std::string> headers;
    uint8_t* body = nullptr;   // PSRAM (heap_caps), caller frees via freeResponse
    size_t bodyLen = 0;
    size_t bodyCap = 0;
};

inline void freeResponse(Response& r) {
    if (r.body) { heap_caps_free(r.body); r.body = nullptr; }
    r.bodyLen = 0; r.bodyCap = 0;
}

// Perform a (keep-alive) HTTPS/HTTP request. Returns true if an HTTP response was received.
bool request(const std::string& method, const std::string& url,
             const std::map<std::string, std::string>& headers,
             const std::vector<uint8_t>& body,
             Response& out, std::string& err,
             size_t maxBody = 256 * 1024, uint32_t timeoutMs = 20000);

// Long-lived readable stream for the player (av/<sid>).
// Uses a plain NetworkClient for http:// URLs and NetworkClientSecure for
// https:// URLs. Not copyable (owns the client).
class Stream {
public:
    Stream();
    ~Stream();
    Stream(const Stream&) = delete;
    Stream& operator=(const Stream&) = delete;
    bool open(const std::string& url, const std::map<std::string, std::string>& headers, std::string& err);
    // Read up to n bytes into buf. Returns bytes read (>=0), 0 on EOF, -1 on error/timeout.
    int read(uint8_t* buf, size_t n, uint32_t timeoutMs = 5000);
    void close();
    int status() const { return status_; }
    const std::map<std::string, std::string>& headers() const { return headers_; }
    bool connected();
private:
    std::unique_ptr<NetworkClient> client_; // NetworkClientSecure for https, NetworkClient for http
    bool opened_ = false;
    int status_ = 0;
    std::map<std::string, std::string> headers_;
    bool chunked_ = false;
    bool eof_ = false;
    int chunkRemaining_ = -1; // -1 = need chunk size line
    std::vector<uint8_t> pending_;
    int readBytes_(uint8_t* buf, size_t n, uint32_t timeoutMs);
};

#endif // ARDUINO

}} // namespace net::http
