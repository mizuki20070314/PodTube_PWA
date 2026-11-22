#pragma once
#include <cstddef>
#include <cstdint>
#include <functional>

namespace pt { namespace avclock {

// Audio clock: media time in ms derived from start pts + samples written.
class AudioClock {
public:
    void reset(uint32_t startPtsMs, int sampleRate, int deviceLatencySamples);
    // Call when samples are written to device.
    void onSamplesWritten(size_t n);
    // Current media time in ms.
    int64_t nowMs() const;
    void setPaused(bool paused);
    bool paused() const { return paused_; }
    // Samples the audio task has written to the device since reset() (diagnostics).
    size_t samplesWritten() const { return samplesWritten_; }
    void seek(uint32_t newStartPtsMs);
private:
    uint32_t startPtsMs_ = 0;
    int sampleRate_ = 22050;
    int latencySamples_ = 0;
    size_t samplesWritten_ = 0;
    bool paused_ = false;
    int64_t pausedAtMs_ = 0;
};

enum class FrameDecision { Show, Drop, Wait };

// Video frame decision relative to clock.
FrameDecision decide(uint32_t framePtsMs, int64_t clockMs, int framePeriodMs);

// Buffering state machine.
enum class BufferState { Idle, Prebuffer, Playing, Underrun, Ended };

class BufferingSM {
public:
    struct Config {
        int prebufferMs = 1000;   // start playing at >= this much buffered
        int resumeMs = 500;       // resume from underrun at >= this
        int underrunThresholdMs = 0; // buffered below this => underrun
    };
    BufferingSM();
    explicit BufferingSM(const Config& cfg);
    BufferState state() const { return state_; }
    // Update with current buffered ms and whether stream ended.
    // Returns true if state changed.
    bool update(int bufferedMs, bool streamEnded);
    void reset();
    void seek();
private:
    Config cfg_;
    BufferState state_ = BufferState::Idle;
};

}} // namespace pt::avclock