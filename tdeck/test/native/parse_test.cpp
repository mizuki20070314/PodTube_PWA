#include "test.h"
#include "net/parse.h"
#include "net/models.h"
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>

static std::string readFile(const std::string& path) {
    std::ifstream f(path);
    std::stringstream ss; ss << f.rdbuf(); return ss.str();
}

using namespace pt::net;

TEST(parse_init) {
    std::string j = readFile("test/native/fixtures/init.json");
    // init not in parse API; just ensure JSON valid by parsing as ApiError? skip. Parse suggestions? no.
    ASSERT_TRUE(!j.empty());
}

TEST(parse_home) {
    std::string j = readFile("test/native/fixtures/home.json");
    FeedPage fp;
    ASSERT_TRUE(parseFeedPage(j.c_str(), j.size(), fp));
    printf("home items=%zu cont=%s\n", fp.items.size(), fp.continuation.c_str());
    ASSERT_TRUE(!fp.items.empty());
}

TEST(parse_search) {
    std::string j = readFile("test/native/fixtures/search.json");
    FeedPage fp;
    ASSERT_TRUE(parseFeedPage(j.c_str(), j.size(), fp));
    ASSERT_TRUE(!fp.items.empty());
}

TEST(parse_watch) {
    std::string j = readFile("test/native/fixtures/watch.json");
    WatchInfo wi;
    ASSERT_TRUE(parseWatchInfo(j.c_str(), j.size(), wi));
    printf("watch title=%s channel=%s commentsToken=%s chapters=%zu related=%zu\n",
        wi.title.c_str(), wi.channel.name.c_str(), wi.commentsToken.c_str(), wi.chapters.size(), wi.related.items.size());
    ASSERT_TRUE(!wi.title.empty());
    ASSERT_TRUE(wi.hasChannel);
}

TEST(parse_comments) {
    std::string j = readFile("test/native/fixtures/comments.json");
    CommentsPage cp;
    ASSERT_TRUE(parseCommentsPage(j.c_str(), j.size(), cp));
    printf("comments=%zu\n", cp.comments.size());
}

TEST(parse_channel) {
    std::string j = readFile("test/native/fixtures/channel.json");
    ChannelInfo ci;
    ASSERT_TRUE(parseChannelInfo(j.c_str(), j.size(), ci));
    printf("channel=%s tabs=%zu firstPageItems=%zu\n", ci.name.c_str(), ci.tabs.size(), ci.firstPage.items.size());
    ASSERT_TRUE(!ci.name.empty());
}

TEST(parse_channeltab) {
    std::string j = readFile("test/native/fixtures/channeltab.json");
    FeedPage fp;
    ASSERT_TRUE(parseFeedPage(j.c_str(), j.size(), fp));
    ASSERT_TRUE(!fp.items.empty());
}

TEST(parse_playlist) {
    std::string j = readFile("test/native/fixtures/playlist.json");
    PlaylistInfo pi;
    ASSERT_TRUE(parsePlaylistInfo(j.c_str(), j.size(), pi));
    printf("playlist=%s items=%zu\n", pi.title.c_str(), pi.firstPage.items.size());
}

TEST(parse_play) {
    std::string j = readFile("test/native/fixtures/play.json");
    PlayInfo pi;
    ASSERT_TRUE(parsePlayInfo(j.c_str(), j.size(), pi));
    printf("play sid=%s heights=%zu\n", pi.sid.c_str(), pi.heights.size());
    ASSERT_TRUE(!pi.sid.empty());
}

TEST(parse_play_caption_tracks) {
    // The fixture's play response lists one auto-generated Japanese track (index 0).
    std::string j = readFile("test/native/fixtures/play.json");
    PlayInfo pi;
    ASSERT_TRUE(parsePlayInfo(j.c_str(), j.size(), pi));
    ASSERT_EQ(pi.captions.size(), (size_t)1);
    ASSERT_EQ(pi.captions[0].index, 0);
    ASSERT_STR_EQ(pi.captions[0].languageCode, "ja");
    ASSERT_STR_EQ(pi.captions[0].name, "日本語 (自動生成)");
    ASSERT_TRUE(pi.captions[0].isAuto);
}

TEST(parse_caption_cues_sorted_and_tolerant) {
    // Malformed entries are skipped: a non-number start, a short array, an empty text. The rest comes
    // out sorted by start; an end before the start is clamped to the start.
    const std::string j = R"json({"cues":[[3.5,4.0,"third"],[1,2.5,"first"],["x",1,"bad start"],[5,6],
        [2.5,2.5,""],[7,6.5,"back"],[0.25,1.0,"zero"],[9,10,"日本語 テキスト"]]})json";
    CaptionList cl;
    ASSERT_TRUE(parseCaptionCues(j.c_str(), j.size(), cl));
    ASSERT_EQ(cl.cues.size(), (size_t)5);
    ASSERT_STR_EQ(cl.textOf(cl.cues[0]), "zero");
    ASSERT_STR_EQ(cl.textOf(cl.cues[1]), "first");
    ASSERT_STR_EQ(cl.textOf(cl.cues[2]), "third");
    ASSERT_STR_EQ(cl.textOf(cl.cues[3]), "back");
    ASSERT_STR_EQ(cl.textOf(cl.cues[4]), "日本語 テキスト");
    ASSERT_TRUE(cl.cues[0].start == 0.25f && cl.cues[0].end == 1.0f);
    ASSERT_TRUE(cl.cues[3].start == 7.0f && cl.cues[3].end == 7.0f);
    ASSERT_TRUE(cl.cues[4].start == 9.0f && cl.cues[4].end == 10.0f);
}

TEST(parse_caption_cues_error_empty_and_cap) {
    // An error body or a body without cues is a failure; an empty list is a success.
    const std::string err = R"json({"error":{"code":"notfound","message":"session expired","status":410}})json";
    CaptionList cl;
    ASSERT_TRUE(!parseCaptionCues(err.c_str(), err.size(), cl));
    ASSERT_EQ(cl.cues.size(), (size_t)0);
    const std::string none = R"json({"cues":[]})json";
    ASSERT_TRUE(parseCaptionCues(none.c_str(), none.size(), cl));
    ASSERT_EQ(cl.cues.size(), (size_t)0);
    ASSERT_TRUE(!parseCaptionCues("{", 1, cl));
    // More cues than kMaxCaptionCues: the rest is dropped.
    std::string big = "{\"cues\":[";
    for (size_t i = 0; i < kMaxCaptionCues + 100; ++i) big += "[1,2,\"a\"],";
    big += "[1,2,\"a\"]]}";
    ASSERT_TRUE(parseCaptionCues(big.c_str(), big.size(), cl));
    ASSERT_EQ(cl.cues.size(), kMaxCaptionCues);
}

TEST(parse_suggest) {
    std::string j = readFile("test/native/fixtures/suggest.json");
    Suggestions s;
    ASSERT_TRUE(parseSuggestions(j.c_str(), j.size(), s));
    printf("suggestions=%zu\n", s.suggestions.size());
}

TEST(parse_devicecode_shape) {
    // synthetic
    const char* j = "{\"deviceCode\":\"d\",\"userCode\":\"u\",\"verificationURL\":\"v\",\"expiresIn\":10,\"interval\":5}";
    DeviceCode dc;
    ASSERT_TRUE(parseDeviceCode(j, strlen(j), dc));
    ASSERT_STR_EQ(dc.deviceCode, "d");
}

TEST(parse_tokens_shape) {
    const char* j = "{\"status\":\"ok\",\"accessToken\":\"a\",\"refreshToken\":\"r\",\"expiresIn\":3600}";
    Tokens t;
    ASSERT_TRUE(parseTokens(j, strlen(j), t));
    ASSERT_STR_EQ(t.status, "ok");
}

TEST(parse_tokens_error_keeps_the_message) {
    // A failed poll answers 200 with status "error" and the server's text: the text is kept for sign-in.
    const char* j = "{\"status\":\"error\",\"message\":\"invalid_grant: the device code has expired\"}";
    Tokens t;
    ASSERT_TRUE(parseTokens(j, strlen(j), t));
    ASSERT_STR_EQ(t.status, "error");
    ASSERT_STR_EQ(t.message, "invalid_grant: the device code has expired");
    ASSERT_TRUE(t.accessToken.empty());
}

TEST(parse_error_shape) {
    const char* j = "{\"error\":{\"code\":\"bad\",\"message\":\"msg\",\"status\":400}}";
    ApiError e;
    ASSERT_TRUE(parseApiError(j, strlen(j), e));
    ASSERT_STR_EQ(e.code, "bad");
}