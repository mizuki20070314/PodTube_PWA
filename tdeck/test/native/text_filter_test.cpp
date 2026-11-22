#include "test.h"
#include "core/utf8.h"
#include <cstdint>
#include <string>

using namespace pt::utf8;

namespace {
// Stand-in for the Japanese bitmap font: printable ASCII, kana, the CJK
// punctuation the UI uses and a few kanji. Emoji, U+2728 and the simplified
// kanji used below are absent, as they are in the real font.
bool jpFontHas(uint32_t cp) {
    if (cp >= 0x20 && cp <= 0x7E) return true;
    if (cp >= 0x3041 && cp <= 0x3096) return true;   // hiragana
    if (cp >= 0x30A0 && cp <= 0x30FF) return true;   // katakana, ー
    if (cp >= 0x3001 && cp <= 0x3003) return true;   // 、。〃
    if (cp == 0x300C || cp == 0x300D) return true;   // 「」
    if (cp == 0x3010 || cp == 0x3011) return true;   // 【】
    if (cp == 0x301C) return true;                   // 〜
    if (cp == 0x2605) return true;                   // ★ (BMP symbol the font does have)
    // 日 本 語 公 式
    if (cp == 0x65E5 || cp == 0x672C || cp == 0x8A9E || cp == 0x516C || cp == 0x5F0F) return true;
    return false;
}

bool asciiOnly(uint32_t cp) { return cp >= 0x20 && cp <= 0x7E; }
} // namespace

TEST(drawable_drops_emoji_keeps_text) {
    // U+1F3B5 (musical note emoji), 日本語, U+2728 (sparkles: BMP, absent from the font)
    std::string in = encode(0x1F3B5) + " " + encode(0x65E5) + encode(0x672C) + encode(0x8A9E) + " " + encode(0x2728);
    ASSERT_STR_EQ(toDrawable(in, jpFontHas), std::string(encode(0x65E5) + encode(0x672C) + encode(0x8A9E)));
}

TEST(drawable_all_emoji_is_empty) {
    std::string in = encode(0x1F3B5) + encode(0x2728) + encode(0x200D);
    ASSERT_STR_EQ(toDrawable(in, jpFontHas), std::string(""));
}

TEST(drawable_variation_selector_and_zwj) {
    // U+2605 is in the font; U+FE0F (variation selector 16) and U+200D (ZWJ) are not drawable.
    std::string in = encode(0x2605) + encode(0xFE0F) + encode(0x200D);
    ASSERT_STR_EQ(toDrawable(in, jpFontHas), encode(0x2605));
}

TEST(drawable_arabic_and_missing_kanji_dropped) {
    // Arabic (U+0645 U+0631), simplified 简 (U+7B80) and 体 (U+4F53) are not in the font.
    std::string in = encode(0x0645) + encode(0x0631) + " " + encode(0x7B80) + encode(0x4F53) + " hello";
    ASSERT_STR_EQ(toDrawable(in, jpFontHas), std::string("hello"));
}

TEST(drawable_collapses_and_trims_spaces) {
    std::string in = "  a \t  b\r\n c  ";
    ASSERT_STR_EQ(toDrawable(in, jpFontHas), std::string("a b c"));
}

TEST(drawable_single_line_turns_newlines_into_spaces) {
    ASSERT_STR_EQ(toDrawable("a\n\nb", jpFontHas, true), std::string("a b"));
}

TEST(drawable_multi_line_keeps_hard_breaks) {
    // Paragraph breaks survive; spaces around them are trimmed.
    ASSERT_STR_EQ(toDrawable("x \n\n  y  ", jpFontHas, false), std::string("x\n\ny"));
}

TEST(drawable_ideographic_and_nbsp_become_space) {
    ASSERT_STR_EQ(toDrawable("A\xE3\x80\x80" "B", jpFontHas), std::string("A B"));   // U+3000
    ASSERT_STR_EQ(toDrawable(std::string("a") + encode(0x00A0) + encode(0x00A0) + "b", jpFontHas),
                  std::string("a b"));
}

TEST(drawable_fullwidth_ascii_falls_back) {
    // ＮＨＫ（公式） -> NHK(公式): the fullwidth letters and brackets are absent from the font.
    std::string in = encode(0xFF2E) + encode(0xFF28) + encode(0xFF2B) + encode(0xFF08) +
                     encode(0x516C) + encode(0x5F0F) + encode(0xFF09);
    ASSERT_STR_EQ(toDrawable(in, jpFontHas), std::string("NHK(") + encode(0x516C) + encode(0x5F0F) + ")");
}

TEST(drawable_quote_and_dash_fallback) {
    // Curly quote U+2019 and em dash U+2015 are absent; ASCII ' and - are used instead.
    std::string in = encode(0x2019) + encode(0x2015);
    ASSERT_STR_EQ(toDrawable(in, asciiOnly), std::string("'-"));
}

TEST(drawable_controls_and_invalid_bytes_dropped) {
    // C0 control, DEL, a lone continuation byte (invalid UTF-8 -> U+FFFD).
    std::string in = std::string("a\x01" "b\x7F" "c") + std::string("\x9F") + "d";
    ASSERT_STR_EQ(toDrawable(in, asciiOnly), std::string("abcd"));
}

TEST(drawable_never_asks_font_about_supplementary_planes) {
    uint32_t maxSeen = 0;
    auto pred = [&](uint32_t cp) { if (cp > maxSeen) maxSeen = cp; return true; };
    std::string in = encode(0x1F600) + "a" + encode(0x1D11E) + "b";
    ASSERT_STR_EQ(toDrawable(in, pred), std::string("ab"));
    ASSERT_TRUE(maxSeen <= 0xFFFF);
}

TEST(drawable_brackets_emptied_by_the_filter_go) {
    // Hangul is absent from the font: the brackets around it are left empty and go.
    ASSERT_STR_EQ(toDrawable("PSY - GANGNAM STYLE(강남스타일) M/V", jpFontHas, true, true),
                  std::string("PSY - GANGNAM STYLE M/V"));
    ASSERT_STR_EQ(toDrawable("（한）Title", jpFontHas, true, true), std::string("Title"));
    ASSERT_STR_EQ(toDrawable("【한】 Title", jpFontHas, true, true), std::string("Title"));
    ASSERT_STR_EQ(toDrawable("「한」Title", jpFontHas, true, true), std::string("Title"));
    ASSERT_STR_EQ(toDrawable("[한] Title", jpFontHas, true, true), std::string("Title"));
    ASSERT_STR_EQ(toDrawable("A (한) B", jpFontHas, true, true), std::string("A B"));
    ASSERT_STR_EQ(toDrawable("[(한)] X", jpFontHas, true, true), std::string("X"));
    ASSERT_STR_EQ(toDrawable("(한)", jpFontHas, true, true), std::string(""));
}

TEST(drawable_brackets_empty_in_the_input_stay) {
    // A pair that was empty before filtering is not removed: nothing was emptied.
    ASSERT_STR_EQ(toDrawable("Song ()", jpFontHas, true, true), std::string("Song ()"));
    ASSERT_STR_EQ(toDrawable("A [] B", jpFontHas, true, true), std::string("A [] B"));
    ASSERT_STR_EQ(toDrawable("(A) 한", jpFontHas, true, true), std::string("(A)"));
    // The caret path (trimEnds false) keeps the pair as typed.
    ASSERT_STR_EQ(toDrawable("(한) T", jpFontHas, true, false), std::string("() T"));
}

TEST(drawable_emptied_brackets_multiline_and_idempotent) {
    // A paragraph break in a comment stays; the emptied pairs around it go.
    const std::string once = toDrawable("A (한)\nB 【한】", jpFontHas, false, true);
    ASSERT_STR_EQ(once, std::string("A\nB"));
    ASSERT_STR_EQ(toDrawable(once, jpFontHas, false, true), once);
    const std::string title = toDrawable("PSY - GANGNAM STYLE(강남스타일) M/V", jpFontHas, true, true);
    ASSERT_STR_EQ(toDrawable(title, jpFontHas, true, true), title);
}

TEST(drawable_keeps_edges_when_asked) {
    // Caret measurement: trailing and leading spaces stay as one space each.
    ASSERT_STR_EQ(toDrawable(" a  b ", asciiOnly, true, false), std::string(" a b "));
    ASSERT_STR_EQ(toDrawable("   ", asciiOnly, true, false), std::string(" "));
    ASSERT_STR_EQ(toDrawable("   ", asciiOnly, true, true), std::string(""));
}

TEST(drawable_is_idempotent) {
    const std::string samples[] = {
        std::string("  ") + encode(0x1F3B5) + " 日本語  test ",
        encode(0x0645) + "x \n y",
        std::string("A\xE3\x80\x80" "B\n\nC"),
    };
    for (const auto& s : samples) {
        std::string once = toDrawable(s, jpFontHas, false);
        ASSERT_STR_EQ(toDrawable(once, jpFontHas, false), once);
    }
}

TEST(drawable_empty_input) {
    ASSERT_STR_EQ(toDrawable("", jpFontHas), std::string(""));
    ASSERT_STR_EQ(toDrawable("plain ascii", jpFontHas), std::string("plain ascii"));
}

TEST(drawable_droppable_classes) {
    ASSERT_TRUE(isDroppable(0x200D));    // ZWJ
    ASSERT_TRUE(isDroppable(0xFE0F));    // variation selector 16
    ASSERT_TRUE(isDroppable(0x1F3B5));   // emoji
    ASSERT_TRUE(isDroppable(0x0645));    // Arabic
    ASSERT_TRUE(isDroppable(0x0301));    // combining acute
    ASSERT_TRUE(isDroppable(0xE000));    // private use
    ASSERT_TRUE(isDroppable(0xFFFD));    // replacement character
    ASSERT_TRUE(!isDroppable(0x2728));   // BMP symbol: the font decides
    ASSERT_TRUE(!isDroppable(0x3042));   // hiragana
    ASSERT_TRUE(!isDroppable(0x3099));   // combining voiced sound mark (Japanese): the font decides
    ASSERT_TRUE(!isDroppable(0x41));     // ASCII
}

TEST(drawable_fallback_table) {
    ASSERT_EQ(fallbackCodePoint(0xFF21), (uint32_t)'A');
    ASSERT_EQ(fallbackCodePoint(0xFF5E), (uint32_t)'~');
    ASSERT_EQ(fallbackCodePoint(0x2019), (uint32_t)'\'');
    ASSERT_EQ(fallbackCodePoint(0x2212), (uint32_t)'-');
    ASSERT_EQ(fallbackCodePoint(0x3042), (uint32_t)0);
    ASSERT_TRUE(isSpaceVariant(0x3000));
    ASSERT_TRUE(!isSpaceVariant(0x3001));
}

TEST(utf8_encode_roundtrip) {
    const uint32_t cps[] = {0x41, 0xE9, 0x3042, 0x1F3B5, 0x10FFFF};
    for (uint32_t cp : cps) {
        std::string e = encode(cp);
        size_t i = 0;
        ASSERT_EQ(next(e.c_str(), e.size(), i), cp);
        ASSERT_EQ(i, e.size());
    }
    ASSERT_STR_EQ(encode(0xD800), encode(0xFFFD));   // surrogate -> U+FFFD
}
