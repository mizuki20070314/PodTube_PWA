#include "player/hud.h"
#ifdef ARDUINO
#include "player/player.h"
#include "hal/display.h"
#include "core/colours.h"
#include "core/i18n.h"
#include "ui/footer.h"
#include "ui/theme.h"
#include <cstdio>
#include <algorithm>

namespace player { namespace hud {

using display::kVideoY;
using display::kVideoH;
using display::kBottomBandY;
using display::kBandH;

namespace {
constexpr uint32_t kAutoHideMs = 3000;
constexpr uint32_t kVolumeMs = 2000;
// Bottom band (rows 210..239, 30 rows). The 12 px font is a 14-row box, so the key hint takes
// rows 226..239, the progress bar 222..225 (4 rows) and the time text 210..223; the volume bar
// sits in the time row, to the right of the time.
constexpr int kBarX = 10, kBarY = 222, kBarW = 300, kBarH = 4;
// Volume: the exact value as text at kVolTextX in the time row, the bar to its right (x 196..276;
// the state mark is at x 280).
constexpr int kVolTextX = 130;
constexpr int kVolX = 196, kVolY = 214, kVolW = 80, kVolH = 4;
constexpr int kStateX = 280;      // the state icon (13 x 13) in the time row
constexpr int kHintY = 226;

bool visible_ = false;
uint32_t hideAt_ = 0;
uint32_t volumeUntil_ = 0;

// Signed difference, so the timers survive millis() wrapping.
inline bool before(uint32_t a, uint32_t b) { return (int32_t)(a - b) < 0; }

// LIVE badge for a stream without duration: 14 rows high, one row under the band top, so
// it fits the 30-row bottom band with room for the text and the volume bar below it.
constexpr int kBadgeH = 14;
void drawLiveBadge(lgfx::LGFX_Sprite& c, int x) {
    const lgfx::IFont* font = &fonts::lgfxJapanGothicP_12;
    c.setFont(font);
    const std::string label = ui::drawableText("ライブ", font);
    const int w = c.textWidth(label.c_str()) + 10;
    const int y = kBottomBandY + 1;
    c.fillRect(x, y, w, kBadgeH, theme::ACCENT);
    theme::drawText(c, label, x + 5, y + (kBadgeH - c.fontHeight()) / 2, theme::WHITE, font);
}

// The key hints of the bottom band: each key (TEXT) then its label (META), one row from x to x + w.
// The gaps are set for the device font (12 px): six items with the keys and labels of the bottom band
// need about 309 px at a 2 px gap between a key and its label and 6 px between items, which fits the
// 312 px row. Should a font measure wider, the gaps shrink to 2 px and the last items are left out.
// Widths come from the font (c.textWidth), not from the glyph cache, which is UI-thread only.
constexpr int kHintKeyGap = 2;
constexpr int kHintItemGap = 6;
constexpr int kHintMax = 8;
void drawHintRow(lgfx::LGFX_Sprite& c, int y, std::initializer_list<ui::KeyHint> items, int x, int w) {
    const lgfx::IFont* font = &fonts::lgfxJapanGothicP_12;
    c.setFont(font);
    const ui::KeyHint* it = items.begin();
    const int n = (int)items.size() < kHintMax ? (int)items.size() : kHintMax;
    int keyW[kHintMax], labelW[kHintMax];
    int sumW = 0;   // the keys and labels with their key gaps, without the gaps between items
    for (int i = 0; i < n; ++i) {
        keyW[i] = c.textWidth(it[i].key);
        labelW[i] = c.textWidth(it[i].label);
        sumW += keyW[i] + kHintKeyGap + labelW[i];
    }
    int count = n, gap = kHintItemGap;
    while (count > 1 && sumW + (count - 1) * gap > w) {
        if (gap > 2) {
            --gap;                                        // the items come closer first
        } else {
            --count;                                      // then the last item is left out
            sumW -= keyW[count] + kHintKeyGap + labelW[count];
        }
    }
    int px = x;
    for (int i = 0; i < count; ++i) {
        theme::drawText(c, it[i].key, px, y, colours::TEXT, font);
        px += keyW[i] + kHintKeyGap;
        theme::drawText(c, it[i].label, px, y, colours::META, font);
        px += labelW[i] + gap;
    }
}
}

void init(uint32_t nowMs) {
    visible_ = true;
    hideAt_ = nowMs + kAutoHideMs;
    volumeUntil_ = 0;
}

void show(uint32_t nowMs) {
    visible_ = true;
    hideAt_ = nowMs + kAutoHideMs;
}

bool visible(uint32_t nowMs) {
    if (visible_ && !before(nowMs, hideAt_)) visible_ = false;
    return visible_;
}

void showVolume(uint32_t nowMs) {
    volumeUntil_ = nowMs + kVolumeMs;
}

Bottom model(const Player& p, uint32_t nowMs) {
    Bottom m;
    m.visible = visible(nowMs);
    m.volShown = volumeUntil_ != 0 && before(nowMs, volumeUntil_);
    const float pos = p.positionSec();
    const float dur = p.durationSec();
    const float buf = p.bufferedSec();
    m.posSec = (int)pos;
    m.durSec = (int)dur;
    if (dur > 0) {
        m.posPx = std::min(kBarW, std::max(0, (int)(kBarW * (pos / dur))));
        m.bufPx = std::min(kBarW, std::max(0, (int)(kBarW * (buf / dur))));
    } else {
        m.posPx = 0;
        m.bufPx = 0;
    }
    m.state = (int)p.state();
    // The buffering spinner turns one step per 125 ms: the band is sent again only then.
    m.spin = (m.state == (int)PlayerState::Buffering) ? (int)((nowMs / 125) & 7) : -1;
    // The volume is the player's atomic (Player::volume(), set by the UI). It is never read
    // from NVS here: model() runs on the video task, which has a PSRAM stack and must not
    // touch flash (see the rule in player.h).
    m.volume = m.volShown ? p.volume() : -1;
    return m;
}

void drawTop(const Player& p, bool on) {
    auto& c = display::buffer();
    if (!on) {
        c.fillRect(0, 0, board::LCD_W, kVideoY, colours::BLACK);
        return;
    }
    c.fillRect(0, 0, board::LCD_W, kVideoY, colours::SURFACE);
    theme::drawText(c, p.title(), 4, 4, colours::TEXT, &fonts::lgfxJapanGothicP_12);
    theme::drawText(c, p.author(), 4, 18, colours::META, &fonts::lgfxJapanGothicP_12);
}

void drawBottom(const Player& p, const Bottom& m) {
    auto& c = display::buffer();
    if (!m.visible) {
        c.fillRect(0, kBottomBandY, board::LCD_W, kBandH, colours::BLACK);
        return;
    }
    c.fillRect(0, kBottomBandY, board::LCD_W, kBandH, colours::SURFACE);
    // A live stream has no duration: no progress bar, the elapsed time gets a LIVE badge.
    // While loading the duration is simply not known yet, so no badge then.
    const bool live = m.durSec <= 0 && (PlayerState)m.state != PlayerState::Loading;
    if (!live) {
        c.fillRect(kBarX, kBarY, kBarW, kBarH, colours::DIVIDER);
        if (m.durSec > 0) {
            c.fillRect(kBarX, kBarY, m.bufPx, kBarH, colours::BUFFER);
            c.fillRect(kBarX, kBarY, m.posPx, kBarH, colours::ACCENT);
        }
    }
    const lgfx::IFont* font = &fonts::lgfxJapanGothicP_12;
    char tbuf[32];
    const int pm = m.posSec / 60, ps = m.posSec % 60;
    if (live) {
        std::snprintf(tbuf, sizeof(tbuf), "%02d:%02d", pm, ps);
    } else {
        const int dm = m.durSec / 60, ds = m.durSec % 60;
        std::snprintf(tbuf, sizeof(tbuf), "%02d:%02d / %02d:%02d", pm, ps, dm, ds);
    }
    theme::drawText(c, tbuf, 10, kBottomBandY, colours::TEXT, font);
    if (live) {
        c.setFont(font);
        drawLiveBadge(c, 10 + c.textWidth(tbuf) + 6);
    }
    // The state as an icon (player/stateicon.h), in the time row, right of the volume bar.
    stateicon::draw(c, iconOf((PlayerState)m.state), kStateX, kBottomBandY, colours::TEXT, m.spin < 0 ? 0 : m.spin);
    if (m.volShown) {
        const int vol = std::min(100, std::max(0, m.volume));
        theme::drawText(c, std::string("音量 ") + std::to_string(vol) + "%", kVolTextX, kBottomBandY,
                        colours::TEXT, font);
        c.fillRect(kVolX, kVolY, kVolW, kVolH, colours::DIVIDER);
        c.fillRect(kVolX, kVolY, kVolW * vol / 100, kVolH, colours::SUCCESS);
    }
    // Six key hints, each key and its label, in one row over the whole width (x 4..316): see drawHintRow.
    drawHintRow(c, kHintY,
                {{"Enter", i18n::tr(i18n::K_LBL_PLAY)},
                 {"←→", i18n::tr(i18n::K_LBL_SEEK_10S)},
                 {"↑↓", i18n::tr(i18n::K_LBL_VOLUME)},
                 {"I", i18n::tr(i18n::K_LBL_INFO)},
                 {"Back", i18n::tr(i18n::K_LBL_BACK)},
                 {"M", i18n::tr(i18n::K_HUD_MORE)}},
                4, 312);
    (void)p;
}

void drawMessage(const char* text) {
    auto& c = display::buffer();
    c.fillRect(0, kVideoY, board::LCD_W, kVideoH, colours::BLACK);
    if (!text || !*text) return;
    const lgfx::IFont* font = &fonts::lgfxJapanGothicP_12;
    c.setFont(font);
    const std::string t = ui::drawableText(text, font);   // the glyphs the font can draw
    int w = c.textWidth(t.c_str());
    int x = (board::LCD_W - w) / 2;
    if (x < 4) x = 4;
    theme::drawText(c, t, x, kVideoY + kVideoH / 2 - 6, colours::TEXT, font);
}

}} // namespace player::hud
#endif // ARDUINO
