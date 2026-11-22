#include "test.h"
#include "core/historymerge.h"
#include "net/models.h"

#include <cmath>
#include <string>
#include <vector>

using namespace historymerge;
using namespace pt::net;

static VideoItem V(const std::string& id) {
    VideoItem v; v.id = id; v.title = id; v.channelName = "c";
    return v;
}
static FeedItem VI(const std::string& id) {
    FeedItem f; f.type = FeedItemType::Video; f.video = V(id); return f;
}
static FeedItem SH(const std::vector<std::string>& ids) {
    FeedItem f; f.type = FeedItemType::Shorts;
    for (auto& id : ids) f.videos.push_back(V(id));
    return f;
}
static FeedItem TXT(const std::string& t) {
    FeedItem f; f.type = FeedItemType::Text; f.text = t; return f;
}

static std::string show(const std::vector<FeedItem>& items) {
    std::string out;
    for (size_t i = 0; i < items.size(); ++i) {
        if (i) out += " ";
        if (items[i].type == FeedItemType::Video) out += items[i].video.id;
        else if (items[i].type == FeedItemType::Shorts) {
            out += "[";
            for (size_t k = 0; k < items[i].videos.size(); ++k) {
                if (k) out += ",";
                out += items[i].videos[k].id;
            }
            out += "]";
        } else if (items[i].type == FeedItemType::Text) out += "#" + items[i].text;
        else out += "?";
    }
    return out;
}

static const long long NOW = 1700000000000LL;
static const long long M = 60000LL;

static PlayEntry E(const std::string& id, long long minAgo) {
    PlayEntry e; e.video = V(id); e.t = NOW - minAgo * M; return e;
}

TEST(hm_shorts) {
    std::vector<PlayEntry> entries = { E("A",5), E("S1",30), E("C",120) };
    Session s(NOW, entries);
    std::vector<FeedItem> page;
    page.push_back(VI("A")); page.push_back(VI("B"));
    page.push_back(SH({"S1","S2"}));
    page.push_back(VI("C"));
    auto out = s.page(page, false);
    ASSERT_STR_EQ(show(out), "A B [S1,S2] C");
    // inserted empty
    ASSERT_TRUE(s.inserted().empty());
}

TEST(hm_paging) {
    std::vector<PlayEntry> entries = { E("A",10), E("X", 3*1440) };
    Session s(NOW, entries);
    std::vector<FeedItem> p1 = { VI("A"), VI("B"), VI("C") };
    auto o1 = s.page(p1, false);
    ASSERT_STR_EQ(show(o1), "A B C");
    std::vector<FeedItem> p2 = { VI("D"), VI("X"), VI("E") };
    auto o2 = s.page(p2, true);
    ASSERT_STR_EQ(show(o2), "D X E");
}

TEST(hm_between) {
    std::vector<PlayEntry> entries = { E("A",60), E("B",180), E("C",300), E("L",120) };
    Session s(NOW, entries);
    std::vector<FeedItem> page = { VI("N1"), VI("A"), VI("N2"), VI("B"), VI("N3"), VI("C"), VI("N4") };
    auto out = s.page(page, true);
    ASSERT_STR_EQ(show(out), "N1 A N2 L B N3 C N4");
}

TEST(hm_top) {
    std::vector<PlayEntry> entries = { E("A",10), E("L",1) };
    Session s(NOW, entries);
    std::vector<FeedItem> page = { VI("N1"), VI("A") };
    auto out = s.page(page, true);
    ASSERT_STR_EQ(show(out), "L N1 A");
}

TEST(hm_noanchor_waits) {
    std::vector<PlayEntry> entries = { E("F",30), E("O",300) };
    Session s(NOW, entries);
    std::vector<FeedItem> page = { VI("N1"), VI("N2"), VI("N3") };
    auto out = s.page(page, false);
    ASSERT_STR_EQ(show(out), "F N1 N2 N3");
}

TEST(hm_noanchor_end) {
    std::vector<PlayEntry> entries = { E("F",30), E("O",300) };
    Session s(NOW, entries);
    std::vector<FeedItem> page = { VI("N1"), VI("N2"), VI("N3") };
    auto out = s.page(page, true);
    ASSERT_STR_EQ(show(out), "F N1 N2 N3 O");
}

TEST(hm_later) {
    std::vector<PlayEntry> entries = { E("A",10), E("B",200), E("P",180) };
    Session s(NOW, entries);
    std::vector<FeedItem> p1 = { VI("A"), VI("N1"), VI("N2") };
    auto o1 = s.page(p1, false);
    ASSERT_STR_EQ(show(o1), "A N1 N2");
    std::vector<FeedItem> p2 = { VI("N3"), VI("B") };
    auto o2 = s.page(p2, true);
    ASSERT_STR_EQ(show(o2), "N3 P B");
}

TEST(hm_twoontop) {
    std::vector<PlayEntry> entries = { E("A",60), E("L1",5), E("L2",20) };
    Session s(NOW, entries);
    std::vector<FeedItem> page = { VI("A"), VI("N1") };
    auto out = s.page(page, true);
    ASSERT_STR_EQ(show(out), "L1 L2 A N1");
}

TEST(hm_lifted) {
    std::vector<PlayEntry> entries = { E("A",100), E("B",20), E("L",30) };
    Session s(NOW, entries);
    std::vector<FeedItem> page = { VI("A"), VI("B"), VI("C") };
    auto out = s.page(page, true);
    std::string sh = show(out);
    // starts with A B and contains L
    ASSERT_TRUE(sh.find("L") != std::string::npos);
    // first two tokens AB
    ASSERT_TRUE(sh.rfind("AB",0)==0 || sh.substr(0,2)=="AB" || sh.find("A B")==0);
}

TEST(hm_none) {
    std::vector<PlayEntry> entries = {};
    Session s(NOW, entries);
    std::vector<FeedItem> page = { VI("A"), VI("B") };
    auto out = s.page(page, true);
    ASSERT_STR_EQ(show(out), "A B");
}

TEST(hm_old) {
    std::vector<PlayEntry> entries = { E("OLD", 31*1440) };
    Session s(NOW, entries);
    std::vector<FeedItem> page = { VI("A"), VI("B") };
    auto out = s.page(page, true);
    ASSERT_STR_EQ(show(out), "A B");
}

TEST(hm_empty) {
    std::vector<PlayEntry> entries = { E("F",3) };
    Session s(NOW, entries);
    std::vector<FeedItem> page = {};
    auto out = s.page(page, true);
    ASSERT_STR_EQ(show(out), "F");
}

TEST(hm_fallback) {
    std::vector<PlayEntry> entries = { E("X",5), E("Y",50), E("Z",500) };
    Session s(NOW, entries);
    std::vector<FeedItem> page = {};
    auto out = s.page(page, true);
    ASSERT_STR_EQ(show(out), "X Y Z");
}

TEST(hm_headers) {
    std::vector<PlayEntry> entries = { E("A",60), E("L",90) };
    Session s(NOW, entries);
    std::vector<FeedItem> page;
    page.push_back(TXT("today"));
    page.push_back(VI("A"));
    page.push_back(TXT("older"));
    page.push_back(VI("B"));
    auto out = s.page(page, true);
    ASSERT_STR_EQ(show(out), "#today A L #older B");
}

TEST(hm_header_top) {
    std::vector<PlayEntry> entries = { E("A",60), E("L",5) };
    Session s(NOW, entries);
    std::vector<FeedItem> page;
    page.push_back(TXT("today"));
    page.push_back(VI("A"));
    page.push_back(VI("B"));
    auto out = s.page(page, true);
    ASSERT_STR_EQ(show(out), "#today L A B");
}

TEST(hm_shelf) {
    std::vector<VideoItem> acc = { V("a1"), V("a2"), V("a3"), V("a4") };
    auto sh = shelf(acc, 3, NOW, {});
    ASSERT_EQ(sh.size(), (size_t)3);
}

TEST(hm_estimate) {
    std::map<std::string, PlayEntry> byId;
    PlayEntry a = E("a", 60); // t = NOW-60
    PlayEntry b = E("b", 180);
    byId["a"] = a;
    byId["b"] = b;
    std::vector<std::string> ids = { "n", "a", "m", "b" };
    std::vector<double> est;
    ASSERT_TRUE(estimate(ids, byId, NOW, est));
    ASSERT_EQ(est.size(), (size_t)4);
    // minutes ago
    for (size_t i = 0; i < est.size(); ++i) {
        long long mins = (long long)(long long)std::round((NOW - est[i]) / M);
        printf("est[%zu]=%lld min\n", i, mins);
    }
    ASSERT_EQ((long long)(long long)std::round((NOW - est[0]) / M), 30LL);
    ASSERT_EQ((long long)(long long)std::round((NOW - est[1]) / M), 60LL);
    ASSERT_EQ((long long)(long long)std::round((NOW - est[2]) / M), 120LL);
    ASSERT_EQ((long long)(long long)std::round((NOW - est[3]) / M), 180LL);
}

TEST(hm_estimate_none) {
    std::map<std::string, PlayEntry> byId;
    std::vector<std::string> ids = { "n", "m" };
    std::vector<double> est;
    ASSERT_TRUE(!estimate(ids, byId, NOW, est));
}