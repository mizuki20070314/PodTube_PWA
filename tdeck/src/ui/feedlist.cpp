#include "ui/feedlist.h"
#include "ui/theme.h"
#include "ui/avatar.h"
#include "core/utf8.h"
#include "core/i18n.h"
#include "core/app.h"
#include "net/thumbs.h"
#include <Arduino.h>
#include <algorithm>
#include <cstdio>

namespace {

constexpr int kThumbW = 80;     // normal row thumbnail
constexpr int kThumbH = 45;
constexpr int kBadgeH = 14;     // duration / LIVE badge box
constexpr int kCardGap = 6;     // gap between Shorts cards
constexpr int kAvatarD = 40;    // channel row avatar: a disc of kAvatarD x kAvatarD px

std::string thumbUrl(const pt::net::FeedItem& it) {
    if (it.type == pt::net::FeedItemType::Video) {
        if (!it.video.thumbnail.empty()) return it.video.thumbnail;
        if (!it.video.id.empty()) return std::string("https://i.ytimg.com/vi/") + it.video.id + "/mqdefault.jpg";
    }
    if (it.type == pt::net::FeedItemType::Channel) return it.channel.avatar;
    if (it.type == pt::net::FeedItemType::Playlist) return it.playlist.thumbnail;
    return "";
}

std::string cardThumbUrl(const pt::net::VideoItem& v) {
    if (!v.thumbnail.empty()) return v.thumbnail;
    if (!v.id.empty()) return std::string("https://i.ytimg.com/vi/") + v.id + "/mqdefault.jpg";
    return "";
}

// Delay after the n-th consecutive failure of one thumbnail: 5, 10, 20, 40, then 60 s.
uint32_t backoffMs(uint8_t failures) {
    uint32_t shift = failures > 1 ? (uint32_t)(failures - 1) : 0u;
    if (shift > 4) shift = 4;
    const uint32_t ms = 5000u << shift;
    return ms > 60000u ? 60000u : ms;
}

// Duration badge text: the API string, else m:ss or h:mm:ss from durationSec.
std::string durationLabel(const pt::net::VideoItem& v) {
    if (!v.duration.empty()) return v.duration;
    if (v.durationSec <= 0) return "";
    const int s = v.durationSec;
    char buf[16];
    if (s >= 3600) snprintf(buf, sizeof(buf), "%d:%02d:%02d", s / 3600, (s / 60) % 60, s % 60);
    else snprintf(buf, sizeof(buf), "%d:%02d", s / 60, s % 60);
    return buf;
}

// Title of a feed item, filtered for `font`. A video whose title is empty after
// filtering shows its channel name instead.
std::string titleText(const pt::net::FeedItem& it, const lgfx::IFont* font) {
    std::string t;
    switch (it.type) {
        case pt::net::FeedItemType::Video:
            t = ui::drawableText(it.video.title, font);
            if (t.empty()) t = ui::drawableText(it.video.channelName, font);
            break;
        case pt::net::FeedItemType::Channel:
            t = ui::drawableText(it.channel.name, font);
            break;
        case pt::net::FeedItemType::Playlist:
            t = ui::drawableText(it.playlist.title, font);
            break;
        default:
            break;
    }
    if (t.empty()) t = ui::drawableText(it.text, font);
    return t;
}

// Meta line of a feed item (one line; the caller ellipsises it).
std::string metaText(const pt::net::FeedItem& it, const lgfx::IFont* font) {
    std::string m;
    switch (it.type) {
        case pt::net::FeedItemType::Video:
            m = it.video.channelName;
            if (!it.video.views.empty()) m += " · " + it.video.views;
            if (!it.video.published.empty()) m += " · " + it.video.published;
            if (it.video.isShort) m = "[Shorts] " + m;
            break;
        case pt::net::FeedItemType::Channel:
            m = it.channel.subscribers;
            break;
        case pt::net::FeedItemType::Playlist:
            m = it.playlist.videoCount;
            if (!it.playlist.channelName.empty()) m = it.playlist.channelName + " · " + m;
            break;
        default:
            break;
    }
    return ui::drawableText(m, font);
}

// Box width of a badge for `text` (3 px padding each side). Sets the 12 px font.
int badgeWidth(lgfx::LGFX_Sprite& c, const std::string& text) {
    theme::metaFont(c);
    return c.textWidth(ui::drawableText(text, &fonts::lgfxJapanGothicP_12).c_str()) + 6;
}

// Filled box with 12 px text; (x, y) is the top-left corner.
void drawBadge(lgfx::LGFX_Sprite& c, int x, int y, const std::string& text, uint16_t bg, uint16_t fg) {
    const int bw = badgeWidth(c, text);
    c.fillRect(x, y, bw, kBadgeH, bg);
    theme::drawText(c, text, x + 3, y + 1, fg, &fonts::lgfxJapanGothicP_12);
}

} // namespace

namespace ui {

FeedList::~FeedList() {
    // The thumbs worker keeps std::function callbacks that capture `this`.
    // Mark the shared token dead first: a callback already queued in App::post()
    // then does nothing instead of writing into this destroyed object.
    if (life_) life_->alive = false;
    releaseThumbs();
}

void FeedList::releaseThumb(Thumb& t) {
    if (t.req) { net::thumbs::cancel(t.req); t.req = 0; }
    t.requested = false;
    if (t.px) { net::thumbs::unpin(t.px); t.px = nullptr; }
    t.w = 0;
    t.h = 0;
    t.retryAfter = 0;
    t.failures = 0;
}

void FeedList::releaseThumbs() {
    for (auto& t : thumbs) releaseThumb(t);
    for (auto& cards : cardThumbs) {
        for (auto& t : cards) releaseThumb(t);
    }
}

void FeedList::cancelPendingThumbs() { releaseThumbs(); }

void FeedList::clear() {
    // Invalidate callbacks from the previous page (row indices no longer map to
    // the same items) and cancel their outstanding requests.
    if (life_) ++life_->generation;
    releaseThumbs();
    items.clear();
    thumbs.clear();
    cardThumbs.clear();
    continuation.clear();
    focusIndex = 0;
    scrollOffset = 0;
    shortsSel = 0;
    error = false;
    errorCode.clear();
    errorMsg.clear();
    botcheck = false;
    loading = false;
}

void FeedList::clearError() {
    error = false;
    errorCode.clear();
    errorMsg.clear();
    botcheck = false;
}

void FeedList::setError(const pt::net::ApiError& e) {
    error = true;
    errorCode = e.code;
    errorMsg = e.message;
    botcheck = (e.code == "botcheck");
    loading = false;
}

void FeedList::appendPage(const pt::net::FeedPage& page) {
    for (auto& it : page.items) items.push_back(it);
    thumbs.resize(items.size());
    cardThumbs.resize(items.size());
    continuation = page.continuation;
    if (!page.endpoint.empty()) endpoint = page.endpoint;
    // Do NOT eagerly fetch every item in a 60+ item feed here. draw() requests
    // exactly the visible rows; queuing all of them at once buried the first
    // rows behind off-screen work (and the queue used to be LIFO).
    error = false;
}

void FeedList::setPage(const pt::net::FeedPage& page, bool replace) {
    if (replace) clear();
    appendPage(page);
}

FeedList::Thumb* FeedList::slotAt(int idx, int card) {
    if (idx < 0 || idx >= (int)thumbs.size()) return nullptr;
    if (card < 0) return &thumbs[idx];
    if (idx >= (int)cardThumbs.size()) return nullptr;
    auto& cards = cardThumbs[idx];
    if (card >= (int)cards.size()) return nullptr;
    return &cards[card];
}

void FeedList::requestThumb(int idx, int card) {
    if (idx < 0 || idx >= (int)items.size()) return;
    if (thumbs.size() != items.size()) thumbs.resize(items.size());
    if (cardThumbs.size() != items.size()) cardThumbs.resize(items.size());
    const pt::net::FeedItem& it = items[idx];
    std::string url;
    int w = kThumbW, h = kThumbH;
    bool cover = false;
    if (card < 0) {
        url = thumbUrl(it);
        if (it.type == pt::net::FeedItemType::Channel) {
            w = kAvatarD;   // the avatar is a square disc: request it as one
            h = kAvatarD;
            cover = true;
        }
    } else {
        if (it.type != pt::net::FeedItemType::Shorts) return;
        const int n = std::min<int>(kShortsCards, (int)it.videos.size());
        if (card >= n) return;
        auto& cards = cardThumbs[idx];
        if ((int)cards.size() < n) cards.resize(n);
        url = cardThumbUrl(it.videos[card]);
        w = kShortsCardW;
        h = kShortsCardH;
        cover = true;   // portrait card: centre-crop the source instead of stretching it
    }
    if (url.empty()) return;
    Thumb* slot = slotAt(idx, card);
    if (!slot || slot->px) return;
    // A live request will deliver: nothing to do. Otherwise (never asked, cancelled
    // by someone else, or failed and past its cooldown) ask again.
    if (slot->requested && net::thumbs::isPending(slot->req)) return;
    if (millis() < slot->retryAfter) return;
    slot->requested = true;
    slot->url = url;
    auto life = life_;
    const uint32_t gen = life ? life->generation : 0u;
    slot->req = net::thumbs::request(url, w, h,
        [this, idx, card, life, gen](uint32_t id, uint16_t* px, int pw, int ph) {
            // Runs from App::post(), possibly after this list is gone or was cleared.
            // Check the shared token first; never touch a member of a destroyed list.
            if (!life || !life->alive || life->generation != gen) return;
            Thumb* t = slotAt(idx, card);
            if (!t || t->req != id) return;   // cancelled or superseded
            t->req = 0;
            t->requested = false;
            if (px) {
                t->failures = 0;
                t->retryAfter = 0;
                if (px != t->px) {
                    if (t->px) net::thumbs::unpin(t->px);
                    net::thumbs::pin(px);
                    t->px = px;
                }
                t->w = pw;
                t->h = ph;
            } else {
                if (t->failures < 255) t->failures++;
                t->retryAfter = (uint32_t)millis() + backoffMs(t->failures);
            }
            if (g_app) g_app->markDirty();
        }, cover);
}

int FeedList::rowHeight(int idx) const {
    if (idx >= 0 && idx < (int)items.size() && items[idx].type == pt::net::FeedItemType::Shorts) {
        return kShortsRowH;
    }
    return rowH;
}

void FeedList::ensureFocusVisible() {
    const int n = (int)items.size();
    if (n == 0) { scrollOffset = 0; return; }
    if (focusIndex < 0) focusIndex = 0;
    if (focusIndex >= n) focusIndex = n - 1;
    if (scrollOffset < 0) scrollOffset = 0;
    if (scrollOffset > focusIndex) scrollOffset = focusIndex;
    const int view = viewH_ > 0 ? viewH_ : rowH * 4;
    // Scroll down until the rows from scrollOffset to the focused one fit the view.
    while (scrollOffset < focusIndex) {
        int span = 0;
        for (int i = scrollOffset; i <= focusIndex; ++i) span += rowHeight(i);
        if (span <= view) break;
        ++scrollOffset;
    }
}

bool FeedList::handleEvent(const InputEvent& ev) {
    if (items.empty()) {
        if (ev.type == InputEvent::Key && (ev.key == InputEvent::K_CLICK || ev.key == InputEvent::K_ENTER)) {
            if (error && onLoadMore) { onLoadMore(); return true; }
        }
        return false;
    }
    // Focus landed on a Shorts shelf: start at its first card.
    auto focusMoved = [this]() {
        if (focusIndex >= 0 && focusIndex < (int)items.size() &&
            items[focusIndex].type == pt::net::FeedItemType::Shorts) {
            shortsSel = 0;
        }
    };
    if (ev.type == InputEvent::Key) {
        if (ev.key == InputEvent::K_DOWN) {
            if (focusIndex + 1 < (int)items.size()) { ++focusIndex; focusMoved(); }
            ensureFocusVisible();
            if (focusIndex >= (int)items.size() - 2 && !continuation.empty() && onLoadMore) onLoadMore();
            return true;
        }
        if (ev.key == InputEvent::K_UP) {
            if (focusIndex > 0) { --focusIndex; focusMoved(); }
            ensureFocusVisible();
            return true;
        }
        if (ev.key == InputEvent::K_LEFT || ev.key == InputEvent::K_RIGHT) {
            // Only a focused Shorts shelf uses Left/Right; at its ends the key is
            // left to the screen.
            if (focusIndex >= 0 && focusIndex < (int)items.size() &&
                items[focusIndex].type == pt::net::FeedItemType::Shorts) {
                const int n = std::min<int>(kShortsCards, (int)items[focusIndex].videos.size());
                const int next = shortsSel + (ev.key == InputEvent::K_RIGHT ? 1 : -1);
                if (next >= 0 && next < n) {
                    shortsSel = next;
                    return true;
                }
            }
            return false;
        }
        if (ev.key == InputEvent::K_CLICK || ev.key == InputEvent::K_ENTER) {
            // long-press equivalent: Sym+Enter opens video menu
            if (ev.sym && focusIndex >= 0 && focusIndex < (int)items.size() && items[focusIndex].type == pt::net::FeedItemType::Video) {
                if (cb.onMenu) cb.onMenu(items[focusIndex].video);
                return true;
            }
            openSelected();
            return true;
        }
    }
    if (ev.type == InputEvent::Char) {
        if ((ev.ch == 'm' || ev.ch == 'M') && focusIndex >= 0 && focusIndex < (int)items.size() && items[focusIndex].type == pt::net::FeedItemType::Video) {
            if (cb.onMenu) cb.onMenu(items[focusIndex].video);
            return true;
        }
    }
    return false;
}

void FeedList::openSelected() {
    if (focusIndex < 0 || focusIndex >= (int)items.size()) return;
    auto& it = items[focusIndex];
    switch (it.type) {
        case pt::net::FeedItemType::Video:
            if (cb.onVideo) cb.onVideo(it.video);
            break;
        case pt::net::FeedItemType::Channel:
            if (cb.onChannel) cb.onChannel(it.channel);
            break;
        case pt::net::FeedItemType::Playlist:
            if (cb.onPlaylist) cb.onPlaylist(it.playlist);
            break;
        case pt::net::FeedItemType::Shorts: {
            const int n = std::min<int>(kShortsCards, (int)it.videos.size());
            if (n > 0 && cb.onShorts) cb.onShorts(it.videos, std::min(std::max(shortsSel, 0), n - 1));
            break;
        }
        default:
            break;
    }
}

void FeedList::drawRow(lgfx::LGFX_Sprite& c, int idx, int x, int ry, int w, int rh) {
    const pt::net::FeedItem& it = items[idx];
    const bool focused = (idx == focusIndex);
    if (focused) {
        // Dark navy row plus a 2 px red bar on the left, so the focus is obvious.
        c.fillRect(x + 2, ry + 2, w - 4, rh - 4, theme::FOCUS);
        c.fillRect(x + 2, ry + 2, 2, rh - 4, theme::ACCENT);
    }
    if (it.type == pt::net::FeedItemType::Shorts) {
        drawShortsRow(c, idx, x, ry, focused);
        return;
    }
    if (it.type == pt::net::FeedItemType::Channel) {
        drawChannelRow(c, idx, x, ry, w, rh, focused);
        return;
    }

    // Thumb pixels are native LE rgb565 (JPEGDEC RGB565_LITTLE_ENDIAN,
    // box-scaled verbatim). lgfx::rgb565_t* is the correct source type:
    // LGFX converts per destination (sprite: no swap, panel: byteswap to
    // swap565 wire), so the same type is right for both destinations.
    const int tx = x + 8;
    const int ty = ry + (rh - kThumbH) / 2;
    Thumb& t = thumbs[idx];
    if (t.px) {
        c.pushImage(tx, ty, t.w, t.h, (const lgfx::rgb565_t*)t.px);
    } else {
        c.fillRect(tx, ty, kThumbW, kThumbH, theme::DIVIDER);
        requestThumb(idx);
    }
    if (it.type == pt::net::FeedItemType::Video) {
        const pt::net::VideoItem& v = it.video;
        if (v.isLive) {
            drawBadge(c, tx + 3, ty + kThumbH - kBadgeH - 3, std::string(i18n::tr(i18n::K_LIVE)),
                      theme::ACCENT, theme::WHITE);
        } else {
            const std::string d = durationLabel(v);
            if (!d.empty()) {
                const int bw = badgeWidth(c, d);
                drawBadge(c, tx + kThumbW - bw - 3, ty + kThumbH - kBadgeH - 3, d, theme::BLACK, theme::WHITE);
            }
        }
    }

    // Title: up to two lines, ellipsised. Meta: one line, ellipsised.
    const int textX = tx + kThumbW + 8;
    const int textW = w - (textX - x) - 6;
    const auto titleWidth = [&c](const char* s, size_t len) -> int {
        return theme::charWidth(c, &fonts::lgfxJapanGothicP_16, s, len);
    };
    const auto lines = pt::utf8::wrap(titleText(it, &fonts::lgfxJapanGothicP_16), textW, 2, titleWidth);
    int ly = ry + 6;
    for (const auto& ln : lines) {
        theme::drawText(c, ln, textX, ly, theme::TEXT, &fonts::lgfxJapanGothicP_16);
        ly += 16;
    }
    const std::string meta = theme::fitText(c, &fonts::lgfxJapanGothicP_12,
                                            metaText(it, &fonts::lgfxJapanGothicP_12), textW);
    theme::drawText(c, meta, textX, ry + rh - 16, theme::META, &fonts::lgfxJapanGothicP_12);
}

void FeedList::drawChannelRow(lgfx::LGFX_Sprite& c, int idx, int x, int ry, int w, int rh, bool focused) {
    const pt::net::FeedItem& it = items[idx];
    // The avatar comes from the thumbs cache (requested at kAvatarD); until it arrives,
    // or when it cannot be fetched, the channel's initial is drawn on a disc.
    const int ax = x + 8;
    const int ay = ry + (rh - kAvatarD) / 2;
    Thumb& t = thumbs[idx];
    ui::drawAvatar(c, ax, ay, kAvatarD, t.px, t.w, t.h, it.channel.name,
                   focused ? theme::FOCUS : theme::BG);
    if (!t.px) requestThumb(idx);

    // Name: up to two lines, ellipsised. Subscriber count: one line.
    const int textX = ax + kAvatarD + 10;
    const int textW = w - (textX - x) - 6;
    const auto titleWidth = [&c](const char* s, size_t len) -> int {
        return theme::charWidth(c, &fonts::lgfxJapanGothicP_16, s, len);
    };
    const auto lines = pt::utf8::wrap(titleText(it, &fonts::lgfxJapanGothicP_16), textW, 2, titleWidth);
    int ly = ry + 6;
    for (const auto& ln : lines) {
        theme::drawText(c, ln, textX, ly, theme::TEXT, &fonts::lgfxJapanGothicP_16);
        ly += 16;
    }
    const std::string meta = theme::fitText(c, &fonts::lgfxJapanGothicP_12,
                                            metaText(it, &fonts::lgfxJapanGothicP_12), textW);
    theme::drawText(c, meta, textX, ry + rh - 16, theme::META, &fonts::lgfxJapanGothicP_12);
}

void FeedList::drawShortsRow(lgfx::LGFX_Sprite& c, int idx, int x, int ry, bool focused) {
    const auto& vs = items[idx].videos;
    const int n = std::min<int>(kShortsCards, (int)vs.size());
    if (n <= 0) return;
    if ((int)cardThumbs[idx].size() < n) cardThumbs[idx].resize(n);
    const int x0 = x + 8;   // left-aligned like the row thumbnails, kCardGap between cards
    const int sel = std::min(std::max(shortsSel, 0), n - 1);
    const auto titleWidth = [&c](const char* s, size_t len) -> int {
        return theme::charWidth(c, &fonts::lgfxJapanGothicP_12, s, len);
    };
    for (int k = 0; k < n; ++k) {
        const int cx = x0 + k * (kShortsCardW + kCardGap);
        const int ty = ry + 4;
        Thumb& t = cardThumbs[idx][k];
        if (t.px) {
            c.pushImage(cx, ty, t.w, t.h, (const lgfx::rgb565_t*)t.px);
        } else {
            c.fillRect(cx, ty, kShortsCardW, kShortsCardH, theme::DIVIDER);
            requestThumb(idx, k);
        }
        if (focused && k == sel) {
            // two-pixel frame around the selected card
            c.drawRect(cx - 2, ty - 2, kShortsCardW + 4, kShortsCardH + 4, theme::ACCENT);
            c.drawRect(cx - 1, ty - 1, kShortsCardW + 2, kShortsCardH + 2, theme::ACCENT);
        }
        std::string title = ui::drawableText(vs[k].title, &fonts::lgfxJapanGothicP_12);
        if (title.empty()) title = ui::drawableText(vs[k].channelName, &fonts::lgfxJapanGothicP_12);
        const auto lines = pt::utf8::wrap(title, kShortsCardW, 2, titleWidth);
        int ly = ty + kShortsCardH + 3;
        for (const auto& ln : lines) {
            theme::drawText(c, ln, cx, ly, theme::TEXT, &fonts::lgfxJapanGothicP_12);
            ly += 13;
        }
    }
}

void FeedList::draw(lgfx::LGFX_Sprite& c, int x, int y, int w, int h) {
    c.fillRect(x, y, w, h, theme::BG);
    viewH_ = h;
    if (error) {
        // Always show the machine-readable code plus the human message so an
        // "offline"/"timeout" from the API layer is distinguishable.
        std::string detail;
        if (!errorCode.empty()) detail = errorCode;
        if (!errorMsg.empty() && errorMsg != errorCode) {
            if (!detail.empty()) detail += ": ";
            detail += errorMsg;
        }
        if (detail.empty()) detail = i18n::tr(i18n::K_ERROR_GENERIC);
        const auto wfn = [&c](const char* s, size_t len) -> int {
            return theme::charWidth(c, &fonts::lgfxJapanGothicP_12, s, len);
        };
        const auto lines = pt::utf8::wrap(ui::drawableText(detail, &fonts::lgfxJapanGothicP_12), w - 16, 3, wfn);
        int ly = y + 12;
        for (const auto& l : lines) {
            theme::drawText(c, l, x + 8, ly, theme::TEXT, &fonts::lgfxJapanGothicP_12);
            ly += 14;
        }
        theme::drawText(c, std::string("R ") + i18n::tr(i18n::K_RETRY),
                        x + 8, ly + 6, theme::META, &fonts::lgfxJapanGothicP_12);
        if (botcheck) {
            theme::drawText(c, i18n::tr(i18n::K_ERROR_BOTCHECK), x + 8, ly + 24,
                            theme::META, &fonts::lgfxJapanGothicP_12);
        }
        return;
    }
    if (items.empty()) {
        theme::drawText(c, loading ? i18n::tr(i18n::K_LOADING) : i18n::tr(i18n::K_EMPTY),
                        x + 8, y + 20, theme::META, &fonts::lgfxJapanGothicP_12);
        return;
    }
    if (thumbs.size() != items.size()) thumbs.resize(items.size());
    if (cardThumbs.size() != items.size()) cardThumbs.resize(items.size());
    visibleRows = std::max(1, h / rowH);
    ensureFocusVisible();
    c.setClipRect(x, y, w, h);   // a shelf or a long title must not paint over the next screen area
    int ry = y;
    for (int idx = scrollOffset; idx < (int)items.size() && ry < y + h; ++idx) {
        const int rh = rowHeight(idx);
        drawRow(c, idx, x, ry, w, rh);
        ry += rh;
    }
    c.clearClipRect();
    // loading more indicator
    if (!continuation.empty()) {
        theme::drawText(c, "...", x + 8, y + h - 14, theme::META, &fonts::lgfxJapanGothicP_12);
    }
}

} // namespace ui
