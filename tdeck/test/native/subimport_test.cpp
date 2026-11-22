#include "test.h"
#include "core/subimport.h"

#include <string>

using namespace subimport;

TEST(sub_json_newpipe) {
    const char* txt = R"({"subscriptions":[{"service":"YouTube","name":"Chan A","url":"https://www.youtube.com/channel/UCaaaaaaaaaaaaaaaaaaaaaa","id":"UCaaaaaaaaaaaaaaaaaaaaaa"}]})";
    auto res = parse(txt);
    ASSERT_EQ(res.size(), (size_t)1);
    ASSERT_STR_EQ(res[0].channelId, "UCaaaaaaaaaaaaaaaaaaaaaa");
    ASSERT_STR_EQ(res[0].name, "Chan A");
}

TEST(sub_json_piped_walk) {
    const char* txt = R"({"items":[{"channelId":"UCbbbbbbbbbbbbbbbbbbbbbb","title":"Chan B"},{"channelId":"UCcccccccccccccccccccccc","name":"Chan C"}]})";
    auto res = parse(txt);
    ASSERT_EQ(res.size(), (size_t)2);
}

TEST(sub_csv_takeout) {
    const char* txt = "Channel Id,Channel Url,Channel Title\nUCdddddddddddddddddddddd,https://www.youtube.com/channel/UCdddddddddddddddddddddd,Chan D\n";
    auto res = parse(txt);
    ASSERT_TRUE(res.size() >= 1);
    ASSERT_STR_EQ(res[0].channelId, "UCdddddddddddddddddddddd");
    ASSERT_STR_EQ(res[0].name, "Chan D");
}

TEST(sub_opml) {
    const char* txt = "<opml><body><outline text=\"Chan E\" xmlUrl=\"https://www.youtube.com/feeds/videos.xml?channel_id=UCeeeeeeeeeeeeeeeeeeeeee\"/></body></opml>";
    auto res = parse(txt);
    ASSERT_TRUE(res.size() >= 1);
    ASSERT_STR_EQ(res[0].channelId, "UCeeeeeeeeeeeeeeeeeeeeee");
    ASSERT_STR_EQ(res[0].name, "Chan E");
}

TEST(sub_fallback_scan) {
    const char* txt = "some text UCffffffffffffffffffffff more";
    auto res = parse(txt);
    ASSERT_EQ(res.size(), (size_t)1);
    ASSERT_STR_EQ(res[0].channelId, "UCffffffffffffffffffffff");
}

TEST(sub_dedup) {
    const char* txt = R"({"a":"UCgggggggggggggggggggggg","b":"UCgggggggggggggggggggggg"})";
    auto res = parse(txt);
    ASSERT_EQ(res.size(), (size_t)1);
}

TEST(sub_empty) {
    auto res = parse("nothing here");
    ASSERT_EQ(res.size(), (size_t)0);
}