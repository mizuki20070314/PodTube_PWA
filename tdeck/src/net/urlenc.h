#pragma once
#include <string>

// Pure string helpers for the image relay (no Arduino, so the host tests compile them).
namespace net {

// Percent-encodes every byte except the RFC 3986 unreserved set (A-Z a-z 0-9 - . _ ~), upper-case hex.
std::string urlEncode(const std::string& s);

// The keyless image relay URL for an https image URL. The server base (settings::baseUrl(), for example
// "https://my-dev.sakura.ne.jp/podtube") is swapped to plain http:// (the device fetches the relay over HTTP, the same
// rule as the keyless av stream in player/source.cpp), then "/api.cgi/img?u=" and the encoded image URL are appended.
// Returns "" when the image URL is not https or the base is neither https nor http.
std::string imageRelayUrl(const std::string& baseUrl, const std::string& httpsImageUrl);

}  // namespace net
