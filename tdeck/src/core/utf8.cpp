#include "core/utf8.h"

#include <algorithm>
#include <cstring>

namespace pt { namespace utf8 {

namespace {
bool isSpace(uint32_t cp) {
    return cp == 0x20 || cp == 0x09 || cp == 0x0A || cp == 0x0D ||
           cp == 0x0B || cp == 0x0C;
}
bool isControl(uint32_t cp) {
    return (cp < 0x20 && cp != 0x0A) || cp == 0x7F ||
           (cp >= 0x80 && cp <= 0x9F);
}
}

uint32_t next(const char* s, size_t n, size_t& i) {
    if (i >= n) return 0;
    unsigned char c = static_cast<unsigned char>(s[i]);
    uint32_t cp = 0;
    size_t len = 0;
    if (c < 0x80) { cp = c; len = 1; }
    else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; len = 2; }
    else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; len = 3; }
    else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; len = 4; }
    else {
        ++i;
        return 0xFFFD;
    }
    if (i + len > n) { ++i; return 0xFFFD; }
    for (size_t k = 1; k < len; ++k) {
        unsigned char cc = static_cast<unsigned char>(s[i + k]);
        if ((cc & 0xC0) != 0x80) { ++i; return 0xFFFD; }
        cp = (cp << 6) | (cc & 0x3F);
    }
    if (len == 2 && cp < 0x80) { ++i; return 0xFFFD; }
    if (len == 3 && cp < 0x800) { ++i; return 0xFFFD; }
    if (len == 4 && cp < 0x10000) { ++i; return 0xFFFD; }
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) { ++i; return 0xFFFD; }
    i += len;
    return cp;
}

size_t length(const std::string& s) {
    size_t i = 0, n = s.size(), count = 0;
    while (i < n) { next(s.c_str(), n, i); ++count; }
    return count;
}

size_t byteOffset(const std::string& s, size_t cpIndex) {
    size_t i = 0, n = s.size(), count = 0;
    while (i < n && count < cpIndex) { next(s.c_str(), n, i); ++count; }
    return i;
}

void deleteLast(std::string& s) {
    if (s.empty()) return;
    size_t i = s.size();
    size_t start = i;
    for (size_t back = 1; back <= 4 && back <= i; ++back) {
        size_t pos = i - back;
        unsigned char c = static_cast<unsigned char>(s[pos]);
        bool lead = (c < 0x80) || ((c & 0xC0) == 0xC0);
        if (lead) { start = pos; break; }
    }
    s.erase(start);
}

std::string sanitize(const std::string& s, bool collapseWhitespace) {
    std::string out;
    size_t i = 0, n = s.size();
    bool pendingSpace = false;
    while (i < n) {
        size_t start = i;
        uint32_t cp = next(s.c_str(), n, i);
        size_t len = i - start;
        if (isControl(cp)) continue;
        if (cp == 0x0A) {
            pendingSpace = false;
            out.push_back('\n');
            continue;
        }
        if (isSpace(cp)) {
            if (collapseWhitespace) {
                if (!out.empty() && out.back() != '\n') pendingSpace = true;
            } else {
                out.append(s, start, len);
            }
            continue;
        }
        if (collapseWhitespace && pendingSpace) {
            if (out.empty() || out.back() != ' ') out.push_back(' ');
            pendingSpace = false;
        }
        out.append(s, start, len);
    }
    return out;
}

std::string encode(uint32_t cp) {
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) cp = 0xFFFD;
    std::string out;
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
    return out;
}

std::string fitWidth(const std::string& s, int maxPx, const WidthFn& widthFn) {
    struct Cp { size_t start; size_t len; };
    std::vector<Cp> cps;
    size_t idx = 0, n = s.size();
    while (idx < n) {
        size_t st = idx;
        next(s.c_str(), n, idx);
        cps.push_back({st, idx - st});
    }
    int total = 0;
    for (auto& c : cps) total += widthFn(s.c_str() + c.start, c.len);
    if (total <= maxPx) return s;
    const char* ell = "...";
    int ellW = 0;
    for (int k = 0; k < 3; ++k) ellW += widthFn(ell + k, 1);
    int used = 0;
    size_t cut = 0;
    for (auto& c : cps) {
        int w = widthFn(s.c_str() + c.start, c.len);
        if (used + w + ellW > maxPx) break;
        used += w;
        cut = c.start + c.len;
    }
    std::string out = s.substr(0, cut);
    out += "...";
    return out;
}

std::vector<std::string> wrap(const std::string& s, int maxPx, int maxLines,
                               const WidthFn& widthFn) {
    struct Cp { size_t start; size_t len; uint32_t cp; };
    std::vector<std::string> lines;
    if (maxLines <= 0) return lines;
    if (maxPx < 1) maxPx = 1;

    // Explicit newlines are hard breaks. The old implementation treated '\n'
    // as an invisible zero-width code point, so a single "line" could contain
    // several embedded newlines. drawString() then reset the cursor mid-line
    // to x=0, which made the following text's leading characters disappear or
    // overlap the line above.
    std::vector<std::string> segments;
    size_t segStart = 0;
    while (segStart <= s.size()) {
        size_t nl = s.find('\n', segStart);
        if (nl == std::string::npos) { segments.push_back(s.substr(segStart)); break; }
        segments.push_back(s.substr(segStart, nl - segStart));
        segStart = nl + 1;
    }

    bool truncated = false;
    for (size_t si = 0; si < segments.size(); ++si) {
        const auto& seg = segments[si];
        std::vector<Cp> cps;
        size_t idx = 0, n = seg.size();
        while (idx < n) {
            size_t st = idx;
            uint32_t cp = next(seg.c_str(), n, idx);
            cps.push_back({st, idx - st, cp});
        }
        size_t i = 0;
        while (i < cps.size() && (int)lines.size() < maxLines) {
            int used = 0;
            size_t j = i;
            size_t lastBreak = i;
            bool hadBreak = false;
            while (j < cps.size()) {
                int w = widthFn(seg.c_str() + cps[j].start, cps[j].len);
                if (w < 0) w = 0;
                if (used + w > maxPx && j > i) break;
                used += w;
                ++j;
                if (cps[j-1].cp == 0x20 || cps[j-1].cp >= 0x3000) {
                    lastBreak = j;
                    hadBreak = true;
                }
            }
            bool lastPiece = (j >= cps.size());
            size_t endIdx;
            if (lastPiece) endIdx = cps.size();
            else if (hadBreak && lastBreak > i) endIdx = lastBreak;
            else endIdx = (j > i) ? j : i + 1;  // never zero: first char survives
            if (endIdx <= i) endIdx = i + 1;

            // Always start at the current code point. The old code advanced i
            // past skipped spaces before computing byteStart on continuation
            // lines, which could make a line start after its first character.
            size_t byteStart = cps[i].start;
            size_t byteEnd = cps[endIdx-1].start + cps[endIdx-1].len;
            std::string line = seg.substr(byteStart, byteEnd - byteStart);
            while (!line.empty() && line.back() == ' ') line.pop_back();
            size_t lead = 0;
            while (lead < line.size() && line[lead] == ' ') ++lead;
            line = line.substr(lead);
            lines.push_back(line);

            i = endIdx;
            while (i < cps.size() && cps[i].cp == 0x20) ++i;
        }
        if ((int)lines.size() >= maxLines) {
            // Only append the ellipsis when text was actually omitted because
            // of maxLines, not merely because a segment needed wrapping.
            if (i < cps.size() || si + 1 < segments.size()) truncated = true;
            break;
        }
    }
    if (truncated && !lines.empty()) {
        std::string& last = lines.back();
        while (!last.empty() && last.back() == ' ') last.pop_back();
        last += "...";
    }
    if (lines.empty()) lines.push_back("");
    return lines;
}

bool isDroppable(uint32_t cp) {
    if (cp > 0xFFFF) return true;                          // emoji, pictographs, ...
    if (cp < 0x20 || cp == 0x7F) return true;              // C0 controls, DEL
    if (cp >= 0x80 && cp <= 0x9F) return true;             // C1 controls
    if (cp == 0x00AD) return true;                         // soft hyphen
    if (cp >= 0x0300 && cp <= 0x036F) return true;         // combining diacritics
    if (cp >= 0x0590 && cp <= 0x0EFF) return true;         // Hebrew .. Lao
    if (cp >= 0x1AB0 && cp <= 0x1AFF) return true;         // combining (ext)
    if (cp >= 0x1DC0 && cp <= 0x1DFF) return true;         // combining (supp)
    if (cp >= 0x200B && cp <= 0x200F) return true;         // ZWSP, ZWNJ, ZWJ, LRM, RLM
    if (cp >= 0x202A && cp <= 0x202E) return true;         // bidi embedding/override
    if (cp >= 0x2060 && cp <= 0x206F) return true;         // word joiner, invisible ops, isolates
    if (cp >= 0x20D0 && cp <= 0x20FF) return true;         // combining marks for symbols
    if (cp >= 0xD800 && cp <= 0xDFFF) return true;         // surrogates
    if (cp >= 0xE000 && cp <= 0xF8FF) return true;         // private use
    if (cp >= 0xFDD0 && cp <= 0xFDEF) return true;         // noncharacters
    if (cp >= 0xFE00 && cp <= 0xFE0F) return true;         // variation selectors
    if (cp >= 0xFE20 && cp <= 0xFE2F) return true;         // combining half marks
    if (cp == 0xFEFF) return true;                         // BOM / ZWNBSP
    if (cp >= 0xFFF9 && cp <= 0xFFFD) return true;         // annotations, U+FFFC, U+FFFD
    if ((cp & 0xFFFE) == 0xFFFE) return true;              // U+xFFFE, U+xFFFF
    return false;
}

bool isSpaceVariant(uint32_t cp) {
    return cp == 0x00A0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A) ||
           cp == 0x2028 || cp == 0x2029 || cp == 0x202F || cp == 0x205F ||
           cp == 0x3000;
}

uint32_t fallbackCodePoint(uint32_t cp) {
    if (cp >= 0xFF01 && cp <= 0xFF5E) return cp - 0xFEE0;  // fullwidth ASCII
    switch (cp) {
        case 0x2018: case 0x2019: case 0x2032: return '\'';
        case 0x201C: case 0x201D: case 0x2033: return '"';
        case 0x2010: case 0x2011: case 0x2012: case 0x2013:
        case 0x2014: case 0x2015: case 0x2212: return '-';
        default: return 0;
    }
}

namespace {
// Stands for a character the font filter removed inside toDrawable(). Control characters
// never reach the output, so the marker cannot be mistaken for text.
constexpr char kDropped = '\x01';

// Bracket pairs that a filtered title can leave empty: "(강남)" becomes "()" and goes.
struct BracketKind { const char* open; const char* close; };
constexpr BracketKind kBrackets[] = {
    {"(", ")"},
    {"\xEF\xBC\x88", "\xEF\xBC\x89"},   // （ ）
    {"[", "]"},
    {"\xE3\x80\x90", "\xE3\x80\x91"},   // 【 】
    {"\xE3\x80\x8C", "\xE3\x80\x8D"},   // 「 」
};

// A pair whose inside holds only spaces and markers, with at least one marker, becomes a
// single marker. Repeats until nothing changes, so an enclosing pair can be emptied too.
void collapseEmptiedBrackets(std::string& s) {
    bool changed = true;
    while (changed) {
        changed = false;
        for (const BracketKind& b : kBrackets) {
            const size_t ol = std::strlen(b.open);
            const size_t cl = std::strlen(b.close);
            size_t from = 0;
            while (!changed) {
                const size_t i = s.find(b.open, from);
                if (i == std::string::npos) break;
                const size_t j = s.find(b.close, i + ol);
                if (j == std::string::npos) break;
                bool blank = true;
                bool hadDropped = false;
                for (size_t k = i + ol; k < j && blank; ++k) {
                    if (s[k] == kDropped) hadDropped = true;
                    else if (s[k] != ' ') blank = false;
                }
                if (blank && hadDropped) {
                    s.replace(i, j + cl - i, 1, kDropped);
                    changed = true;
                } else {
                    from = i + ol;
                }
            }
        }
    }
}

// Removes the markers and restores the spacing: one space between words, none before a
// newline and none at the edges (the display path trims them).
void finishDropped(std::string& s) {
    std::string o;
    o.reserve(s.size());
    for (char c : s) {
        if (c == kDropped) continue;
        if (c == ' ') {
            if (o.empty() || o.back() == ' ' || o.back() == '\n') continue;
        } else if (c == '\n') {
            while (!o.empty() && o.back() == ' ') o.pop_back();
        }
        o.push_back(c);
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    s.swap(o);
}
} // namespace

std::string toDrawable(const std::string& s, const GlyphFn& hasGlyph,
                       bool singleLine, bool trimEnds) {
    std::string out;
    out.reserve(s.size());
    const size_t n = s.size();
    size_t i = 0;
    bool pendingSpace = false;  // whitespace seen since the last emitted character
    bool dropped = false;       // the font filter removed a character (display path only)
    // The display path leaves a marker for each removed character, so that a bracket pair
    // emptied by the filter can be told apart from a pair that was empty in the input.
    auto drop = [&]() {
        if (trimEnds) {
            out.push_back(kDropped);
            dropped = true;
        }
    };
    while (i < n) {
        uint32_t cp = next(s.c_str(), n, i);
        if (cp == 0x0A) {
            if (singleLine) {
                pendingSpace = true;
            } else {
                pendingSpace = false;
                out.push_back('\n');
            }
            continue;
        }
        if (cp == 0x20 || cp == 0x09 || cp == 0x0D || cp == 0x0B || cp == 0x0C ||
            isSpaceVariant(cp)) {
            // Whitespace before the first character only counts when edges are kept.
            if (out.empty() ? !trimEnds : out.back() != '\n') pendingSpace = true;
            continue;
        }
        if (isDroppable(cp)) { drop(); continue; }
        if (hasGlyph && !hasGlyph(cp)) {
            uint32_t fb = fallbackCodePoint(cp);
            if (fb == 0 || !hasGlyph(fb)) { drop(); continue; }
            cp = fb;
        }
        if (pendingSpace) {
            out.push_back(' ');
            pendingSpace = false;
        }
        out += encode(cp);
    }
    if (pendingSpace && !trimEnds) out.push_back(' ');
    if (dropped) {
        collapseEmptiedBrackets(out);
        finishDropped(out);
    }
    return out;
}

}} // namespace pt::utf8
