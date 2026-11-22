#pragma once
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>
#include "net/models.h"

namespace historymerge {

struct PlayEntry {
    pt::net::VideoItem video;
    long long t = 0;
};

class Session {
public:
    static constexpr int days = 30;
    static constexpr int limit = 40;
    static constexpr long long fresh_ms = 2LL * 3600 * 1000;

    Session(long long now = 0, const std::vector<PlayEntry>& entries = {});

    // Merge one account page. `last` = true when this is the last page.
    std::vector<pt::net::FeedItem> page(const std::vector<pt::net::FeedItem>& items, bool last);

    const std::map<std::string, bool>& inserted() const { return inserted_; }

    long long now() const { return now_; }

private:
    long long now_;
    std::vector<PlayEntry> entries_;
    std::map<std::string, int> byId_;   // id -> index into entries_
    long long cutoff_ = 0;
    std::vector<int> pending_;           // indices into entries_
    std::vector<std::string> ids_;
    std::set<std::string> listed_;
    int pages_ = 0;
    std::map<std::string, bool> inserted_;
};

// Estimate a time (ms) for every id in `ids` from the anchors present in
// `byId`. Returns false (out empty) when there is no anchor.
bool estimate(const std::vector<std::string>& ids,
              const std::map<std::string, PlayEntry>& byId,
              long long now,
              std::vector<double>& out);

// Videos of a feed item (video or shorts shelf).
std::vector<pt::net::VideoItem> videosOf(const pt::net::FeedItem& it);

// Short shelf: account's videos with this app's plays among them, cut to limit.
std::vector<pt::net::VideoItem> shelf(const std::vector<pt::net::VideoItem>& accountVideos,
                                      int limit,
                                      long long now = 0,
                                      const std::vector<PlayEntry>& entries = {});

} // namespace historymerge