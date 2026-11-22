#include "player/player_core.h"

namespace pt { namespace playercore {

AudioRing::AudioRing(size_t cap) { resize(cap); }
void AudioRing::resize(size_t cap) {
    buf_.assign(cap, 0);
    cap_ = cap; head_ = tail_ = count_ = 0;
}
bool AudioRing::push(const int16_t* s, size_t n) {
    if (n > cap_ - count_) return false;
    for (size_t i = 0; i < n; i++) {
        buf_[head_] = s[i];
        head_ = (head_ + 1) % cap_;
        count_++;
    }
    return true;
}
size_t AudioRing::pop(int16_t* dst, size_t n) {
    size_t got = 0;
    for (; got < n && count_ > 0; got++) {
        dst[got] = buf_[tail_];
        tail_ = (tail_ + 1) % cap_;
        count_--;
    }
    return got;
}
void AudioRing::clear() { head_ = tail_ = count_ = 0; }

void VideoRing::attach(uint8_t* mem, size_t cap) {
    mem_ = mem;
    cap_ = mem ? cap : 0;
    clear();
}

void VideoRing::clear() {
    q_.clear();
    head_ = tail_ = 0;
    bytes_ = 0;
}

// Placement rules. The live frames occupy [head_, tail_) when tail_ > head_, and
// [head_, cap) + [0, tail_) when the ring has wrapped (tail_ <= head_).
bool VideoRing::reserve(size_t len, size_t& off) const {
    if (!mem_ || len == 0 || len > cap_) return false;
    if (q_.empty()) { off = 0; return true; }
    if (tail_ > head_) {
        // Room after the newest frame; otherwise wrap to the start if the
        // oldest frame leaves room there.
        if (cap_ - tail_ >= len) { off = tail_; return true; }
        if (head_ >= len)        { off = 0;     return true; }
        return false;
    }
    // Wrapped: the only free run is [tail_, head_).
    if (head_ - tail_ >= len) { off = tail_; return true; }
    return false;
}

void VideoRing::commit(uint32_t pts, size_t off, size_t len) {
    if (q_.empty()) head_ = off;
    q_.push_back(Entry{pts, off, len});
    tail_ = off + len;
    bytes_ += len;
}

size_t VideoRing::newestDue(int64_t clockMs) const {
    for (size_t i = q_.size(); i-- > 0;) {
        if ((int64_t)q_[i].pts <= clockMs) return i;
    }
    return npos;
}

void VideoRing::popFront() {
    if (q_.empty()) return;
    bytes_ -= q_.front().len;
    q_.pop_front();
    if (q_.empty()) head_ = tail_ = 0;
    else head_ = q_.front().off;   // after a wrap the next frame starts at 0
}

StepDownPolicy::StepDownPolicy() : cfg_() {}
StepDownPolicy::StepDownPolicy(Config cfg) : cfg_(cfg) {}

void StepDownPolicy::resetSession() {
    started_ = false;
    due_ = late_ = failed_ = 0;
    streak_ = 0;
    streakBad_ = streakDue_ = 0;
    stepDowns_ = 0;
}

void StepDownPolicy::restart(uint32_t nowMs) {
    started_ = true;
    warmupUntil_ = nowMs + cfg_.warmupMs;
    windowStart_ = warmupUntil_;
    due_ = late_ = failed_ = 0;
    streak_ = 0;
    streakBad_ = streakDue_ = 0;
}

void StepDownPolicy::recordFrames(uint32_t nowMs, uint32_t due, uint32_t late, uint32_t failed) {
    if (!started_ || (int32_t)(nowMs - warmupUntil_) < 0) return;   // warm-up: nothing counts
    due_ += due;
    late_ += late;
    failed_ += failed;
}

bool StepDownPolicy::evaluate(uint32_t nowMs, int fps, int& newFps) {
    newFps = fps;
    if (!started_ || (int32_t)(nowMs - windowStart_) < (int32_t)cfg_.windowMs) return false;
    const bool judged = due_ >= cfg_.minDue;
    if (judged) {
        const uint32_t bad = late_ + failed_;
        if ((float)bad > cfg_.badRatio * (float)due_) {
            streak_++;
            streakBad_ += bad;
            streakDue_ += due_;
        } else {
            streak_ = 0;
            streakBad_ = streakDue_ = 0;
        }
    }
    windowStart_ = nowMs;
    due_ = late_ = failed_ = 0;
    if (judged && streak_ >= cfg_.badWindowsToStep) {
        streak_ = 0;
        const int next = nextLowerFps(fps);          // nothing below 12 fps: no step there
        if (next != fps && stepDowns_ < cfg_.maxStepDowns) {
            stepDowns_++;
            newFps = next;
            return true;
        }
    }
    return false;
}

} } // namespace pt::playercore
