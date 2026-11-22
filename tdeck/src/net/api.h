#pragma once
#include <Arduino.h>
#include <string>
#include <vector>
#include <map>
#include <functional>
#include "net/models.h"
#include "net/parse.h"
#include "net/http.h"
#include "net/psram_alloc.h"

namespace net {

struct InitInfo {
    std::string version, visitor, hl, gl;
    long time = 0;
};

struct SearchFilters {
    int sort = 0, date = 0, kind = 0, dur = 0;
    bool live = false, hd = false, subtitles = false, fourK = false;
};

template <typename T>
struct Result {
    bool ok = false;
    T value{};
    pt::net::ApiError error;
};

class Api {
public:
    static void init();
    static void cancel(uint32_t id);
    static bool isCancelled(uint32_t id);

    static uint32_t init(std::function<void(Result<InitInfo>)> cb);

    static uint32_t home(const std::vector<std::string>& seenIds, bool fresh,
                         std::function<void(Result<pt::net::FeedPage>)> cb);

    static uint32_t continuation(const std::string& token, const std::string& endpoint,
                                 std::function<void(Result<pt::net::FeedPage>)> cb);

    static uint32_t search(const std::string& q, const SearchFilters& f,
                           std::function<void(Result<pt::net::FeedPage>)> cb);

    static uint32_t suggest(const std::string& q,
                            std::function<void(Result<pt::net::Suggestions>)> cb);

    static uint32_t watch(const std::string& v, const std::string& list,
                          std::function<void(Result<pt::net::WatchInfo>)> cb);

    static uint32_t play(const std::string& v,
                         std::function<void(Result<pt::net::PlayInfo>)> cb);
    static bool playBlocking(const std::string& v, pt::net::PlayInfo& out, pt::net::ApiError& err);

    // Cues of one caption track of the session `sid` (from play). index is PlayInfo.captions[].index;
    // a non-empty tlang asks YouTube for that track translated into the language.
    static uint32_t captions(const std::string& sid, int index, const std::string& tlang,
                             std::function<void(Result<pt::net::CaptionList>)> cb);

    static uint32_t channel(const std::string& id,
                            std::function<void(Result<pt::net::ChannelInfo>)> cb);

    static uint32_t channelTab(const std::string& id, const std::string& params,
                               std::function<void(Result<pt::net::FeedPage>)> cb);

    static uint32_t playlist(const std::string& id,
                             std::function<void(Result<pt::net::PlaylistInfo>)> cb);

    static uint32_t comments(const std::string& token,
                             std::function<void(Result<pt::net::CommentsPage>)> cb);

    static uint32_t reelSeq(const std::string& seed,
                            std::function<void(Result<std::vector<std::string>>)> cb);

    static uint32_t reelItem(const std::string& v,
                             std::function<void(Result<pt::net::VideoItem>)> cb);

    static uint32_t authDevice(std::function<void(Result<pt::net::DeviceCode>)> cb);
    static uint32_t authPoll(const std::string& deviceCode,
                             std::function<void(Result<pt::net::Tokens>)> cb);
    static uint32_t authRefresh(const std::string& refreshToken,
                                std::function<void(Result<pt::net::Tokens>)> cb);

    // acct/* 
    static uint32_t acctBrowse(const std::string& browseId,
                               std::function<void(Result<pt::net::FeedPage>)> cb);
    static uint32_t acctLike(const std::string& v, const std::string& status,
                             std::function<void(Result<bool>)> cb);
    static uint32_t acctSubscribe(const std::string& id, bool on,
                                  std::function<void(Result<bool>)> cb);
    static uint32_t acctSubscriptions(std::function<void(Result<std::vector<pt::net::ChannelItem>>)> cb);
    static uint32_t acctChannels(std::function<void(Result<std::vector<pt::net::ChannelItem>>)> cb);
    static uint32_t acctPlaylist(const std::string& id,
                                 std::function<void(Result<pt::net::PlaylistInfo>)> cb);
    static uint32_t acctEditPlaylist(const std::string& id, const std::string& v, bool add,
                                     std::function<void(Result<bool>)> cb);
    static uint32_t acctTrackStart(const std::string& v, const std::string& cpn, int position,
                                   std::function<void(Result<bool>)> cb);
    static uint32_t acctTrackEnd(const std::string& wt, const std::string& cpn, int from, int to,
                                 std::function<void(Result<bool>)> cb);
    static uint32_t acctProfile(std::function<void(Result<pt::net::ChannelItem>)> cb);
    static uint32_t acctWatchState(const std::string& v,
                                   std::function<void(Result<std::string>)> cb);
    static uint32_t acctSubscribed(const std::string& id,
                                   std::function<void(Result<bool>)> cb);

    // subs feed (latest videos of up to 40 channels)
    static uint32_t subsFeed(const std::vector<pt::net::ChannelItem>& channels,
                             std::function<void(Result<pt::net::FeedPage>)> cb);
    // server diagnostics
    struct DiagLine { std::string label; bool ok = false; int ms = 0; std::string detail; };
    struct DiagInfo { std::string version, visitor, hl, gl; std::vector<DiagLine> lines; };
    static uint32_t diag(std::function<void(Result<DiagInfo>)> cb);

    // debug
    static void debugCommand(const std::string& cmd);
};

// Global singleton-ish helper (namespace-level) for convenience? Provide instance pointer.
extern Api* g_api;

void debugCommand(const std::string& cmd);

} // namespace net