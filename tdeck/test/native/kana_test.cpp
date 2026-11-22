#include "test.h"
#include "ui/kana.h"
#include <string>

using namespace ui;

static std::string convert(const std::string& in) {
    RomajiKana c;
    std::string commit, preedit;
    for (char ch : in) c.feed(ch, commit, preedit);
    c.flush(commit);
    return commit;
}

TEST(kana_basic) {
    ASSERT_STR_EQ(convert("kyouhaiitenkidesune"), "きょうはいいてんきですね");
}
TEST(kana_shinbun) { ASSERT_STR_EQ(convert("shinbun"), "しんぶん"); }
TEST(kana_konnichiha) { ASSERT_STR_EQ(convert("kon'nichiha"), "こんにちは"); }
TEST(kana_konnnichiha) { ASSERT_STR_EQ(convert("konnnichiha"), "こんにちは"); }
TEST(kana_zettai) { ASSERT_STR_EQ(convert("zettai"), "ぜったい"); }
TEST(kana_tokkyo) { ASSERT_STR_EQ(convert("tokkyo"), "とっきょ"); }
TEST(kana_ryokou) { ASSERT_STR_EQ(convert("ryokou"), "りょこう"); }
TEST(kana_atti) { ASSERT_STR_EQ(convert("atti"), "あっち"); }
TEST(kana_to_katakana) {
    ASSERT_STR_EQ(toKatakana("あいう"), "アイウ");
}
TEST(kana_backspace) {
    RomajiKana c;
    std::string commit, preedit;
    c.feed('k', commit, preedit);
    ASSERT_STR_EQ(preedit, "k");
    bool consumed = c.backspace(preedit);
    ASSERT_TRUE(consumed);
    ASSERT_STR_EQ(preedit, "");
    consumed = c.backspace(preedit);
    ASSERT_TRUE(!consumed);
}