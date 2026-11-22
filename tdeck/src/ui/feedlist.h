#pragma once
#include <LovyanGFX.hpp>
#include <Arduino.h>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include "core/app.h"
#include "hal/input.h"
#include "net/models.h"
#include "net/thumbs.h"
#include "core/utf8.h"

namespace ui {

// Scrolling feed of mixed items: video, channel, playlist, text and the Shorts shelf.
//
// Rows are rowH (56) px high, except a Shorts shelf, which is kShortsRowH high and
// shows up to kShortsCards portrait cards. Thumbnails are requested by draw() for
// the visible rows only; failed ones are retried with backoff. A channel row shows the
// channel avatar as a disc (ui/avatar.h), letter disc until the image arrives.
//
// Shorts shelf (FeedItemType::Shorts): Left/Right move the selected card (shortsSel)
// while the shelf is focused. Enter calls cb.onShorts(item.videos, shortsSel), where
// `videos` is the item's whole list and the index refers to that list (cards are its
// first kShortsCards entries). Moving focus onto a shelf selects its first card.
class FeedList {
public:
    static constexpr int kShortsCards = 4;     // cards shown per shelf
    static constexpr int kShortsCardW = 70;    // portrait card thumbnail
    static constexpr int kShortsCardH = 100;
    static constexpr int kShortsRowH = 138;    // whole shelf: thumbnails, two title lines

    // Lifetime token shared with thumbnail callbacks. The thumbs worker posts
    // callbacks that capture `this`; a screen can be destroyed (or its feed
    // replaced) before a posted callback runs. Without the token the callback
    // writes into a destroyed FeedList -> wild write into freed memory.
    struct Life {
        bool alive = true;
        uint32_t generation = 0;  // bumped by clear(): invalidates old callbacks
    };
    std::shared_ptr<Life> life_ = std::make_shared<Life>();
    ~FeedList();
    // Cancel every outstanding thumbnail request and release the pinned pixels.
    void cancelPendingThumbs();

    struct Callbacks {
        std::function<void(const pt::net::VideoItem&)> onVideo;
        std::function<void(const pt::net::ChannelItem&)> onChannel;
        std::function<void(const pt::net::PlaylistItem&)> onPlaylist;
        // Enter on a Shorts shelf: the item's videos and the selected card's index.
        std::function<void(const std::vector<pt::net::VideoItem>&, int)> onShorts;
        std::function<void(const pt::net::VideoItem&)> onMenu;
    } cb;

    std::vector<pt::net::FeedItem> items;
    std::string continuation;
    std::string endpoint;
    int focusIndex = 0;
    int scrollOffset = 0;
    int visibleRows = 4;   // normal rows that fit in the last draw
    int rowH = 56;         // height of a normal row
    int shortsSel = 0;     // selected card of the focused Shorts shelf
    bool loading = false;
    bool error = false;
    std::string errorCode;
    std::string errorMsg;
    bool botcheck = false;
    std::function<void()> onLoadMore;

    // One thumbnail slot. `px` is cache-owned and pinned by this list while set.
    struct Thumb {
        uint16_t* px = nullptr;
        int w = 0, h = 0;
        uint32_t req = 0;          // live request id, 0 = none
        uint32_t retryAfter = 0;   // millis() before which a failed slot is not requested again
        uint8_t failures = 0;      // consecutive failures (drives the backoff)
        bool requested = false;
        std::string url;
    };
    std::vector<Thumb> thumbs;                    // one per item: the row's own thumbnail
    std::vector<std::vector<Thumb>> cardThumbs;   // Shorts shelves only: one per shown card

    void clear();
    void clearError();
    void setError(const pt::net::ApiError& e);
    void setPage(const pt::net::FeedPage& page, bool replace);
    void appendPage(const pt::net::FeedPage& page);
    // Request the thumbnail of a row (card < 0) or of one Shorts card. Nothing happens
    // while a request is pending, or while a failed slot is cooling down.
    void requestThumb(int idx, int card = -1);
    bool handleEvent(const InputEvent& ev);
    void draw(lgfx::LGFX_Sprite& c, int x, int y, int w, int h);
    void openSelected();

private:
    int viewH_ = 0;   // list height from the last draw
    int rowHeight(int idx) const;
    void ensureFocusVisible();
    void drawRow(lgfx::LGFX_Sprite& c, int idx, int x, int ry, int w, int rh);
    void drawChannelRow(lgfx::LGFX_Sprite& c, int idx, int x, int ry, int w, int rh, bool focused);
    void drawShortsRow(lgfx::LGFX_Sprite& c, int idx, int x, int ry, bool focused);
    Thumb* slotAt(int idx, int card);
    void releaseThumb(Thumb& t);
    void releaseThumbs();
};
} // namespace ui
