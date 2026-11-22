#include "core/historymerge.h"

#include <algorithm>
#include <cmath>
#include <set>
#include <utility>

namespace historymerge {

namespace {
std::vector<pt::net::VideoItem> videosOfItem(const pt::net::FeedItem& it) {
    if (it.type == pt::net::FeedItemType::Video) return { it.video };
    if (it.type == pt::net::FeedItemType::Shorts) return it.videos;
    return {};
}
} // namespace

std::vector<pt::net::VideoItem> videosOf(const pt::net::FeedItem& it) {
    return videosOfItem(it);
}

bool estimate(const std::vector<std::string>& ids,
              const std::map<std::string, PlayEntry>& byId,
              long long now,
              std::vector<double>& out) {
    out.clear();
    int n = (int)ids.size();
    if (n == 0) return false;

    struct Anchor { int i; long long t; };
    std::vector<Anchor> anchors;
    for (int idx = 0; idx < n; ++idx) {
        auto it = byId.find(ids[idx]);
        if (it != byId.end()) {
            anchors.push_back({ idx + 1, it->second.t });
        }
    }
    if (anchors.empty()) return false;

    // monotonic non-decreasing t backwards
    for (int i = (int)anchors.size() - 2; i >= 0; --i) {
        if (anchors[i].t < anchors[i + 1].t) anchors[i].t = anchors[i + 1].t;
    }
    for (auto& a : anchors) {
        if (a.t > now) a.t = now;
    }

    struct Ctrl { int i; long long t; };
    std::vector<Ctrl> ctrl;
    ctrl.push_back({ 0, now });
    for (auto& a : anchors) ctrl.push_back({ a.i, a.t });

    const Ctrl& last = ctrl.back();
    double pace = (double)(now - last.t) / (double)last.i;
    if (pace < 60000.0) pace = 60000.0;

    out.assign(n, 0.0);
    int c = 0; // 0-based index into ctrl (ctrl[0] first)
    // We'll work with 0-based c where ctrl[c] is current lower control point.
    // Lua uses c starting 1 (1-based). Convert: c0 = c1-1, start c0=0.
    for (int i = 1; i <= n; ++i) {
        while (c + 1 < (int)ctrl.size() && ctrl[c + 1].i <= i) ++c;
        const Ctrl& lo = ctrl[c];
        if (c + 1 < (int)ctrl.size()) {
            const Ctrl& hi = ctrl[c + 1];
            out[i - 1] = (double)lo.t + (double)(hi.t - lo.t) *
                             (double)(i - lo.i) / (double)(hi.i - lo.i);
        } else {
            out[i - 1] = (double)lo.t - pace * (double)(i - lo.i);
        }
    }
    return true;
}

Session::Session(long long now, const std::vector<PlayEntry>& entries)
    : now_(now), entries_(entries) {
    cutoff_ = now_ - (long long)days * 86400000LL;

    // byId: first occurrence wins
    for (size_t idx = 0; idx < entries_.size(); ++idx) {
        const auto& e = entries_[idx];
        if (e.t > 0 && byId_.find(e.video.id) == byId_.end()) {
            byId_[e.video.id] = (int)idx;
        }
    }

    // pending
    for (size_t idx = 0; idx < entries_.size(); ++idx) {
        const auto& e = entries_[idx];
        if (e.t < cutoff_) continue;
        auto it = byId_.find(e.video.id);
        if (it == byId_.end() || it->second != (int)idx) continue;
        pending_.push_back((int)idx);
    }
}

std::vector<pt::net::FeedItem> Session::page(const std::vector<pt::net::FeedItem>& items, bool last) {
    bool first = (pages_ == 0);
    ++pages_;

    // starts: -1 or 1-based position in ids_ before adding this item's videos
    std::vector<int> starts(items.size(), -1);
    for (size_t j = 0; j < items.size(); ++j) {
        auto vs = videosOfItem(items[j]);
        if (!vs.empty()) {
            starts[j] = (int)ids_.size() + 1;
        }
        for (auto& v : vs) {
            ids_.push_back(v.id);
            listed_.insert(v.id);
        }
    }

    // remove listed from pending
    std::vector<int> still;
    for (int ei : pending_) {
        if (listed_.count(entries_[ei].video.id) == 0) still.push_back(ei);
    }
    pending_ = still;

    if (pending_.empty()) {
        return items;
    }

    // build byId map for estimate
    std::map<std::string, PlayEntry> byIdMap;
    for (auto& kv : byId_) {
        byIdMap[kv.first] = entries_[kv.second];
    }
    std::vector<double> est;
    bool hasEst = estimate(ids_, byIdMap, now_, est);

    std::vector<std::vector<int>> before(items.size());
    std::vector<int> keep;
    for (int ei : pending_) {
        const auto& e = entries_[ei];
        int k = -1;
        if (hasEst) {
            for (size_t j = 0; j < items.size(); ++j) {
                if (starts[j] >= 0 && est[(size_t)starts[j] - 1] < (double)e.t) {
                    k = (int)j;
                    break;
                }
            }
            int m = k;
            while (m > 0 && starts[(size_t)m - 1] < 0) --m;
            if (k > 0 && m > 0) k = m;
        } else if (first && e.t >= now_ - fresh_ms && !items.empty()) {
            k = 0;
        }
        if (k >= 0) {
            before[(size_t)k].push_back(ei);
        } else {
            keep.push_back(ei);
        }
    }

    std::vector<int> tail;
    if (last) {
        tail = keep;
        keep.clear();
    }
    pending_ = keep;

    std::vector<pt::net::FeedItem> out;
    for (size_t j = 0; j < items.size(); ++j) {
        for (int ei : before[j]) {
            pt::net::FeedItem fi;
            fi.type = pt::net::FeedItemType::Video;
            fi.video = entries_[ei].video;
            out.push_back(fi);
            inserted_[entries_[ei].video.id] = true;
        }
        out.push_back(items[j]);
    }
    for (int ei : tail) {
        pt::net::FeedItem fi;
        fi.type = pt::net::FeedItemType::Video;
        fi.video = entries_[ei].video;
        out.push_back(fi);
        inserted_[entries_[ei].video.id] = true;
    }
    return out;
}

std::vector<pt::net::VideoItem> shelf(const std::vector<pt::net::VideoItem>& accountVideos,
                                      int limit,
                                      long long now,
                                      const std::vector<PlayEntry>& entries) {
    std::vector<pt::net::FeedItem> items;
    for (auto& v : accountVideos) {
        pt::net::FeedItem fi;
        fi.type = pt::net::FeedItemType::Video;
        fi.video = v;
        items.push_back(fi);
    }
    Session s(now, entries);
    auto out = s.page(items, false);
    std::vector<pt::net::VideoItem> vids;
    for (size_t i = 0; i < out.size() && (int)i < limit; ++i) {
        if (out[i].type == pt::net::FeedItemType::Video) vids.push_back(out[i].video);
    }
    if ((int)vids.size() > limit) vids.resize(limit);
    return vids;
}

} // namespace historymerge