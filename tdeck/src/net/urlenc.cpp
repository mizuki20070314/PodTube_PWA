#include "net/urlenc.h"

namespace net {

std::string urlEncode(const std::string& s) {
    static const char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(s.size() * 3);
    for (unsigned char c : s) {
        const bool unreserved = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                                c == '-' || c == '.' || c == '_' || c == '~';
        if (unreserved) {
            out.push_back(static_cast<char>(c));
        } else {
            out.push_back('%');
            out.push_back(kHex[c >> 4]);
            out.push_back(kHex[c & 0x0F]);
        }
    }
    return out;
}

std::string imageRelayUrl(const std::string& baseUrl, const std::string& httpsImageUrl) {
    const std::string kHttps = "https://";
    const std::string kHttp = "http://";
    if (httpsImageUrl.rfind(kHttps, 0) != 0) return "";
    std::string base = baseUrl;
    while (!base.empty() && base.back() == '/') base.pop_back();
    if (base.rfind(kHttps, 0) == 0) {
        base = kHttp + base.substr(kHttps.size());
    } else if (base.rfind(kHttp, 0) != 0) {
        return "";
    }
    return base + "/api.cgi/img?u=" + urlEncode(httpsImageUrl);
}

}  // namespace net
