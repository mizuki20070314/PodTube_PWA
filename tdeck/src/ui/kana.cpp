#include "ui/kana.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ui {

namespace {

bool isVowel(char c) { return c=='a'||c=='i'||c=='u'||c=='e'||c=='o'; }
bool isConsonant(char c) {
    return (c>='a' && c<='z') && !isVowel(c);
}

std::map<std::string,std::string>& table() {
    static std::map<std::string,std::string> t;
    if (!t.empty()) return t;
    auto add = [&](const char* r, const char* k){ t[r]=k; };

    // vowels
    add("a","あ"); add("i","い"); add("u","う"); add("e","え"); add("o","お");
    // k
    add("ka","か"); add("ki","き"); add("ku","く"); add("ke","け"); add("ko","こ");
    add("kya","きゃ"); add("kyu","きゅ"); add("kyo","きょ");
    add("kwa","くぁ");
    // g
    add("ga","が"); add("gi","ぎ"); add("gu","ぐ"); add("ge","げ"); add("go","ご");
    add("gya","ぎゃ"); add("gyu","ぎゅ"); add("gyo","ぎょ");
    // s
    add("sa","さ"); add("shi","し"); add("si","し"); add("su","す"); add("se","せ"); add("so","そ");
    add("sha","しゃ"); add("shu","しゅ"); add("sho","しょ");
    add("sya","しゃ"); add("syu","しゅ"); add("syo","しょ");
    add("tsa","つぁ");
    // z
    add("za","ざ"); add("ji","じ"); add("zi","じ"); add("zu","ず"); add("ze","ぜ"); add("zo","ぞ");
    add("ja","じゃ"); add("ju","じゅ"); add("jo","じょ");
    add("zya","じゃ"); add("zyu","じゅ"); add("zyo","じょ");
    add("jya","じゃ"); add("jyu","じゅ"); add("jyo","じょ");
    // t
    add("ta","た"); add("chi","ち"); add("ti","ち"); add("tsu","つ"); add("tu","つ"); add("te","て"); add("to","と");
    add("cha","ちゃ"); add("chu","ちゅ"); add("cho","ちょ");
    add("tya","ちゃ"); add("tyu","ちゅ"); add("tyo","ちょ");
    add("tsu","つ");
    // d
    add("da","だ"); add("di","ぢ"); add("du","づ"); add("de","で"); add("do","ど");
    add("dya","ぢゃ"); add("dyu","ぢゅ"); add("dyo","ぢょ");
    // n
    add("na","な"); add("ni","に"); add("nu","ぬ"); add("ne","ね"); add("no","の");
    add("nya","にゃ"); add("nyu","にゅ"); add("nyo","にょ");
    // h
    add("ha","は"); add("hi","ひ"); add("fu","ふ"); add("hu","ふ"); add("he","へ"); add("ho","ほ");
    add("hya","ひゃ"); add("hyu","ひゅ"); add("hyo","ひょ");
    // b
    add("ba","ば"); add("bi","び"); add("bu","ぶ"); add("be","べ"); add("bo","ぼ");
    add("bya","びゃ"); add("byu","びゅ"); add("byo","びょ");
    // p
    add("pa","ぱ"); add("pi","ぴ"); add("pu","ぷ"); add("pe","ぺ"); add("po","ぽ");
    add("pya","ぴゃ"); add("pyu","ぴゅ"); add("pyo","ぴょ");
    // m
    add("ma","ま"); add("mi","み"); add("mu","む"); add("me","め"); add("mo","も");
    add("mya","みゃ"); add("myu","みゅ"); add("myo","みょ");
    // y
    add("ya","や"); add("yu","ゆ"); add("yo","よ");
    // r
    add("ra","ら"); add("ri","り"); add("ru","る"); add("re","れ"); add("ro","ろ");
    add("rya","りゃ"); add("ryu","りゅ"); add("ryo","りょ");
    // w
    add("wa","わ"); add("wo","を"); add("wi","ゐ"); add("we","ゑ");
    // small kana via x/l
    add("xa","ぁ"); add("xi","ぃ"); add("xu","ぅ"); add("xe","ぇ"); add("xo","ぉ");
    add("la","ぁ"); add("li","ぃ"); add("lu","ぅ"); add("le","ぇ"); add("lo","ぉ");
    add("xtu","っ"); add("ltu","っ"); add("xtsu","っ"); add("ltsu","っ");
    add("xya","ゃ"); add("xyu","ゅ"); add("xyo","ょ");
    add("lya","ゃ"); add("lyu","ゅ"); add("lyo","ょ");
    add("xwa","ゎ"); add("lwa","ゎ");
    // punctuation
    add("-","ー");
    add(",","、");
    add(".","。");
    add("[","「");
    add("]","」");
    // nn handled separately; n alone stays pending until flush
    return t;
}

std::vector<std::string> sortedKeys() {
    static std::vector<std::string> keys;
    if (!keys.empty()) return keys;
    auto& t = table();
    for (auto& kv : t) keys.push_back(kv.first);
    std::sort(keys.begin(), keys.end(), [](const std::string&a, const std::string&b){
        if (a.size() != b.size()) return a.size() > b.size();
        return a < b;
    });
    return keys;
}


} // namespace

RomajiKana::RomajiKana() {}

void RomajiKana::convert(std::string& out, bool end) {
    std::string p = pending_;
    size_t i = 0;
    auto& t = table();
    auto keys = sortedKeys();
    while (i < p.size()) {
        // double consonant (except n)
        if (i + 1 < p.size() && p[i] == p[i+1] && isConsonant(p[i]) && p[i] != 'n') {
            out += "っ";
            ++i;
            continue;
        }
        // n handling
        if (p[i] == 'n') {
            if (i + 1 < p.size() && p[i+1] == 'n') { out += "ん"; i += 2; continue; }
            if (i + 1 < p.size() && p[i+1] == '\'') { out += "ん"; i += 2; continue; }
            if (i + 1 < p.size() && isConsonant(p[i+1]) && p[i+1] != 'y') {
                out += "ん"; ++i; continue;
            }
            if (i + 1 == p.size()) {
                // trailing n
                if (end) { out += "ん"; ++i; }
                else break;
                continue;
            }
            // n followed by vowel/y: fall through to table lookup (na, nya...)
        }
        // table lookup longest
        bool matched = false;
        for (auto& key : keys) {
            if (i + key.size() <= p.size() && p.compare(i, key.size(), key) == 0) {
                out += t[key];
                i += key.size();
                matched = true;
                break;
            }
        }
        if (matched) continue;
        // prefix check
        std::string rest = p.substr(i);
        bool isPref = false;
        for (auto& key : keys) {
            if (key.size() >= rest.size() && key.compare(0, rest.size(), rest) == 0) { isPref = true; break; }
        }
        if (rest == "n") isPref = true;
        if (isPref) {
            if (end) {
                // commit literally
                out += rest;
                i = p.size();
            } else {
                break;
            }
            continue;
        }
        // commit first char literally
        out.push_back(p[i]);
        ++i;
    }
    pending_ = p.substr(i);
}

bool RomajiKana::feed(char c, std::string& commit, std::string& preedit) {
    char lc = c;
    if (lc >= 'A' && lc <= 'Z') lc = lc - 'A' + 'a';
    // digits and others pass through; just append
    std::string before = pending_;
    pending_.push_back(lc);
    std::string out;
    convert(out, false);
    // out contains newly committed kana
    if (!out.empty()) commit += out;
    preedit = pending_;
    // feed always "consumed" in the sense of updating state; return true
    return true;
}

bool RomajiKana::backspace(std::string& preedit) {
    if (pending_.empty()) return false;
    pending_.pop_back();
    preedit = pending_;
    return true;
}

void RomajiKana::flush(std::string& commit) {
    std::string out;
    convert(out, true);
    if (!out.empty()) commit += out;
    pending_.clear();
}

void RomajiKana::reset() {
    pending_.clear();
}

std::string toKatakana(const std::string& utf8) {
    std::string out;
    size_t i = 0, n = utf8.size();
    while (i < n) {
        // decode code point manually
        unsigned char c = (unsigned char)utf8[i];
        uint32_t cp;
        size_t len;
        if (c < 0x80) { cp = c; len = 1; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; len = 2; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; len = 3; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; len = 4; }
        else { out.push_back(utf8[i]); ++i; continue; }
        if (i + len > n) { out.push_back(utf8[i]); ++i; continue; }
        for (size_t k = 1; k < len; ++k) {
            unsigned char cc = (unsigned char)utf8[i+k];
            if ((cc & 0xC0) != 0x80) { cp = 0; len = 0; break; }
            cp = (cp << 6) | (cc & 0x3F);
        }
        if (len == 0) { out.push_back(utf8[i]); ++i; continue; }
        i += len;
        // hiragana -> katakana offset +0x60 for U+3041..U+3096
        if (cp >= 0x3041 && cp <= 0x3096) cp += 0x60;
        // encode cp back to utf8
        if (cp < 0x80) out.push_back((char)cp);
        else if (cp < 0x800) {
            out.push_back((char)(0xC0 | (cp >> 6)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back((char)(0xE0 | (cp >> 12)));
            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        } else {
            out.push_back((char)(0xF0 | (cp >> 18)));
            out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back((char)(0x80 | (cp & 0x3F)));
        }
    }
    return out;
}

} // namespace ui