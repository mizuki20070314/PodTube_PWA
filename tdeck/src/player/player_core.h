#pragma once
// Portable (no Arduino) building blocks of the video/audio pipeline. Host-tested by
// test/native/player_core_test.cpp.
#include <cstdint>
#include <cstddef>
#include <deque>
#include <string>
#include <vector>
#include "net/models.h"

namespace pt { namespace playercore {

// Fixed-size ring of int16 samples.
class AudioRing {
public:
    AudioRing(size_t cap = 0);
    void resize(size_t cap);
    size_t capacity() const { return cap_; }
    size_t size() const { return count_; }
    bool push(const int16_t* s, size_t n); // false if insufficient space (no drop)
    size_t pop(int16_t* dst, size_t n);
    void clear();
private:
    std::vector<int16_t> buf_;
    size_t cap_ = 0, head_ = 0, tail_ = 0, count_ = 0;
};

// Ring of compressed JPEG frames living in caller-owned memory (PSRAM in the player).
//
// One producer (the net task) appends frames with reserve() -> write -> commit();
// one consumer (the video task) reads the oldest frame and pops it. The caller
// serialises the two with one mutex around every call.
//
// Frames are stored contiguously, in pts order. A stored frame is never moved or
// overwritten before it is popped, so the consumer can decode straight from its
// bytes while the producer writes into the free space. When a frame does not fit,
// reserve() refuses it; older frames are never evicted.
class VideoRing {
public:
    static constexpr size_t npos = (size_t)-1;
    struct Entry { uint32_t pts; size_t off; size_t len; };

    // Binds the ring to `mem` (cap bytes) and empties it. mem may be nullptr.
    void attach(uint8_t* mem, size_t cap);
    void clear();
    bool attached() const { return mem_ != nullptr; }
    size_t capacity() const { return cap_; }
    size_t bytes() const { return bytes_; }      // payload bytes held
    size_t count() const { return q_.size(); }
    bool empty() const { return q_.empty(); }
    uint32_t newestPts() const { return q_.empty() ? 0 : q_.back().pts; }
    const Entry& entry(size_t i) const { return q_[i]; }
    uint8_t* ptr(size_t off) const { return mem_ + off; }

    // Producer: is there room for `len` contiguous bytes? On success `off` is where
    // to write them. Call commit() with the same offset after writing.
    bool reserve(size_t len, size_t& off) const;
    void commit(uint32_t pts, size_t off, size_t len);

    // Consumer: index of the newest frame with pts <= clockMs, or npos.
    size_t newestDue(int64_t clockMs) const;
    // Consumer: drops the oldest frame.
    void popFront();

private:
    uint8_t* mem_ = nullptr;
    size_t cap_ = 0;
    size_t head_ = 0;   // offset of the oldest frame (meaningful when not empty)
    size_t tail_ = 0;   // offset just past the newest frame (meaningful when not empty)
    size_t bytes_ = 0;
    std::deque<Entry> q_;
};

// Video is pushed to the panel in horizontal bands of kBandRows rows, so the SPI
// transfer of one band can overlap the decode of the next (MCU rows are 16 px).
constexpr int kBandRows = 32;
inline int bandCount(int rows) { return rows > 0 ? (rows + kBandRows - 1) / kBandRows : 0; }
inline int bandFirstRow(int band) { return band * kBandRows; }
inline int bandRowCount(int band, int rows) {
    int left = rows - bandFirstRow(band);
    if (left <= 0) return 0;
    return left < kBandRows ? left : kBandRows;
}

// Places one JPEGDEC draw block (JPEGDRAW): iHeight rows of iWidth pixels, rows iWidth
// apart, of which only the first iWidthUsed pixels of each row are inside the picture
// (right edge). put(x, y, w, h, src) receives w pixels per source row, source rows are
// contiguous at stride w. Used by the player's JPEG callback and by the native decode test.
template <class Put>
inline void putJpegBlock(int x, int y, int iWidth, int iHeight, int iWidthUsed,
                         const uint16_t* pixels, Put&& put) {
    if (iWidthUsed == iWidth) {
        put(x, y, iWidth, iHeight, pixels);
        return;
    }
    for (int r = 0; r < iHeight; r++) {
        put(x, y + r, iWidthUsed, 1, pixels + (size_t)r * iWidth);
    }
}

// Where a resumed video starts. A saved position within 10 s of the end (or past 95 %)
// starts over: the stream would end at once and the screen would show nothing.
inline float resumeStartSec(float savedSec, float durationSec) {
    if (!(savedSec > 0.0f)) return 0.0f;
    if (durationSec <= 0.0f) return savedSec;   // duration unknown: keep the position
    if (savedSec >= durationSec - 10.0f || savedSec >= durationSec * 0.95f) return 0.0f;
    return savedSec;
}

// What the net task does when the stream ends (an end chunk 'E' or a socket EOF).
enum class EndAction { Drain, Reopen, Fail };

// Near the end, or for a live stream (no duration), the buffered audio and video are played
// out and the player goes to Ended. Anywhere else the stream was cut: reopen at the current
// position, up to maxReopens times, then give up with an error (never a silent stall).
inline EndAction endOfStream(float posSec, float durationSec, uint32_t reopensSoFar, uint32_t maxReopens) {
    const bool nearEnd = durationSec <= 0.0f || posSec >= durationSec - 10.0f;
    if (nearEnd) return EndAction::Drain;
    if (reopensSoFar < maxReopens) return EndAction::Reopen;
    return EndAction::Fail;
}

// The frame rates the player steps down through when the board cannot keep up. The settings offer
// 10, 12, 15, 20, 24 and 30. A rate with no step below it (10, 12, or a legacy value) stays put.
inline int nextLowerFps(int fps) {
    switch (fps) {
        case 30: return 24;
        case 24: return 20;
        case 20: return 15;
        case 15: return 12;
        default: return fps;
    }
}

// The JPEG quality (ffmpeg -q:v, lower = better) to request at a frame rate. From 24 fps up the
// quality is at most q=10: measured on a real video (dQw4w9WgXcQ, 4 segments of 20 s) at 30 fps,
// q=8 averages 122-135 KB/s with 150-187 KB/s peaks, q=10 109-121 KB/s, q=12 98-109 KB/s
// (DESIGN.md §3.1). The device's measured link is 200-320 KB/s.
inline int videoQForFps(int fps, int q) {
    if (fps >= 24 && q < 10) return 10;
    return q;
}

// The most step-downs one playback session may make (30 -> 24 -> 20 -> 15 -> 12).
inline constexpr int kMaxStepDowns = 4;

// Frame-rate step-down. For each window the player reports the frames that came due while it was
// playing (due), the ones it dropped because they were already late (late) and the ones that failed
// to decode (failed). A window of windowMs is bad when late + failed is more than badRatio of its due
// frames. badWindowsToStep bad windows in a row step the rate down (30 -> 24 -> 20 -> 15 -> 12, at most
// maxStepDowns times per session). Nothing counts during warmupMs after each (re)connection, so the
// buffering after a reopen cannot step the rate down. A window with fewer than minDue due frames (a
// stall, or no picture) is not judged and does not break a streak. The decode time is not a criterion:
// a frame that decodes slowly but is shown on time costs nothing.
class StepDownPolicy {
public:
    struct Config {
        uint32_t windowMs = 5000;
        uint32_t warmupMs = 3000;
        int badWindowsToStep = 2;
        float badRatio = 0.10f;
        uint32_t minDue = 10;
        int maxStepDowns = kMaxStepDowns;
    };
    StepDownPolicy();
    explicit StepDownPolicy(Config cfg);
    // A new playback session: the step-down count starts again.
    void resetSession();
    // A connection (open or reopen) starts playing at nowMs: warm-up starts there, windows restart.
    void restart(uint32_t nowMs);
    // The frames of this step (zeros when nothing came due). Call on every playing step.
    void recordFrames(uint32_t nowMs, uint32_t due, uint32_t late, uint32_t failed);
    // True when the rate must be stepped down now; newFps is the rate to request.
    bool evaluate(uint32_t nowMs, int fps, int& newFps);
    int stepDownCount() const { return stepDowns_; }
    // Frames late or failed, and frames due, over the bad windows that caused the last step.
    uint32_t streakBad() const { return streakBad_; }
    uint32_t streakDue() const { return streakDue_; }
private:
    Config cfg_;
    bool started_ = false;
    uint32_t warmupUntil_ = 0;
    uint32_t windowStart_ = 0;
    uint32_t due_ = 0, late_ = 0, failed_ = 0;   // the current window
    int streak_ = 0;                             // consecutive bad windows
    uint32_t streakBad_ = 0, streakDue_ = 0;     // totals over the streak
    int stepDowns_ = 0;
};

// A seamless reconnect resumes where the reader stopped: the end of the audio it has taken from the
// stream (the audio is the clock). Without audio, the video end. 0 means the reader has not taken
// the audio yet (or nothing at all): the caller then reopens the ordinary way, with the clock reset,
// because the audio track would otherwise start in the middle of the stream.
inline int64_t seamlessResumeMs(int64_t audioEndMs, int64_t videoEndMs, bool hasAudio) {
    if (hasAudio) return audioEndMs > 0 ? audioEndMs : 0;
    return videoEndMs > 0 ? videoEndMs : 0;
}

// End in ms of an audio block of `samples` samples at `rate` that starts at ptsMs.
inline int64_t audioBlockEndMs(int64_t ptsMs, uint32_t samples, int rate) {
    if (rate <= 0) return ptsMs;
    return ptsMs + (int64_t)samples * 1000 / rate;
}

// Samples in an audio chunk of `len` payload bytes: PCM is s16le; an ADPCM chunk has a 4-byte
// header and two samples per byte.
inline uint32_t audioChunkSamples(bool adpcm, uint32_t len) {
    if (adpcm) return len >= 4 ? (len - 4) * 2 : 0;
    return len / 2;
}

// ---- Captions ---------------------------------------------------------------------------------
constexpr size_t kNoCue = (size_t)-1;
// How many cues before the last one that started by sec are looked at (overlapping cues).
constexpr size_t kCueLookBack = 4;

// The cue on the picture at sec: the one with start <= sec < end, as an index into cues, or kNoCue.
// hint is the index found last time: playback moves forward, so the cue is usually the same one,
// or the one after it, and then no search runs. Otherwise a binary search, then a short walk back over
// the cues that started earlier and may still be showing (auto captions can overlap).
template <class Cues>
inline size_t findCue(const Cues& cues, float sec, size_t hint) {
    const size_t n = cues.size();
    if (n == 0) return kNoCue;
    auto active = [&cues, sec](size_t i) { return cues[i].start <= sec && sec < cues[i].end; };
    if (hint < n) {
        if (active(hint)) return hint;
        if (hint + 1 < n && active(hint + 1)) return hint + 1;
    }
    // lo = the number of cues that started at or before sec (upper bound on start).
    size_t lo = 0, hi = n;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        if (cues[mid].start <= sec) lo = mid + 1; else hi = mid;
    }
    for (size_t k = 0; k < kCueLookBack && lo > 0; ++k, --lo) {
        if (active(lo - 1)) return lo - 1;
    }
    return kNoCue;
}

// Does a track language (BCP-47, "ja", "ja-JP", "en-US") match the wanted language? Compared on the
// primary subtag, case-insensitively: "ja" matches "ja" and "ja-JP", not "jav".
inline bool captionLangMatches(const std::string& track, const std::string& want) {
    if (want.empty() || track.size() < want.size()) return false;
    for (size_t i = 0; i < want.size(); ++i) {
        char a = track[i], b = want[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
        if (a != b) return false;
    }
    return track.size() == want.size() || track[want.size()] == '-';
}

// The track to show for the wanted language: a manual track of that language, else an auto-generated
// one, else the first track of the video. Returns the track's index (PlayInfo::Caption::index), or -1
// when the video has no caption tracks.
inline int pickCaptionTrack(const std::vector<pt::net::PlayInfo::Caption>& tracks, const std::string& lang) {
    if (tracks.empty()) return -1;
    int manual = -1, autoTrack = -1;
    for (const auto& t : tracks) {
        if (!captionLangMatches(t.languageCode, lang)) continue;
        if (!t.isAuto) { if (manual < 0) manual = t.index; }
        else if (autoTrack < 0) autoTrack = t.index;
    }
    if (manual >= 0) return manual;
    if (autoTrack >= 0) return autoTrack;
    return tracks[0].index;
}

// The name of a track as the menu shows it: its own name (or its language code), with "(自動)" for an
// auto-generated track. The server's "(自動生成)" becomes "(自動)".
inline std::string captionTrackLabel(const pt::net::PlayInfo::Caption& t) {
    std::string base = t.name.empty() ? t.languageCode : t.name;
    static const char* const kAutoMarks[] = {"(自動", " (auto", "(auto"};
    for (const char* mark : kAutoMarks) {
        const size_t p = base.find(mark);
        if (p != std::string::npos) { base.resize(p); break; }
    }
    while (!base.empty() && (base.back() == ' ' || base.back() == '\t')) base.pop_back();
    if (base.empty()) base = "?";
    if (t.isAuto) base += " (自動)";
    return base;
}

} } // namespace pt::playercore
