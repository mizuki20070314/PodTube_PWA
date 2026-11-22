#include "net/http.h"
#ifdef ARDUINO
#include "core/log.h"
#include "core/wifi_mgr.h"
#include <WiFi.h>
#include <esp_heap_caps.h>
#endif
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>
#include <map>

namespace net { namespace http {

bool decodeChunked(const std::vector<uint8_t>& in, std::vector<uint8_t>& out) {
    out.clear();
    size_t i = 0;
    while (i < in.size()) {
        // find CRLF for chunk size line
        size_t le = std::string::npos;
        for (size_t j = i; j + 1 < in.size(); ++j) {
            if (in[j] == '\r' && in[j + 1] == '\n') { le = j; break; }
        }
        if (le == std::string::npos) return false;
        std::string line(in.begin() + i, in.begin() + le);
        // strip chunk extensions
        size_t semi = line.find(';');
        if (semi != std::string::npos) line = line.substr(0, semi);
        // trim
        while (!line.empty() && (line.back() == ' ' || line.back() == '\t')) line.pop_back();
        size_t pos = 0;
        while (pos < line.size() && (line[pos] == ' ' || line[pos] == '\t')) ++pos;
        line = line.substr(pos);
        if (line.empty()) { i = le + 2; continue; }
        char* endp = nullptr;
        unsigned long sz = std::strtoul(line.c_str(), &endp, 16);
        if (endp == line.c_str()) return false;
        i = le + 2;
        if (sz == 0) {
            // consume trailers until blank line
            return true;
        }
        if (i + sz + 2 > in.size()) return false;
        out.insert(out.end(), in.begin() + i, in.begin() + i + sz);
        i += sz;
        if (i + 2 > in.size() || in[i] != '\r' || in[i + 1] != '\n') return false;
        i += 2;
    }
    return false; // no terminating 0 chunk seen
}

#ifdef ARDUINO

namespace {
struct UrlParts { bool secure = true; std::string host; uint16_t port = 443; std::string path = "/"; };

bool parseUrl(const std::string& url, UrlParts& u) {
    std::string s = url;
    if (s.rfind("https://", 0) == 0) { u.secure = true; u.port = 443; s.erase(0, 8); }
    else if (s.rfind("http://", 0) == 0) { u.secure = false; u.port = 80; s.erase(0, 7); }
    else return false;
    size_t slash = s.find('/');
    std::string hostport = (slash == std::string::npos) ? s : s.substr(0, slash);
    u.path = (slash == std::string::npos) ? "/" : s.substr(slash);
    size_t colon = hostport.find(':');
    if (colon == std::string::npos) { u.host = hostport; }
    else { u.host = hostport.substr(0, colon); u.port = (uint16_t)std::stoi(hostport.substr(colon + 1)); }
    if (u.host.empty()) return false;
    return true;
}

// Keep-alive pool, one entry per host:port. Plain HTTP uses NetworkClient,
// HTTPS uses NetworkClientSecure. Both derive from NetworkClient, so the pool
// and every read helper share one Client interface. Using WiFiClientSecure for
// plain http:// URLs was the root cause of every thumbnail failing: it starts
// a TLS handshake on port 80 and connect() fails immediately.
struct Conn {
    NetworkClient* client = nullptr;
    bool secure = false;
};
static std::map<std::string, Conn> g_conns;
static bool g_insecureLogged = false;
// Resolved DNS addresses are cached per host; the first successful lookup is
// logged once at LOGI (see resolvedIp() below).
static std::map<std::string, std::string> g_resolvedIp;

// CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL from the installed sdkconfig.h. This is
// the threshold we restore after every TLS handshake so normal transfers keep
// using PSRAM for their large buffers.
static constexpr size_t kDefaultExtmemThreshold = 4096;

// Serialize TLS handshakes across all workers (API + thumbs + player). Both
// workers funnel through net::http, so this is the single choke point.
static std::mutex s_tlsHandshakeMtx;

// RAII guard for the "internal RAM only" handshake window.
//
// Why this exists: the S3 hardware SHA accelerator reads mbedTLS's ~16 KB TLS
// record buffers with GDMA. With CONFIG_SPIRAM_USE_MALLOC + the default 4096 B
// threshold, those buffers come from OPI PSRAM and the SHA GDMA engine faults
// on an unmapped PSRAM page (Cache error / MMU entry fault,
// EXCVADDR 0x3f002800) during mbedtls_sha256_update. Forcing the malloc()
// threshold to SIZE_MAX for the duration of connect() keeps every handshake
// allocation in internal SRAM, where the DMA engine can read it safely.
//
// The mutex is held only for connect() (the handshake), not for the whole
// transfer: large response bodies still go to PSRAM afterwards. Keeping the
// threshold switch and the mutex in the same RAII object guarantees the
// threshold is restored and the mutex released on success, failure AND
// exception paths, and that no other handshake can observe a half-restored
// threshold.
struct TlsHandshakeWindow {
    TlsHandshakeWindow() {
        s_tlsHandshakeMtx.lock();
        // A handshake needs a single ~57 KB contiguous internal block. A
        // previous transfer's PSRAM-side temp can still be draining, so give
        // the heap up to 3 s to recover before forcing every handshake
        // allocation into internal SRAM. We proceed regardless afterwards.
        const size_t kMinInternal = 64 * 1024;
        size_t largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
        LOGI("tls: pre-handshake internal largest=%u bytes", (unsigned)largest);
        if (largest < kMinInternal) {
            unsigned long start = millis();
            LOGI("tls: internal largest < %u bytes, waiting up to 3s", (unsigned)kMinInternal);
            while (largest < kMinInternal && millis() - start < 3000) {
                delay(10);
                largest = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
            }
            LOGI("tls: waited %ums, internal largest=%u bytes (proceeding)",
                 (unsigned)(millis() - start), (unsigned)largest);
        }
        heap_caps_malloc_extmem_enable(SIZE_MAX); // SIZE_MAX => malloc() never uses PSRAM
    }
    ~TlsHandshakeWindow() {
        heap_caps_malloc_extmem_enable(kDefaultExtmemThreshold);
        s_tlsHandshakeMtx.unlock();
    }
};

// TLS-only: force the handshake allocations into internal SRAM (the S3 SHA
// GDMA engine cannot read PSRAM). Plain HTTP never enters this path.
static bool connectWithInternalRam_(NetworkClientSecure* c, const std::string& host,
                                    uint16_t port, std::string& err) {
    TlsHandshakeWindow window; // locks + forces internal RAM; destructor restores/unlocks
    bool ok = c->connect(host.c_str(), port);
    if (!ok) err = "connect failed";
    return ok;
}

// Explicit PSRAM allocator for the response accumulation buffers. These can be
// several MB; they must stay in PSRAM even if a different worker happens to
// open a TlsHandshakeWindow while we are resizing them (that window sets the
// global malloc threshold to SIZE_MAX). Relying on the default threshold alone
// would let a concurrent handshake force a multi-MB temp into the ~112 KB of
// internal SRAM. The final output buffer (out.body) is already PSRAM-explicit.
template <typename T>
struct PsramStdAllocator {
    using value_type = T;
    PsramStdAllocator() noexcept = default;
    template <typename U> PsramStdAllocator(const PsramStdAllocator<U>&) noexcept {}
    T* allocate(std::size_t n) {
        void* p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (!p) p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_8BIT); // last resort
        return static_cast<T*>(p);
    }
    void deallocate(T* p, std::size_t) { heap_caps_free(p); }
    template <typename U> bool operator==(const PsramStdAllocator<U>&) const noexcept { return true; }
    template <typename U> bool operator!=(const PsramStdAllocator<U>&) const noexcept { return false; }
};
using ByteVec = std::vector<uint8_t, PsramStdAllocator<uint8_t>>;

// Internal-SRAM largest-free-block logger: one line per request, emitted on
// every return path via the destructor.
struct HeapLog {
    size_t before;
    const char* method;
    explicit HeapLog(const char* m)
        : before(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)), method(m) {}
    ~HeapLog() {
        LOGI("http: %s internal-largest %u->%u bytes", method,
             (unsigned)before, (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
    }
};

NetworkClient* acquireConn(const std::string& host, uint16_t port, bool secure, std::string& err) {
    std::string key = host + ":" + std::to_string(port);
    auto it = g_conns.find(key);
    if (it != g_conns.end() && it->second.client && it->second.secure == secure
            && it->second.client->connected()) {
        return it->second.client; // reuse the keep-alive connection
    }
    if (it != g_conns.end()) {
        if (it->second.client) {
            it->second.client->stop();
            delete it->second.client;
        }
        g_conns.erase(it);
    }
    if (resolvedIp(host).empty()) { err = "DNS resolve failed"; return nullptr; }

    if (!secure) {
        // Plain HTTP: NO TLS at all. The old code always built a
        // WiFiClientSecure (setInsecure only disables cert checks, it does not
        // disable the handshake), so connecting to i.ytimg.com:80 failed.
        NetworkClient* c = new NetworkClient();
        c->setConnectionTimeout(10000);
        if (!c->connect(host.c_str(), port)) {
            err = "plain connect failed";
            delete c;
            return nullptr;
        }
        g_conns[key] = Conn{c, false};
        return c;
    }

    NetworkClientSecure* c = new NetworkClientSecure();
    if (wifi_mgr::timeSynced()) {
        c->useBuiltinCACertBundle();
    } else {
        c->setInsecure();
        if (!g_insecureLogged) { LOGW("http: clock not synced -> TLS insecure fallback"); g_insecureLogged = true; }
    }
    c->setHandshakeTimeout(15000);
    // Handshake under the internal-RAM window + global TLS mutex (see above).
    if (!connectWithInternalRam_(c, host, port, err)) {
        delete c;
        return nullptr;
    }
    g_conns[key] = Conn{c, true};
    return c;
}

std::string readLine_(NetworkClient* c, uint32_t timeoutMs) {
    std::string line;
    unsigned long start = millis();
    while (millis() - start < timeoutMs) {
        if (c->available() > 0) {
            char ch = (char)c->read();
            if (ch == '\n') {
                if (!line.empty() && line.back() == '\r') line.pop_back();
                return line;
            }
            line.push_back(ch);
            if (line.size() > 16384) return line;
            start = millis();
        } else {
            if (!c->connected()) break;
            delay(1);
        }
    }
    return line;
}

bool readExact(NetworkClient* c, uint8_t* buf, size_t n, uint32_t timeoutMs) {
    size_t got = 0;
    unsigned long start = millis();
    while (got < n && millis() - start < timeoutMs) {
        if (c->available() > 0) {
            int r = c->read(buf + got, n - got);
            if (r > 0) { got += r; start = millis(); }
            else if (r == 0) break;
        } else {
            if (!c->connected()) break;
            delay(1);
        }
    }
    return got == n;
}

bool readChunkedBody(NetworkClient* c, ByteVec& out, size_t maxBody, uint32_t timeoutMs) {
    unsigned long overall = millis();
    while (millis() - overall < timeoutMs) {
        std::string line = readLine_(c, timeoutMs);
        size_t semi = line.find(';');
        if (semi != std::string::npos) line = line.substr(0, semi);
        // trim
        while (!line.empty() && (line.back()==' '||line.back()=='\t')) line.pop_back();
        size_t p = 0; while (p < line.size() && (line[p]==' '||line[p]=='\t')) ++p;
        line = line.substr(p);
        if (line.empty()) continue;
        char* endp = nullptr;
        unsigned long sz = std::strtoul(line.c_str(), &endp, 16);
        if (endp == line.c_str()) return false;
        if (sz == 0) {
            // trailers
            while (true) {
                std::string t = readLine_(c, timeoutMs);
                if (t.empty()) break;
            }
            return true;
        }
        if (out.size() + sz > maxBody) return false;
        ByteVec tmp(sz); // PSRAM-backed chunk temp, immune to the handshake threshold window
        if (!readExact(c, tmp.data(), sz, timeoutMs)) return false;
        out.insert(out.end(), tmp.begin(), tmp.end());
        // consume CRLF
        char crlf[2];
        if (!readExact(c, (uint8_t*)crlf, 2, timeoutMs)) return false;
        overall = millis();
    }
    return false;
}

} // anon

std::string resolvedIp(const std::string& host) {
    auto it = g_resolvedIp.find(host);
    if (it != g_resolvedIp.end()) return it->second;
    IPAddress ip;
    if (!WiFi.hostByName(host.c_str(), ip) || ip == IPAddress(0, 0, 0, 0)) {
        return std::string();
    }
    std::string s = ip.toString().c_str();
    g_resolvedIp[host] = s;
    LOGI("http: DNS %s -> %s", host.c_str(), s.c_str());
    return s;
}

namespace {
// RFC 7230: include the port in Host when it is not the scheme default.
std::string hostHeader_(const UrlParts& u) {
    bool defaultPort = u.secure ? (u.port == 443) : (u.port == 80);
    return defaultPort ? u.host : (u.host + ":" + std::to_string(u.port));
}
} // anon

bool request(const std::string& method, const std::string& url,
             const std::map<std::string, std::string>& headers,
             const std::vector<uint8_t>& body,
             Response& out, std::string& err,
             size_t maxBody, uint32_t timeoutMs) {
    HeapLog heapLog(method.c_str()); // one line per request: internal largest-free block before/after
    UrlParts u;
    if (!parseUrl(url, u)) { err = "bad url"; return false; }
    NetworkClient* c = acquireConn(u.host, u.port, u.secure, err);
    if (!c) return false;

    // build request
    std::string req = method + " " + u.path + " HTTP/1.1\r\n";
    req += "Host: " + hostHeader_(u) + "\r\n";
    for (auto& kv : headers) {
        req += kv.first + ": " + kv.second + "\r\n";
    }
    if (!body.empty()) {
        req += "Content-Length: " + std::to_string(body.size()) + "\r\n";
    }
    req += "Connection: keep-alive\r\n\r\n";
    c->write((const uint8_t*)req.c_str(), req.size());
    if (!body.empty()) c->write(body.data(), body.size());

    // status line
    std::string statusLine = readLine_(c, timeoutMs);
    // HTTP/1.1 200 OK
    {
        size_t sp1 = statusLine.find(' ');
        if (sp1 == std::string::npos) { err = "bad status"; return false; }
        size_t sp2 = statusLine.find(' ', sp1 + 1);
        std::string codeStr = (sp2 == std::string::npos) ? statusLine.substr(sp1 + 1) : statusLine.substr(sp1 + 1, sp2 - sp1 - 1);
        out.status = std::atoi(codeStr.c_str());
    }

    // headers
    out.headers.clear();
    while (true) {
        std::string line = readLine_(c, timeoutMs);
        if (line.empty()) break;
        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string key = line.substr(0, colon);
        std::string val = line.substr(colon + 1);
        // trim
        while (!val.empty() && (val.front() == ' ' || val.front() == '\t')) val.erase(val.begin());
        while (!val.empty() && (val.back() == ' ' || val.back() == '\t' || val.back() == '\r')) val.pop_back();
        // lowercase key
        std::string lkey = key;
        for (char& ch : lkey) ch = (char)std::tolower((unsigned char)ch);
        out.headers[lkey] = val;
    }

    // body (PSRAM-backed; stays off internal SRAM even during a concurrent handshake window)
    ByteVec buf;
    auto itCL = out.headers.find("content-length");
    auto itTE = out.headers.find("transfer-encoding");
    bool chunked = (itTE != out.headers.end() && itTE->second.find("chunked") != std::string::npos);
    if (chunked) {
        if (!readChunkedBody(c, buf, maxBody, timeoutMs)) { err = "chunked read failed"; return false; }
    } else if (itCL != out.headers.end()) {
        size_t n = (size_t)std::stoul(itCL->second);
        if (n > maxBody) { err = "body too large"; return false; }
        buf.resize(n);
        if (n > 0 && !readExact(c, buf.data(), n, timeoutMs)) { err = "body read failed"; return false; }
    } else {
        // read until close
        unsigned long start = millis();
        while (millis() - start < timeoutMs) {
            if (c->available() > 0) {
                uint8_t tmp[512];
                int r = c->read(tmp, sizeof(tmp));
                if (r > 0) { buf.insert(buf.end(), tmp, tmp + r); start = millis(); if (buf.size() > maxBody) break; }
            } else {
                if (!c->connected()) break;
                delay(1);
            }
        }
    }

    if (buf.size() > maxBody) { err = "body too large"; return false; }
    out.body = (uint8_t*)heap_caps_malloc(buf.empty() ? 1 : buf.size(), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!out.body) { err = "psram alloc failed"; return false; }
    if (!buf.empty()) memcpy(out.body, buf.data(), buf.size());
    out.bodyLen = buf.size();
    out.bodyCap = buf.size();
    return true;
}

Stream::Stream() {}
Stream::~Stream() { close(); }

bool Stream::open(const std::string& url, const std::map<std::string, std::string>& headers, std::string& err) {
    close();
    UrlParts u;
    if (!parseUrl(url, u)) { err = "bad url"; return false; }
    if (resolvedIp(u.host).empty()) { err = "DNS resolve failed"; return false; }
    if (u.secure) {
        NetworkClientSecure* sc = new NetworkClientSecure();
        client_.reset(sc);
        if (wifi_mgr::timeSynced()) sc->useBuiltinCACertBundle();
        else { sc->setInsecure(); if (!g_insecureLogged) { LOGW("http: clock not synced -> TLS insecure fallback"); g_insecureLogged = true; } }
        sc->setHandshakeTimeout(15000);
        // Handshake under the internal-RAM window + global TLS mutex (see above).
        if (!connectWithInternalRam_(sc, u.host, u.port, err)) { client_.reset(); return false; }
    } else {
        // Plain http:// streams (player) must not start a TLS handshake either.
        NetworkClient* pc = new NetworkClient();
        client_.reset(pc);
        pc->setConnectionTimeout(10000);
        if (!pc->connect(u.host.c_str(), u.port)) { err = "plain connect failed"; client_.reset(); return false; }
    }

    std::string req = "GET " + u.path + " HTTP/1.1\r\n";
    req += "Host: " + hostHeader_(u) + "\r\n";
    for (auto& kv : headers) req += kv.first + ": " + kv.second + "\r\n";
    req += "Connection: keep-alive\r\n\r\n";
    client_->write((const uint8_t*)req.c_str(), req.size());

    std::string statusLine = readLine_(client_.get(), 20000);
    size_t sp1 = statusLine.find(' ');
    if (sp1 == std::string::npos) { err = "bad status"; close(); return false; }
    size_t sp2 = statusLine.find(' ', sp1 + 1);
    std::string codeStr = (sp2 == std::string::npos) ? statusLine.substr(sp1 + 1) : statusLine.substr(sp1 + 1, sp2 - sp1 - 1);
    status_ = std::atoi(codeStr.c_str());

    headers_.clear();
    while (true) {
        std::string line = readLine_(client_.get(), 20000);
        if (line.empty()) break;
        size_t colon = line.find(':');
        if (colon == std::string::npos) continue;
        std::string key = line.substr(0, colon);
        std::string val = line.substr(colon + 1);
        while (!val.empty() && (val.front()==' '||val.front()=='\t')) val.erase(val.begin());
        while (!val.empty() && (val.back()==' '||val.back()=='\t'||val.back()=='\r')) val.pop_back();
        std::string lkey = key;
        for (char& ch : lkey) ch = (char)std::tolower((unsigned char)ch);
        headers_[lkey] = val;
    }
    auto itTE = headers_.find("transfer-encoding");
    chunked_ = (itTE != headers_.end() && itTE->second.find("chunked") != std::string::npos);

    opened_ = true;
    eof_ = false;
    chunkRemaining_ = -1;
    pending_.clear();
    return true;
}

int Stream::read(uint8_t* buf, size_t n, uint32_t timeoutMs) {
    if (!opened_ || (eof_ && pending_.empty())) {
        // maybe still try
    }
    if (!opened_) return -1;
    unsigned long start = millis();
    // Fill pending_ up to n
    while (pending_.size() < n && !eof_) {
        if (millis() - start > timeoutMs) break;
        if (chunked_) {
            if (chunkRemaining_ == -1) {
                std::string line = readLine_(client_.get(), timeoutMs);
                if (line.empty() && !client_->connected()) { eof_ = true; break; }
                size_t semi = line.find(';');
                if (semi != std::string::npos) line = line.substr(0, semi);
                // trim
                while (!line.empty() && (line.back()==' '||line.back()=='\t')) line.pop_back();
                size_t p = 0; while (p < line.size() && (line[p]==' '||line[p]=='\t')) ++p;
                line = line.substr(p);
                if (line.empty()) continue;
                char* endp = nullptr;
                unsigned long sz = std::strtoul(line.c_str(), &endp, 16);
                if (endp == line.c_str()) { eof_ = true; break; }
                if (sz == 0) {
                    // trailers
                    while (true) { std::string t = readLine_(client_.get(), timeoutMs); if (t.empty()) break; }
                    eof_ = true;
                    break;
                }
                chunkRemaining_ = (int)sz;
            } else if (chunkRemaining_ > 0) {
                int toRead = (int)std::min(n - pending_.size(), (size_t)chunkRemaining_);
                if (toRead <= 0) toRead = 1;
                uint8_t tmp[512];
                int r = client_->read(tmp, std::min((size_t)toRead, sizeof(tmp)));
                if (r > 0) {
                    pending_.insert(pending_.end(), tmp, tmp + r);
                    chunkRemaining_ -= r;
                    start = millis();
                } else if (r == 0) {
                    if (!client_->connected()) { eof_ = true; break; }
                    delay(1);
                } else {
                    return -1;
                }
                if (chunkRemaining_ == 0) {
                    // consume CRLF
                    char crlf[2];
                    // best-effort read 2 bytes with timeout
                    size_t got = 0;
                    unsigned long s2 = millis();
                    while (got < 2 && millis() - s2 < timeoutMs) {
                        if (client_->available() > 0) {
                            int rr = client_->read((uint8_t*)crlf + got, 2 - got);
                            if (rr > 0) got += rr;
                        } else { if (!client_->connected()) break; delay(1); }
                    }
                    chunkRemaining_ = -1;
                }
            }
        } else {
            // no content-length: read whatever available
            if (client_->available() > 0) {
                uint8_t tmp[512];
                int r = client_->read(tmp, std::min(n - pending_.size(), sizeof(tmp)));
                if (r > 0) { pending_.insert(pending_.end(), tmp, tmp + r); start = millis(); }
                else if (r == 0) { if (!client_->connected()) { eof_ = true; break; } delay(1); }
                else return -1;
            } else {
                if (!client_->connected()) { eof_ = true; break; }
                delay(1);
                if (millis() - start > timeoutMs) break;
            }
        }
    }

    size_t toCopy = std::min(n, pending_.size());
    if (toCopy > 0) {
        memcpy(buf, pending_.data(), toCopy);
        pending_.erase(pending_.begin(), pending_.begin() + toCopy);
    }
    if (toCopy == 0 && eof_) return 0;
    if (toCopy == 0 && millis() - start >= timeoutMs) return -1;
    return (int)toCopy;
}

void Stream::close() {
    if (client_) { client_->stop(); client_.reset(); }
    opened_ = false;
    eof_ = true;
    pending_.clear();
}

bool Stream::connected() {
    return opened_ && client_ && (client_->connected() || !pending_.empty());
}

#endif // ARDUINO
} // namespace http
} // namespace net 
// Wait: decodeChunked is outside ARDUINO guard? It is before #ifdef ARDUINO in file? Actually we put decodeChunked before #ifdef ARDUINO? Let's check: decodeChunked defined at top of namespace, outside ARDUINO guard. Good. But the rest wrapped in #ifdef ARDUINO. Need close guard properly. The file currently ends with namespace closes without #endif? We have #ifdef ARDUINO around implementation. Need ensure #endif present.
