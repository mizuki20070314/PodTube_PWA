#include "test.h"
#include "net/http.h"
#include <vector>
#include <string>
#include <cstring>

using namespace net::http;

TEST(net_decode_chunked_basic) {
    const char* raw = "5\r\nHello\r\n6\r\nWorld!\r\n0\r\n\r\n";
    std::vector<uint8_t> in(raw, raw + std::strlen(raw));
    std::vector<uint8_t> out;
    ASSERT_TRUE(decodeChunked(in, out));
    std::string s(out.begin(), out.end());
    ASSERT_STR_EQ(s, "HelloWorld!");
}

TEST(net_decode_chunked_extensions) {
    const char* raw = "5;ext=val\r\nHello\r\n0\r\n\r\n";
    std::vector<uint8_t> in(raw, raw + std::strlen(raw));
    std::vector<uint8_t> out;
    ASSERT_TRUE(decodeChunked(in, out));
    std::string s(out.begin(), out.end());
    ASSERT_STR_EQ(s, "Hello");
}

TEST(net_decode_chunked_no_terminator) {
    const char* raw = "5\r\nHello\r\n";
    std::vector<uint8_t> in(raw, raw + std::strlen(raw));
    std::vector<uint8_t> out;
    ASSERT_TRUE(!decodeChunked(in, out));
}