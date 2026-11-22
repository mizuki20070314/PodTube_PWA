#include "player/avclock.h"

namespace pt { namespace avclock {

void AudioClock::reset(uint32_t startPtsMs, int sampleRate, int deviceLatencySamples) {
    startPtsMs_ = startPtsMs;
    sampleRate_ = sampleRate > 0 ? sampleRate : 22050;
    latencySamples_ = deviceLatencySamples;
    samplesWritten_ = 0;
    paused_ = false;
    pausedAtMs_ = 0;
}

void AudioClock::onSamplesWritten(size_t n) {
    samplesWritten_ += n;
}

int64_t AudioClock::nowMs() const {
    if (paused_) return pausedAtMs_;
    int64_t s = (int64_t)samplesWritten_ - (int64_t)latencySamples_;
    if (s < 0) s = 0;
    return (int64_t)startPtsMs_ + s * 1000 / sampleRate_;
}

void AudioClock::setPaused(bool paused) {
    if (paused == paused_) return;
    if (paused) pausedAtMs_ = nowMs();
    paused_ = paused;
}

void AudioClock::seek(uint32_t newStartPtsMs) {
    startPtsMs_ = newStartPtsMs;
    samplesWritten_ = (size_t)latencySamples_;
    paused_ = false;
}

FrameDecision decide(uint32_t framePtsMs, int64_t clockMs, int framePeriodMs) {
    if (framePeriodMs <= 0) framePeriodMs = 1;
    int64_t diff = (int64_t)framePtsMs - clockMs;
    if (diff <= 0) {
        // frame is due or past
        if (clockMs - (int64_t)framePtsMs > framePeriodMs) return FrameDecision::Drop;
        return FrameDecision::Show;
    }
    // future
    if (diff > framePeriodMs) return FrameDecision::Drop;
    return FrameDecision::Wait;
}

BufferingSM::BufferingSM() : cfg_() {}
BufferingSM::BufferingSM(const Config& cfg) : cfg_(cfg) {}

bool BufferingSM::update(int bufferedMs, bool streamEnded) {
    BufferState prev = state_;
    switch (state_) {
        case BufferState::Idle:
            if (streamEnded) { state_ = BufferState::Ended; }
            else if (bufferedMs > 0) { state_ = BufferState::Prebuffer; }
            break;
        case BufferState::Prebuffer:
            if (streamEnded && bufferedMs <= 0) { state_ = BufferState::Ended; }
            else if (bufferedMs >= cfg_.prebufferMs) { state_ = BufferState::Playing; }
            else if (streamEnded) { state_ = BufferState::Playing; } // play remaining
            break;
        case BufferState::Playing:
            if (streamEnded && bufferedMs <= 0) { state_ = BufferState::Ended; }
            else if (!streamEnded && bufferedMs <= 0) { state_ = BufferState::Underrun; }
            break;
        case BufferState::Underrun:
            if (streamEnded && bufferedMs <= 0) { state_ = BufferState::Ended; }
            else if (bufferedMs >= cfg_.resumeMs) { state_ = BufferState::Playing; }
            break;
        case BufferState::Ended:
            break;
    }
    return state_ != prev;
}

void BufferingSM::reset() { state_ = BufferState::Idle; }
void BufferingSM::seek() { state_ = BufferState::Idle; }

}} // namespace pt::avclock