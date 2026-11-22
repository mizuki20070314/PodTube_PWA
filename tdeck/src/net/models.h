#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <new>
#include <string>
#include <vector>
#ifdef ARDUINO
#include <esp_heap_caps.h>
#endif

namespace pt { namespace net {

struct VideoItem {
    std::string id, title, channelName, channelId, views, published, duration, thumbnail;
    int durationSec = 0;
    bool isShort = false;
    bool isLive = false;
};

struct ChannelItem {
    std::string id, name, handle, avatar, subscribers, videoCount;
};

struct PlaylistItem {
    std::string id, title, channelName, thumbnail, videoCount;
};

enum class FeedItemType { Video, Channel, Playlist, Shorts, Text };

struct FeedItem {
    FeedItemType type = FeedItemType::Text;
    VideoItem video;
    ChannelItem channel;
    PlaylistItem playlist;
    std::vector<VideoItem> videos; // for Shorts
    std::string text;
};

struct FeedPage {
    std::vector<FeedItem> items;
    std::string continuation;
    std::string endpoint;
};

struct Chapter { int startSec = 0; std::string title; };

struct WatchInfo {
    std::string videoId, title, views, viewsShort, date, description, likeText, commentCount;
    bool hasLikeCount = false;
    int likeCount = 0;
    bool hasChannel = false;
    ChannelItem channel;
    std::vector<Chapter> chapters;
    FeedPage related;
    std::string commentsToken;
    struct SortToken { std::string title, token; };
    std::vector<SortToken> commentSortTokens;
    bool hasPlaylist = false;
    std::string queueTitle;
    int queueIndex = 0;
    std::vector<VideoItem> queue;
};

struct PlayInfo {
    std::string sid, title, author, channelId, thumbnail, storyboardSpec, client;
    double duration = 0;
    bool isLive = false;
    std::vector<int> heights;
    struct Caption { int index = 0; std::string languageCode, name; bool isAuto = false; };
    std::vector<Caption> captions;
    struct AudioTrack { std::string id, name; bool isDefault = false; };
    std::vector<AudioTrack> audioTracks;
    int maxHeight = 0;
    struct Size { int height = 0; int bytes = 0; };
    std::vector<Size> sizes;
    bool hls = false;
    bool progressive = false;
};

// Allocator for the caption cues and their text. On the device they live in PSRAM: a long
// track is thousands of cues, which would not fit in internal RAM next to the TLS state.
// Host builds use malloc.
template <class T>
struct CaptionAllocator {
    using value_type = T;
    CaptionAllocator() noexcept = default;
    template <class U> CaptionAllocator(const CaptionAllocator<U>&) noexcept {}
    T* allocate(size_t n) {
#ifdef ARDUINO
        void* p = heap_caps_malloc(n * sizeof(T), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
        void* p = std::malloc(n * sizeof(T));
#endif
        if (!p) throw std::bad_alloc();
        return static_cast<T*>(p);
    }
    void deallocate(T* p, size_t) noexcept {
#ifdef ARDUINO
        heap_caps_free(p);
#else
        std::free(p);
#endif
    }
    template <class U> bool operator==(const CaptionAllocator<U>&) const noexcept { return true; }
    template <class U> bool operator!=(const CaptionAllocator<U>&) const noexcept { return false; }
};

// One cue of a caption track: [start, end) in seconds of the video's timeline. Its text is
// CaptionList::text[textOff, textOff + textLen).
struct CaptionCue {
    float start = 0, end = 0;
    uint32_t textOff = 0, textLen = 0;
};

// The cues of one track (api.cgi/captions), sorted by start.
struct CaptionList {
    std::vector<CaptionCue, CaptionAllocator<CaptionCue>> cues;
    std::vector<char, CaptionAllocator<char>> text;
    std::string textOf(const CaptionCue& c) const {
        if (c.textLen == 0 || text.empty()) return std::string();
        return std::string(text.data() + c.textOff, c.textLen);
    }
};

struct Comment {
    std::string id, author, authorId, avatar, text, published, likes;
    bool isOwner = false;
    bool isPinned = false;
    int replyCount = 0;
};

struct CommentsPage {
    std::vector<Comment> comments;
    std::string continuation;
    std::string totalText;
    struct SortToken { std::string title, token; };
    std::vector<SortToken> sortTokens;
};

struct ChannelInfo {
    std::string id, name, handle, avatar, banner, subscribers, videoCount;
    bool verified = false;
    struct Tab { std::string title, params; bool selected = false; };
    std::vector<Tab> tabs;
    FeedPage firstPage;
};

struct PlaylistInfo {
    std::string id, title, owner, ownerId, thumbnail;
    std::vector<std::string> stats;
    FeedPage firstPage;
};

struct Suggestions { std::vector<std::string> suggestions; };

struct DeviceCode {
    std::string deviceCode, userCode, verificationUrl;
    int expiresIn = 0;
    int interval = 0;
};

struct Tokens {
    std::string accessToken, refreshToken, status;
    std::string message;   // the server's text when status is "error" (e.g. the token endpoint's description)
    int expiresIn = 0;
};

struct ApiError {
    std::string code, message;
    int status = 0;
};

}} // namespace pt::net