#pragma once
#ifdef ARDUINO
#include <Arduino.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <string>
#include <vector>
#include <functional>
#include <atomic>
#include <memory>
#include <mutex>
#include "player/source.h"
#include "player/ptav.h"
#include "player/avclock.h"
#include "player/player_core.h"
#include "player/hud.h"
#include "net/models.h"
#include "net/api.h"
#include "core/app.h"
#include "hal/audio_out.h"
#include "hal/display.h"
#include "player/stateicon.h"

class JPEGDEC;

namespace player {

enum class PlayerState { Idle, Loading, Buffering, Playing, Paused, Ended, Error };
enum class PlayerMode { Video, AudioOnly };

// Overlays drawn over the picture: the caption line, the player menu, and the large pause/play icon.
// The UI task renders each one into a sprite of the back buffer's pixel format and hands it over with
// Player::setOverlay(); the video task copies its rows into the picture band by band, after the JPEG
// decode of those rows (sendBand in player.cpp). Nothing is rendered on the video task.
struct OverlayLayer {
    std::unique_ptr<lgfx::LGFX_Sprite> spr;   // null: nothing to draw
    int x = 0, y = 0, w = 0, h = 0;           // LCD position and size
    bool keyed = false;                       // a pixel of 0 (black) is transparent: the picture shows through
};
enum class Overlay : int { Caption = 0, Menu = 1, Flash = 2, kCount = 3 };

// The small state icon for a player state (see player/stateicon.h).
inline stateicon::Kind iconOf(PlayerState s) {
    switch (s) {
        case PlayerState::Playing:   return stateicon::Kind::Play;
        case PlayerState::Paused:    return stateicon::Kind::Pause;
        case PlayerState::Buffering: return stateicon::Kind::Buffering;
        case PlayerState::Ended:     return stateicon::Kind::Ended;
        case PlayerState::Error:     return stateicon::Kind::Error;
        default:                     return stateicon::Kind::None;
    }
}

struct PlayerStats {
    uint32_t framesShown = 0;
    uint32_t framesDropped = 0;   // superseded by a newer due frame, or refused by the ring
    float kbps = 0;
    uint32_t underruns = 0;
    int avOffsetMs = 0;
    uint32_t decodeMsLast = 0;    // JPEG decode itself, without panel transfers
    uint32_t decodeMsMax = 0;
    uint32_t pushMsLast = 0;      // panel DMA issued and awaited during the frame
    uint32_t pushMsMax = 0;
    int requestedFps = 10;
    int stepDowns = 0;
    int64_t leadMs = 0;           // how far the stream is ahead of the clock
    size_t ringBytes = 0;         // compressed video held in the ring
};

// One playback session (one successful or attempted open()). Its tasks share this object;
// a new session gets a new one. A task that is still inside a blocking call when stop()
// gives up keeps its own reference and sees stop set, so it never acts on the next session.
struct PlaybackSession {
    std::atomic<bool> stop{false};
    std::atomic<int> running{0};   // tasks of this session that have not exited yet
};

// Player: one stream at a time, three tasks while playing.
//   av_net   (core 0) reads the PTAV stream, fills the audio ring and the video ring.
//            It owns the byte source, and runs the buffering state machine on every pass.
//   av_audio (core 1) owns the I2S output: it starts the output, writes PCM and advances
//            the audio clock.
//   av_video (core 1) shows the newest frame that is due, straight into the sprite,
//            and sends the sprite rows to the panel by DMA (see DESIGN.md §5).
// Stacks: av_audio and av_net are on internal RAM (av_net runs TLS for a session reopen;
// av_audio must never sit on a stack that a flash operation can make unusable). av_video
// is on PSRAM, which saves 16 KB of internal RAM for the TLS handshakes. Read the rule below
// before adding any call to a task.
//
// Screen ownership (watch info page, comments, any other screen):
//   setVideoVisible(true)  the video owns the back buffer: App::setExclusiveDisplay(true);
//                          the picture is redrawn at the current clock, HUD included.
//   setVideoVisible(false) the stream keeps running and audio keeps playing; video is
//                          discarded; the video task stops touching the back buffer
//                          before this returns; App::setExclusiveDisplay(false) hands
//                          the screen back to the UI.
//   Neither call restarts the stream. Call them from the UI task only.
//   watch.cpp should use setVideoVisible() for the player's screen instead of calling
//   App::setExclusiveDisplay() itself.
//
// ---- The rule for the player's tasks: no flash, no SD, no settings in av_video ------------
// av_video has a PSRAM stack. A flash operation (NVS and Preferences, LittleFS, OTA,
// esp_partition, and everything in settings:: and storage::) disables the caches, and the
// IDF asserts when the calling task's stack is in PSRAM (spi_flash_disable_interrupts_
// caches_and_other_cpu, esp_task_stack_is_sane_cache_disabled). Board, 2026-11-21: the
// audio task read the volume with settings::volume(), and the board rebooted after each
// playback start.
//   - No code reachable from av_video touches flash or SD: the HUD, the frame decode, the
//     drawing, the overlays, the logging. LOGx goes to Serial, which is fine from any task.
//   - Values a task needs are Player members. The volume is volume(): an atomic that the
//     UI sets with setVolume() and that open() fills from the settings.
//   - av_net (internal stack) may read the settings: it runs the reopen path.
//   - av_audio (internal stack) should not touch flash either: a flash write stalls every
//     task (the caches are off), and the PCM output must not stall with it.
// ------------------------------------------------------------------------------------------
class Player {
public:
    static Player& instance();
    void init();

    // Starts playback. Idempotent: while the same video is already active in the same
    // mode (Loading, Buffering, Playing, Paused) the call changes nothing -- no reconnect,
    // no restart. Check isActiveFor() first to skip play() requests as well. A different
    // mode or frame rate needs stop() first (the stream is then requested again).
    // fps 0 takes the frame rate from the settings. Returns false when the session could not
    // start (no memory for its tasks, or the previous session is still shutting down); the
    // state is then Error.
    bool open(const std::string& videoId, const pt::net::PlayInfo& info, float startSec, PlayerMode mode,
              int fps = 0);
    bool isActiveFor(const std::string& videoId, PlayerMode mode = PlayerMode::Video) const;
    // The video of the current or last open() (empty before the first one).
    std::string currentVideoId() const { std::lock_guard<std::mutex> lk(mtx_); return videoId_; }
    void pause();
    void resume();
    void toggle();
    void seekTo(float sec);
    void seekBy(float sec);
    void stop();
    // Shows the HUD bands for 3 s (pause, seek and resume do this themselves).
    void wakeHud();

    // Screen ownership, see the class comment.
    void setVideoVisible(bool visible);
    bool videoVisible() const;

    // Overlay over the picture (UI task only). spr null clears the layer. While the picture is
    // not moving (paused, buffering) the picture is sent again so the layer shows at once.
    void setOverlay(Overlay which, std::unique_ptr<lgfx::LGFX_Sprite> spr, int x, int y, int w, int h,
                    bool keyed = false);

    // Output volume 0..100. The UI sets it (watch and settings screens, open()); the video
    // task reads it for the HUD. Never read the settings on a task (see the rule above).
    void setVolume(uint8_t v);
    uint8_t volume() const { return volume_.load(); }

    PlayerState state() const;
    std::string stateMessage() const;
    float positionSec() const;
    float durationSec() const;
    float bufferedSec() const;
    PlayerStats stats() const;

    void setOnEnded(std::function<void()> cb) { onEnded_ = std::move(cb); }
    void setOnError(std::function<void(const std::string&)> cb) { onError_ = std::move(cb); }
    void setOnStateChanged(std::function<void(PlayerState)> cb) { onStateChanged_ = std::move(cb); }

    const std::string& title() const { return title_; }
    const std::string& author() const { return author_; }
    const std::string& thumbnail() const { return thumbnail_; }
    uint16_t* thumbPixels() const { return thumbPixels_; }
    int thumbW() const { return thumbW_; }
    int thumbH() const { return thumbH_; }
    PlayerMode mode() const { return mode_; }
    int videoW() const { return width_; }
    int videoH() const { return height_; }

    // Task bodies. Each receives a reference to its session (see PlaybackSession).
    void _taskNet(std::shared_ptr<PlaybackSession> session);
    void _taskAudio(std::shared_ptr<PlaybackSession> session);
    void _taskVideo(std::shared_ptr<PlaybackSession> session);

private:
#ifndef PODTUBE_SIM
    Player() = default;
    ~Player() = default;
#endif

    // Why the av connection is about to be (re)opened; used only for logging.
    enum class ReopenCause : int { None = 0, ReadEnd, StepDown, SessionExpired, Seek, Stall };
    std::atomic<int> reopenCause_{0};

    void setState(PlayerState s, const std::string& msg = "");
    void setStateOrigin(PlayerState s, const std::string& msg, int origin);
    bool startTasks();
    // Stops the current session and waits up to waitMs for its tasks. Returns true when
    // they have all exited (the byte source is closed by the net task then).
    bool stopTasks(uint32_t waitMs);
    bool spawnTask(TaskFunction_t fn, const char* name, uint32_t stackBytes, UBaseType_t prio,
                   BaseType_t core, bool stackInPsram, const std::shared_ptr<PlaybackSession>& session);
    void openSource(float startSec, bool mayRefresh = true);
    void closeSource();
    void reopenSession(float posSec, bool refresh);
    void renewReopenBudget(float posSec);   // net task: a reopen after 10 s of progress starts a new budget
    void requestReopen(ReopenCause cause, float posSec);
    bool updateBuffering();          // net task: buffering state machine; false once Ended
    void judgeEnd(bool sawEndChunk); // net task: end chunk or EOF -> drain, reopen or fail
    void onHeader(const pt::ptav::Header& h);
    uint8_t* onChunkBegin(pt::ptav::ChunkType t, uint32_t pts, uint32_t len);
    void onChunkEnd();
    void onErrorChunk(const std::string& code, const std::string& msg);

    void pushAudio(const int16_t* s, size_t n);
    size_t popAudio(int16_t* dst, size_t n);
    size_t audioBufferedSamples() const;
    int64_t audioBufferedMs() const;
    void logDiag();

    // ---- video (see player.cpp: frame lock, ring, drawing) ----------------------
    bool ensureVideoMemory();
    bool videoWanted() const;       // parser keeps video payload only while this holds
    bool screenIsOurs() const;      // video owns the back buffer right now
    bool readerAhead();             // net task: stream is far enough ahead; wait
    int framePeriodMs() const;
    void clearVideoRing();          // takes frameMtx_ (no frame in flight afterwards)
    bool drawStep();                // one video step with frameMtx_ held; true if a frame was shown
    void redrawScreen();            // full repaint when the screen changes hands
    void drawOverlays(PlayerState st, bool frameShown);
    bool decodeFrame(const uint8_t* data, size_t len, uint32_t& decodeUs, uint32_t& pushUs);
    // Counts frames of the current 3 s window and steps the fps down when too many were late.
    // Frame-rate policy, one call per playing step (video task): due, late and failed frames of that step.
    void windowStep(uint32_t nowMs, uint32_t due, uint32_t late, uint32_t failed);
    void releaseThumb();            // cancel the thumbnail request, unpin its cache entry

    mutable std::mutex mtx_;
    PlayerState state_ = PlayerState::Idle;
    std::string stateMsg_;
    PlayerMode mode_ = PlayerMode::Video;
    std::string videoId_;
    pt::net::PlayInfo playInfo_;
    std::string title_, author_, thumbnail_;
    float startSec_ = 0.0f;
    float durationSec_ = 0.0f;
    int width_ = 320, height_ = 180, fps_ = 10, sampleRate_ = 22050;
    bool hasVideo_ = true, hasAudio_ = true;
    // Kept in sync with every AvRequest so a reconnect re-requests the same
    // codec instead of silently falling back to the server's PCM default.
    std::string acodec_ = "adpcm";

    // Owned by the av_net task of the current session (set in openSource, closed by the task).
    source::ByteSource* source_ = nullptr;
    bool ownsSource_ = false;
    pt::ptav::Parser parser_;
    pt::avclock::AudioClock clock_;
    pt::avclock::BufferingSM buffering_{};

    std::vector<int16_t> audioRing_;
    size_t audioCap_ = 0;
    size_t audioHead_ = 0;
    size_t audioTail_ = 0;
    size_t audioCount_ = 0;
    mutable std::mutex audioMtx_;
    std::atomic<bool> streamEnded_{false};
    std::atomic<bool> userPaused_{false};
    std::atomic<bool> underrun_{false};
    std::atomic<uint8_t> volume_{60};   // set by setVolume(), read by the HUD (rule above)

    std::shared_ptr<PlaybackSession> session_;   // the current session (null when none)

    std::atomic<bool> hasPendingSeek_{false};
    std::atomic<float> pendingSeekSec_{0};
    std::atomic<bool> reopenRequested_{false};
    std::atomic<float> reopenPos_{0};
    std::atomic<bool> needReopen_{false};
    bool endHandled_ = false;        // net task: the end chunk of this connection was judged
    uint32_t reopenTries_ = 0;       // net task: premature reopens in this session
    static constexpr uint32_t kMaxReopens = 2;

    // Video frames. The ring holds compressed JPEGs in PSRAM, about 5 s of frames.
    // frameMtx_ is the framebuffer lock: the video task holds it for each frame, and
    // setVideoVisible() and any ring reset take it too, so the back buffer never
    // changes hands in the middle of a frame. Lock order: frameMtx_ -> videoMtx_.
    std::mutex frameMtx_;
    mutable std::mutex videoMtx_;
    pt::playercore::VideoRing videoRing_;
    uint8_t* ringMem_ = nullptr;
    size_t ringCap_ = 0;
    std::atomic<bool> videoVisible_{true};
    std::atomic<bool> redrawAll_{false};
    // Overlay layers. Written by setOverlay() under frameMtx_; read by the video task under the same lock.
    OverlayLayer overlay_[static_cast<int>(Overlay::kCount)];
    JPEGDEC* jpeg_ = nullptr;            // PSRAM
    // Last shown frame, kept so the picture can come back when the screen is handed
    // back while paused (the ring entry itself is gone once shown).
    uint8_t* lastFrame_ = nullptr;
    size_t lastFrameLen_ = 0;
    bool haveFrame_ = false;             // a frame has been shown since open()
    // Net task only: the ring slot reserved for the chunk being parsed.
    bool pendingVideo_ = false;
    size_t pendingVideoOff_ = 0;
    size_t pendingVideoLen_ = 0;
    uint32_t pendingVideoPts_ = 0;
    // Reused buffers for the audio chunks (no heap churn per chunk).
    std::vector<int16_t> pcm_;
    std::vector<int16_t> adpcmOut_;
    std::vector<int16_t> silence_;       // 256 zero samples
    // Video task only (frameMtx_ held): what is on the screen now.
    hud::Bottom hudBottom_;
    bool haveHudBottom_ = false;
    bool hudTopOn_ = false;
    bool haveHudTop_ = false;
    std::string msgShown_;

    // Frame-rate policy: video task only. connGen_ counts the connections (openSource, net task);
    // the video task restarts the policy's warm-up when it changes, so a reconnect cannot step down.
    pt::playercore::StepDownPolicy stepPolicy_;
    std::atomic<uint32_t> connGen_{0};
    uint32_t seenGen_ = 0xffffffffu;
    uint32_t lastVideoStepMs_ = 0;      // video task: when the last playing step ran (0 = none)
    uint64_t diagFrameBytes_ = 0;       // video task: JPEG bytes of the frames shown in this diag window
    uint32_t diagStalls_ = 0;           // video task: gaps of more than 60 ms between playing steps
    uint32_t diagStallMaxMs_ = 0;

    // Net task: how far the reader has taken the stream, in pts ms (the end of the last complete audio
    // and video chunk). A seamless reconnect resumes there and skips what the rings already hold.
    int64_t audioEndMs_ = 0, videoEndMs_ = 0;
    int64_t skipAudioBeforeMs_ = 0, skipVideoBeforeMs_ = 0;
    bool keepClock_ = false;            // the next header continues the clock (seamless reconnect)
    bool curSkip_ = false;              // the chunk being parsed is already in the rings
    int64_t lastReopenAtMs_ = 0;        // stream position of the last reopen (reopen budget)

    std::vector<uint8_t> curAudioBytes_;
    pt::ptav::ChunkType curChunkType_ = pt::ptav::ChunkType::End;
    uint32_t curChunkPts_ = 0;

    mutable std::mutex statsMtx_;
    PlayerStats stats_;
    // Windowed counters reset by logDiag() every 5 s (the diag line stays
    // small and meaningful). underrunsTotal_ is cumulative for stats().
    uint32_t underruns_ = 0;
    uint32_t underrunsTotal_ = 0;
    uint32_t rebuffers_ = 0;          // Playing -> Buffering while streaming
    uint32_t totalBytes_ = 0;         // bytes read on the current connection
    uint32_t bytesReceived_ = 0;      // bytes in the current 1 s kbps window
    uint32_t lastStatsMs_ = 0;

    // Video counters for the diag window (drained by logDiag()).
    uint32_t diagShown_ = 0, diagLate_ = 0, diagDropped_ = 0, diagRefused_ = 0;
    uint32_t diagFrames_ = 0;
    uint64_t diagDecodeUs_ = 0, diagPushUs_ = 0;
    uint32_t diagDecodeMaxUs_ = 0, diagPushMaxUs_ = 0;

    // Rate-limited diagnostics (once per 5 s while a stream is active).
    uint32_t chunkV_ = 0, chunkA_ = 0, chunkP_ = 0;  // video / audio / other PTAV chunks
    uint32_t lastDiagMs_ = 0;
    std::string sourceScheme_ = "-", sourceHost_ = "-";
    uint32_t refusedLogMs_ = 0;

    uint16_t* thumbPixels_ = nullptr;
    int thumbW_ = 0, thumbH_ = 0;
    uint32_t thumbReqId_ = 0;

    std::function<void()> onEnded_;
    std::function<void(const std::string&)> onError_;
    std::function<void(PlayerState)> onStateChanged_;
};

// Runtime A/B toggle for the video pixel push byte order (VSWAP serial cmd).
// false (default) = native rgb565_t pixels, converted for the sprite and the panel.
// true            = legacy: pixels passed as already swapped (wrong tone).
void setVideoSwap(bool on);
bool videoSwap();

} // namespace player
#endif // ARDUINO
