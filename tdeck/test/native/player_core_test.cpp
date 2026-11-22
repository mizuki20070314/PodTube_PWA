#include "test.h"
#include "player/player_core.h"
#include <vector>
#include <cstdint>

using namespace pt::playercore;
using pt::net::CaptionCue;
using pt::net::CaptionList;
using pt::net::PlayInfo;

TEST(audio_ring_push_pop) {
    AudioRing r(4);
    int16_t in[4] = {1,2,3,4};
    ASSERT_TRUE(r.push(in,4));
    ASSERT_EQ(r.size(), (size_t)4);
    int16_t out[4]={0};
    ASSERT_EQ(r.pop(out,4), (size_t)4);
    for (int i=0;i<4;i++) ASSERT_EQ(out[i], in[i]);
    ASSERT_EQ(r.size(), (size_t)0);
}

TEST(audio_ring_backpressure) {
    AudioRing r(4);
    int16_t in[4]={1,2,3,4};
    ASSERT_TRUE(r.push(in,4));
    int16_t more[1]={5};
    ASSERT_TRUE(!r.push(more,1)); // no space, no drop
    ASSERT_EQ(r.size(), (size_t)4);
}

// Helper: store one frame of `len` bytes filled with `fill`, through the producer API.
static bool storeFrame(VideoRing& r, uint32_t pts, size_t len, uint8_t fill) {
    size_t off = 0;
    if (!r.reserve(len, off)) return false;
    for (size_t i = 0; i < len; i++) r.ptr(off)[i] = fill;
    r.commit(pts, off, len);
    return true;
}

TEST(video_ring_fifo_order) {
    static uint8_t mem[100];
    VideoRing r; r.attach(mem, sizeof(mem));
    ASSERT_TRUE(storeFrame(r, 0, 20, 1));
    ASSERT_TRUE(storeFrame(r, 100, 20, 2));
    ASSERT_TRUE(storeFrame(r, 200, 20, 3));
    ASSERT_EQ(r.count(), (size_t)3);
    ASSERT_EQ(r.bytes(), (size_t)60);
    ASSERT_EQ(r.entry(0).pts, (uint32_t)0);
    ASSERT_EQ(r.ptr(r.entry(1).off)[0], (uint8_t)2);
    r.popFront();
    ASSERT_EQ(r.entry(0).pts, (uint32_t)100);
    ASSERT_EQ(r.bytes(), (size_t)40);
    r.popFront(); r.popFront();
    ASSERT_TRUE(r.empty());
    ASSERT_EQ(r.bytes(), (size_t)0);
}

TEST(video_ring_refuses_instead_of_evicting) {
    static uint8_t mem[100];
    VideoRing r; r.attach(mem, sizeof(mem));
    ASSERT_TRUE(storeFrame(r, 0, 60, 1));
    ASSERT_TRUE(!storeFrame(r, 100, 60, 2));   // 60 more do not fit
    ASSERT_EQ(r.count(), (size_t)1);           // the old frame is still there
    ASSERT_EQ(r.entry(0).pts, (uint32_t)0);
    ASSERT_TRUE(!storeFrame(r, 100, 101, 2));  // larger than the whole ring
    ASSERT_TRUE(!storeFrame(r, 100, 0, 2));    // empty frames are not stored
}

TEST(video_ring_wraps_and_keeps_order) {
    static uint8_t mem[10];
    VideoRing r; r.attach(mem, sizeof(mem));
    ASSERT_TRUE(storeFrame(r, 1, 4, 0xA));     // [0,4)
    ASSERT_TRUE(storeFrame(r, 2, 4, 0xB));     // [4,8)
    ASSERT_TRUE(!storeFrame(r, 3, 4, 0xC));    // only 2 bytes left at the end, 0 at the start
    r.popFront();                              // A gone: head = 4
    ASSERT_TRUE(storeFrame(r, 3, 4, 0xC));     // wraps to [0,4)
    ASSERT_EQ(r.entry(1).off, (size_t)0);
    ASSERT_TRUE(!storeFrame(r, 4, 2, 0xD));    // free run is [4,4): nothing
    r.popFront();                              // B gone: head = 0 (the wrapped frame)
    ASSERT_EQ(r.entry(0).off, (size_t)0);
    ASSERT_EQ(r.entry(0).pts, (uint32_t)3);
    ASSERT_TRUE(storeFrame(r, 4, 6, 0xE));     // [4,10)
    ASSERT_EQ(r.entry(1).off, (size_t)4);
    ASSERT_EQ(r.ptr(4)[5], (uint8_t)0xE);
    ASSERT_EQ(r.ptr(0)[3], (uint8_t)0xC);      // the wrapped frame is untouched
    ASSERT_TRUE(!storeFrame(r, 5, 1, 0xF));    // full
    r.popFront(); r.popFront();
    ASSERT_TRUE(r.empty());
    ASSERT_TRUE(storeFrame(r, 6, 10, 0x1));    // empty again: starts at 0
    ASSERT_EQ(r.entry(0).off, (size_t)0);
}

TEST(video_ring_newest_due) {
    static uint8_t mem[64];
    VideoRing r; r.attach(mem, sizeof(mem));
    ASSERT_EQ(r.newestDue(0), VideoRing::npos);
    ASSERT_TRUE(storeFrame(r, 0, 4, 1));
    ASSERT_TRUE(storeFrame(r, 100, 4, 1));
    ASSERT_TRUE(storeFrame(r, 200, 4, 1));
    ASSERT_TRUE(storeFrame(r, 300, 4, 1));
    ASSERT_EQ(r.newestDue(-5), VideoRing::npos);
    ASSERT_EQ(r.newestDue(0), (size_t)0);
    ASSERT_EQ(r.newestDue(250), (size_t)2);
    ASSERT_EQ(r.newestDue(300), (size_t)3);
    ASSERT_EQ(r.newestDue(100000), (size_t)3);
    ASSERT_EQ(r.newestPts(), (uint32_t)300);
}

TEST(video_ring_clear_and_detach) {
    static uint8_t mem[32];
    VideoRing r; r.attach(mem, sizeof(mem));
    ASSERT_TRUE(storeFrame(r, 0, 16, 1));
    r.clear();
    ASSERT_TRUE(r.empty());
    ASSERT_EQ(r.bytes(), (size_t)0);
    ASSERT_TRUE(storeFrame(r, 0, 32, 1));      // whole ring again
    r.attach(nullptr, 0);
    ASSERT_TRUE(!r.attached());
    size_t off = 0;
    ASSERT_TRUE(!r.reserve(1, off));
}

TEST(band_layout_for_180_rows) {
    ASSERT_EQ(bandCount(180), 6);              // 32-row bands: 0..5, the last one is 20 rows
    ASSERT_EQ(bandFirstRow(5), 160);
    ASSERT_EQ(bandRowCount(0, 180), 32);
    ASSERT_EQ(bandRowCount(4, 180), 32);
    ASSERT_EQ(bandRowCount(5, 180), 20);
    ASSERT_EQ(bandRowCount(6, 180), 0);
    ASSERT_EQ(bandCount(0), 0);
    ASSERT_EQ(bandCount(32), 1);
    ASSERT_EQ(bandCount(33), 2);
    // Bands must cover every row exactly once.
    int covered = 0;
    for (int b = 0; b < bandCount(180); b++) covered += bandRowCount(b, 180);
    ASSERT_EQ(covered, 180);
    // Band edges are multiples of 16 so a JPEG MCU row never straddles two bands.
    ASSERT_EQ(bandFirstRow(1) % 16, 0);
}

TEST(fps_step_down_ladder) {
    ASSERT_EQ(nextLowerFps(30), 24);
    ASSERT_EQ(nextLowerFps(24), 20);
    ASSERT_EQ(nextLowerFps(20), 15);
    ASSERT_EQ(nextLowerFps(15), 12);
    ASSERT_EQ(nextLowerFps(12), 12);   // nothing below 12
    ASSERT_EQ(nextLowerFps(10), 10);   // a settings choice with no step
    ASSERT_EQ(nextLowerFps(8), 8);     // legacy value
    ASSERT_EQ(kMaxStepDowns, 4);       // 30 -> 24 -> 20 -> 15 -> 12
}

TEST(video_quality_follows_fps) {
    ASSERT_EQ(videoQForFps(30, 8), 10);    // capped at q=10 from 24 fps up
    ASSERT_EQ(videoQForFps(24, 5), 10);
    ASSERT_EQ(videoQForFps(30, 10), 10);
    ASSERT_EQ(videoQForFps(30, 12), 12);   // a lower quality setting is kept
    ASSERT_EQ(videoQForFps(20, 8), 8);     // below 24 fps the setting is kept
    ASSERT_EQ(videoQForFps(15, 5), 5);
}

// One 5 s window: the frames are recorded at the window's end, then the window is evaluated.
static bool closeWindow(StepDownPolicy& p, uint32_t endMs, int fps, uint32_t due, uint32_t late,
                        uint32_t failed, int& newFps) {
    p.recordFrames(endMs - 1, due, late, failed);
    return p.evaluate(endMs, fps, newFps);
}

// Default config: 5 s windows, 3 s warm-up after restart(), 2 bad windows in a row, bad = more than
// 10 % of the due frames late or failed, at least 10 due frames to judge a window.
TEST(step_down_needs_two_bad_windows_after_warmup) {
    StepDownPolicy p;
    p.resetSession();
    p.restart(0);                          // warm-up until 3 s; the first window is 3 s..8 s
    int nf = 0;
    p.recordFrames(2000, 100, 100, 0);     // inside the warm-up: ignored
    ASSERT_TRUE(!p.evaluate(7999, 30, nf));
    ASSERT_TRUE(!closeWindow(p, 8000, 30, 150, 30, 0, nf));   // 20 % late: bad, first strike
    ASSERT_EQ(p.streakBad(), 30u);
    ASSERT_TRUE(p.streakDue() == 150u);
    ASSERT_TRUE(closeWindow(p, 13000, 30, 150, 30, 0, nf));   // second strike: step
    ASSERT_EQ(nf, 24);
    ASSERT_EQ(p.stepDownCount(), 1);
}

TEST(step_down_ignores_a_single_bad_window) {
    StepDownPolicy p;
    p.resetSession();
    p.restart(0);
    int nf = 0;
    ASSERT_TRUE(!closeWindow(p, 8000, 30, 150, 60, 0, nf));    // bad
    ASSERT_TRUE(!closeWindow(p, 13000, 30, 150, 0, 0, nf));    // good: the streak ends
    ASSERT_TRUE(!closeWindow(p, 18000, 30, 150, 60, 0, nf));   // bad again: streak 1 only
    ASSERT_EQ(p.stepDownCount(), 0);
}

TEST(step_down_threshold_is_more_than_ten_percent) {
    StepDownPolicy p;
    p.resetSession();
    p.restart(0);
    int nf = 0;
    // 15 of 150 is exactly 10 %: not bad. Two such windows do not step.
    ASSERT_TRUE(!closeWindow(p, 8000, 30, 150, 15, 0, nf));
    ASSERT_TRUE(!closeWindow(p, 13000, 30, 150, 15, 0, nf));
    ASSERT_EQ(p.stepDownCount(), 0);
    // 16 of 150 is above 10 %: bad. Two of them step.
    ASSERT_TRUE(!closeWindow(p, 18000, 30, 150, 16, 0, nf));
    ASSERT_TRUE(closeWindow(p, 23000, 30, 150, 16, 0, nf));
    ASSERT_EQ(nf, 24);
}

TEST(step_down_counts_failed_decodes_as_dropped) {
    StepDownPolicy p;
    p.resetSession();
    p.restart(0);
    int nf = 0;
    ASSERT_TRUE(!closeWindow(p, 8000, 30, 150, 0, 16, nf));    // 16 failed decodes: bad
    ASSERT_TRUE(closeWindow(p, 13000, 30, 150, 0, 16, nf));
    ASSERT_EQ(nf, 24);
}

TEST(step_down_slow_decode_alone_does_not_step) {
    // Frames that decode slowly but are shown on time (no late, no failed) never count as bad.
    StepDownPolicy p;
    p.resetSession();
    p.restart(0);
    int nf = 0;
    for (uint32_t end = 8000; end <= 38000; end += 5000) {
        ASSERT_TRUE(!closeWindow(p, end, 30, 150, 0, 0, nf));
    }
    ASSERT_EQ(p.stepDownCount(), 0);
}

TEST(step_down_windows_with_few_frames_do_not_break_a_streak) {
    StepDownPolicy p;
    p.resetSession();
    p.restart(0);
    int nf = 0;
    ASSERT_TRUE(!closeWindow(p, 8000, 30, 150, 60, 0, nf));    // bad: streak 1
    ASSERT_TRUE(!closeWindow(p, 13000, 30, 5, 5, 0, nf));      // 5 due: not judged, streak stays 1
    ASSERT_TRUE(closeWindow(p, 18000, 30, 150, 60, 0, nf));    // bad: streak 2, step
    ASSERT_EQ(nf, 24);
}

TEST(step_down_walks_30_to_12_then_stops_at_four_steps) {
    StepDownPolicy p;
    p.resetSession();
    p.restart(0);
    const int expectFps[10] = {30, 24, 24, 20, 20, 15, 15, 12, 12, 12};
    const bool expectStep[10] = {false, true, false, true, false, true, false, true, false, false};
    int fps = 30;
    uint32_t end = 8000;
    for (int w = 0; w < 10; w++) {
        int nf = fps;
        const bool stepped = closeWindow(p, end, fps, 150, 60, 0, nf);
        ASSERT_EQ(stepped, expectStep[w]);
        if (stepped) fps = nf;
        ASSERT_EQ(fps, expectFps[w]);
        end += 5000;
    }
    ASSERT_EQ(p.stepDownCount(), 4);
}

TEST(step_down_restart_after_reopen_clears_the_streak_and_warms_up) {
    StepDownPolicy p;
    p.resetSession();
    p.restart(0);
    int nf = 0;
    ASSERT_TRUE(!closeWindow(p, 8000, 30, 150, 60, 0, nf));    // bad: streak 1
    p.restart(20000);                                          // a reopen: warm-up 20..23 s, windows from 23 s
    ASSERT_TRUE(!closeWindow(p, 28000, 30, 150, 60, 0, nf));   // first window after the warm-up: streak 1
    ASSERT_EQ(p.stepDownCount(), 0);
    ASSERT_TRUE(closeWindow(p, 33000, 30, 150, 60, 0, nf));    // second window: step
    ASSERT_EQ(nf, 24);
    ASSERT_EQ(p.stepDownCount(), 1);
}

TEST(step_down_session_reset_clears_the_count) {
    StepDownPolicy p;
    p.restart(0);
    int nf = 0;
    closeWindow(p, 8000, 30, 150, 60, 0, nf);
    closeWindow(p, 13000, 30, 150, 60, 0, nf);
    ASSERT_EQ(p.stepDownCount(), 1);
    p.resetSession();
    ASSERT_EQ(p.stepDownCount(), 0);
    p.recordFrames(14000, 150, 150, 0);                       // no restart yet: nothing counts
    ASSERT_TRUE(!p.evaluate(20000, 24, nf));
}

// The reconnect helpers: where the new connection starts, and how long an audio block is.
TEST(seamless_resume_starts_at_the_audio_end) {
    ASSERT_EQ(seamlessResumeMs(4000, 3900, true), (int64_t)4000);
    ASSERT_EQ(seamlessResumeMs(0, 500, true), (int64_t)0);        // audio not read yet: ordinary reopen
    ASSERT_EQ(seamlessResumeMs(4000, 3900, false), (int64_t)3900); // video only: the video end
    ASSERT_EQ(seamlessResumeMs(0, 0, false), (int64_t)0);         // nothing read: ordinary reopen
}

TEST(audio_block_geometry) {
    // 2204-sample blocks at 22.05 kHz (ptav_check: block = 4408 bytes PCM, 1106 bytes ADPCM).
    ASSERT_EQ(audioChunkSamples(false, 4408), (uint32_t)2204);
    ASSERT_EQ(audioChunkSamples(true, 1106), (uint32_t)2204);
    ASSERT_EQ(audioChunkSamples(true, 3), (uint32_t)0);
    ASSERT_EQ(audioBlockEndMs(0, 2204, 22050), (int64_t)99);      // 2204 * 1000 / 22050
    ASSERT_EQ(audioBlockEndMs(100, 2204, 22050), (int64_t)199);
    ASSERT_EQ(audioBlockEndMs(7, 0, 22050), (int64_t)7);
}

TEST(resume_position_near_end_starts_over) {
    // 213 s video: 150 s resumes, 205 s and 95 % (202.35 s) start from 0.
    ASSERT_TRUE(resumeStartSec(150.0f, 213.0f) == 150.0f);
    ASSERT_TRUE(resumeStartSec(190.0f, 213.0f) == 190.0f);
    ASSERT_TRUE(resumeStartSec(205.0f, 213.0f) == 0.0f);
    ASSERT_TRUE(resumeStartSec(202.5f, 213.0f) == 0.0f);
    ASSERT_TRUE(resumeStartSec(0.0f, 213.0f) == 0.0f);
    ASSERT_TRUE(resumeStartSec(-1.0f, 213.0f) == 0.0f);
    // Duration unknown: the saved position is kept.
    ASSERT_TRUE(resumeStartSec(100.0f, 0.0f) == 100.0f);
}

// ---- captions ----------------------------------------------------------------------------------

static CaptionList cuesOf(const std::vector<std::pair<float, float>>& se) {
    CaptionList cl;
    for (const auto& p : se) {
        CaptionCue c;
        c.start = p.first;
        c.end = p.second;
        cl.cues.push_back(c);
    }
    return cl;
}

TEST(cue_lookup_gaps_bounds_and_overlaps) {
    // [0,1) gap [1.5,3) overlaps [2,2.5) (sorted by start, as parseCaptionCues leaves them).
    CaptionList cl = cuesOf({{0.0f, 1.0f}, {1.5f, 3.0f}, {2.0f, 2.5f}});
    ASSERT_EQ(findCue(cl.cues, 0.5f, 0), (size_t)0);
    ASSERT_EQ(findCue(cl.cues, 0.0f, 0), (size_t)0);     // start is inside
    ASSERT_EQ(findCue(cl.cues, 1.0f, 0), kNoCue);        // end is outside
    ASSERT_EQ(findCue(cl.cues, 1.2f, 0), kNoCue);        // gap
    ASSERT_EQ(findCue(cl.cues, 1.6f, 0), (size_t)1);
    ASSERT_EQ(findCue(cl.cues, 2.2f, 2), (size_t)2);     // overlap: the one that started last
    ASSERT_EQ(findCue(cl.cues, 2.2f, 1), (size_t)1);     // a hint on an active cue keeps it (no flicker)
    ASSERT_EQ(findCue(cl.cues, 2.7f, 2), (size_t)1);     // the later one has ended; the earlier one shows
    ASSERT_EQ(findCue(cl.cues, 3.0f, 1), kNoCue);
    ASSERT_EQ(findCue(cl.cues, 3.5f, 0), kNoCue);
    ASSERT_EQ(findCue(cl.cues, -1.0f, 0), kNoCue);
    CaptionList none;
    ASSERT_EQ(findCue(none.cues, 1.0f, 0), kNoCue);
}

TEST(cue_lookup_hint_matches_a_full_search) {
    // Non-overlapping cues: the hinted lookup must agree with a brute-force scan, playing forward,
    // jumping back and forth, and with a stale hint past the end of the list.
    CaptionList cl = cuesOf({{0.5f, 2.0f}, {2.5f, 4.0f}, {4.25f, 4.75f}, {6.0f, 9.0f}, {9.5f, 10.0f}});
    auto brute = [&cl](float t) -> size_t {
        for (size_t i = 0; i < cl.cues.size(); ++i) {
            if (cl.cues[i].start <= t && t < cl.cues[i].end) return i;
        }
        return kNoCue;
    };
    size_t hint = 0;
    for (float t = 0.0f; t < 11.0f; t += 0.05f) {
        const size_t got = findCue(cl.cues, t, hint);
        ASSERT_EQ(got, brute(t));
        if (got != kNoCue) hint = got;
    }
    size_t h = 0;
    const float seeks[] = {9.9f, 0.6f, 6.5f, 2.6f, 0.0f, 10.5f, 4.3f};
    for (float t : seeks) {
        ASSERT_EQ(findCue(cl.cues, t, h), brute(t));
        h = 99;   // a hint past the end is ignored
        ASSERT_EQ(findCue(cl.cues, t, h), brute(t));
        h = 0;
    }
}

TEST(caption_language_matches_on_the_primary_subtag) {
    ASSERT_TRUE(captionLangMatches("ja", "ja"));
    ASSERT_TRUE(captionLangMatches("ja-JP", "ja"));
    ASSERT_TRUE(captionLangMatches("JA", "ja"));
    ASSERT_TRUE(!captionLangMatches("jav", "ja"));
    ASSERT_TRUE(!captionLangMatches("en", "ja"));
    ASSERT_TRUE(!captionLangMatches("j", "ja"));
    ASSERT_TRUE(!captionLangMatches("ja", ""));
}

static PlayInfo::Caption track(int index, const char* lang, bool isAuto, const char* name = "") {
    PlayInfo::Caption c;
    c.index = index;
    c.languageCode = lang;
    c.isAuto = isAuto;
    c.name = name;
    return c;
}

TEST(pick_caption_track_prefers_the_language_then_manual) {
    // A manual Japanese track beats an auto one, an auto one beats other languages, and without the
    // language the first track is taken.
    std::vector<PlayInfo::Caption> a = {track(0, "en", false), track(1, "ja", true), track(2, "ja", false)};
    ASSERT_EQ(pickCaptionTrack(a, "ja"), 2);
    std::vector<PlayInfo::Caption> b = {track(0, "en", true), track(1, "ja", true)};
    ASSERT_EQ(pickCaptionTrack(b, "ja"), 1);
    std::vector<PlayInfo::Caption> c = {track(4, "en", false), track(7, "fr", false)};
    ASSERT_EQ(pickCaptionTrack(c, "ja"), 4);
    ASSERT_EQ(pickCaptionTrack(c, "fr"), 7);
    std::vector<PlayInfo::Caption> none;
    ASSERT_EQ(pickCaptionTrack(none, "ja"), -1);
}

TEST(caption_track_label_marks_auto_generated_tracks) {
    ASSERT_STR_EQ(captionTrackLabel(track(0, "ja", true, "日本語 (自動生成)")), "日本語 (自動)");
    ASSERT_STR_EQ(captionTrackLabel(track(1, "en", false, "English")), "English");
    ASSERT_STR_EQ(captionTrackLabel(track(2, "en", true, "")), "en (自動)");
    ASSERT_STR_EQ(captionTrackLabel(track(3, "", false, "")), "?");
}

TEST(end_of_stream_drains_near_end_and_reopens_when_cut) {
    // Near the end (or live, no duration): drain. Cut early: reopen, then fail.
    ASSERT_TRUE(endOfStream(205.0f, 213.0f, 0, 2) == EndAction::Drain);
    ASSERT_TRUE(endOfStream(5.0f, 0.0f, 0, 2) == EndAction::Drain);
    ASSERT_TRUE(endOfStream(100.0f, 213.0f, 0, 2) == EndAction::Reopen);
    ASSERT_TRUE(endOfStream(100.0f, 213.0f, 1, 2) == EndAction::Reopen);
    ASSERT_TRUE(endOfStream(100.0f, 213.0f, 2, 2) == EndAction::Fail);
}
