#include "test.h"
#include "net/urlenc.h"

TEST(urlenc_unreserved_and_reserved) {
  ASSERT_STR_EQ(net::urlEncode("AZaz09-._~"), "AZaz09-._~");
  ASSERT_STR_EQ(net::urlEncode("https://yt3.ggpht.com/ytc/AIdro_k=s88"),
                "https%3A%2F%2Fyt3.ggpht.com%2Fytc%2FAIdro_k%3Ds88");
  ASSERT_STR_EQ(net::urlEncode("a b&c"), "a%20b%26c");
  ASSERT_STR_EQ(net::urlEncode(std::string("\xE3\x81\x82")), "%E3%81%82");  // U+3042 in UTF-8
  ASSERT_STR_EQ(net::urlEncode(""), "");
}

TEST(imagerelay_url) {
  ASSERT_STR_EQ(net::imageRelayUrl("https://my-dev.sakura.ne.jp/podtube",
                                   "https://yt3.ggpht.com/ytc/X=s88-c-k-c0x00ffffff-no-rj"),
                "http://my-dev.sakura.ne.jp/podtube/api.cgi/img"
                "?u=https%3A%2F%2Fyt3.ggpht.com%2Fytc%2FX%3Ds88-c-k-c0x00ffffff-no-rj");
  // a trailing slash on the base is dropped
  ASSERT_STR_EQ(net::imageRelayUrl("https://h/p/", "https://i.ytimg.com/vi/abc/mqdefault.jpg"),
                "http://h/p/api.cgi/img?u=https%3A%2F%2Fi.ytimg.com%2Fvi%2Fabc%2Fmqdefault.jpg");
  // an http base is kept as it is
  ASSERT_STR_EQ(net::imageRelayUrl("http://h/p", "https://i.ytimg.com/x.jpg"),
                "http://h/p/api.cgi/img?u=https%3A%2F%2Fi.ytimg.com%2Fx.jpg");
  // no base, or an image URL that is not https: no relay
  ASSERT_STR_EQ(net::imageRelayUrl("", "https://i.ytimg.com/x.jpg"), "");
  ASSERT_STR_EQ(net::imageRelayUrl("https://h/p", "http://i.ytimg.com/x.jpg"), "");
}
