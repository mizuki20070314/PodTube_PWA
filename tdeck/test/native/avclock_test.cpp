#include "test.h"
#include "player/avclock.h"

using namespace pt::avclock;

TEST(avclock_basic) {
    AudioClock c;
    c.reset(1000, 1000, 0); // 1000 samples/sec? use rate 1000 for ease
    // write 1000 samples -> 1000ms
    c.onSamplesWritten(1000);
    ASSERT_EQ(c.nowMs(), (int64_t)2000);
}

TEST(avclock_latency) {
    AudioClock c;
    c.reset(0, 1000, 100); // 100 sample latency
    c.onSamplesWritten(100);
    ASSERT_EQ(c.nowMs(), (int64_t)0); // 100-100=0
    c.onSamplesWritten(900);
    ASSERT_EQ(c.nowMs(), (int64_t)900);
}

TEST(avclock_paused) {
    AudioClock c;
    c.reset(0, 1000, 0);
    c.onSamplesWritten(500);
    c.setPaused(true);
    int64_t t = c.nowMs();
    c.onSamplesWritten(100); // should not advance while paused? samples written increments but paused freezes
    // our nowMs returns pausedAtMs_ while paused
    ASSERT_EQ(c.nowMs(), t);
    c.setPaused(false);
}

TEST(avclock_decide) {
    ASSERT_EQ(decide(1000, 1000, 100), FrameDecision::Show);
    ASSERT_EQ(decide(1200, 1000, 100), FrameDecision::Drop);
    ASSERT_EQ(decide(1050, 1000, 100), FrameDecision::Wait);
    ASSERT_EQ(decide(800, 1000, 100), FrameDecision::Drop);
}

TEST(avclock_buffering) {
    BufferingSM sm;
    ASSERT_EQ(sm.state(), BufferState::Idle);
    sm.update(100, false); // -> prebuffer
    ASSERT_EQ(sm.state(), BufferState::Prebuffer);
    sm.update(1000, false); // -> playing
    ASSERT_EQ(sm.state(), BufferState::Playing);
    sm.update(0, false); // -> underrun
    ASSERT_EQ(sm.state(), BufferState::Underrun);
    sm.update(500, false); // -> playing
    ASSERT_EQ(sm.state(), BufferState::Playing);
    sm.update(0, true); // -> ended
    ASSERT_EQ(sm.state(), BufferState::Ended);
}