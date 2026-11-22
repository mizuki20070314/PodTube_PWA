#include "player/player.h"
#ifdef ARDUINO
#include "player/hud.h"
#include "player/jpeg_selftest.h"
#include "core/settings.h"
#include "core/log.h"
#include "core/i18n.h"
#include "core/colours.h"
#include "net/thumbs.h"
#include "net/http.h"
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/idf_additions.h>   // xTaskCreatePinnedToCoreWithCaps (PSRAM task stacks)
#include <JPEGDEC.h>
#include <new>
#if __has_include("player/adpcm.h")
#include "player/adpcm.h"
#elif __has_include("adpcm.h")
#include "adpcm.h"
#endif
#include <cstdio>
#include <cstring>
#include <algorithm>

namespace player {

namespace {

using pt::playercore::VideoRing;

constexpr int kLcdW = board::LCD_W;           // 320
constexpr int kVidY = display::kVideoY;       // 30: picture rows 30..209
constexpr int kVidH = display::kVideoH;       // 180
constexpr int kBottomBandY = display::kBottomBandY;   // 210: HUD rows 210..239
constexpr int kBandH = display::kBandH;               // 30

// The net task never reads more than this far ahead of the playback clock. The
// stream is interleaved by pts, so this bounds the audio ring and the video ring alike.
// (6 s, not 4 s: a seamless reconnect runs while the rings still play out, and the reconnect
// takes a second or two.)
constexpr int64_t kMaxLeadMs = 6000;

// PT_JPEG_INTERNAL=1 (build flag, experiment): the JPEG decoder's state (about 18 KB: MCU and pixel
// buffers, bitstream buffer, tables) in internal RAM instead of PSRAM. Off by default: internal RAM
// is shared with the TLS handshakes. Falls back to PSRAM when the internal block is not available.
#ifndef PT_JPEG_INTERNAL
#define PT_JPEG_INTERNAL 0
#endif
// Compressed video ring in PSRAM (about 5 s of frames at 15 fps and 40 KB each).
constexpr size_t kRingBytes = 3u * 1024u * 1024u;
constexpr size_t kRingMinBytes = 512u * 1024u;
// Copy of the last shown frame, so a paused picture comes back after the screen was used.
constexpr size_t kLastFrameBytes = 64u * 1024u;

constexpr int64_t kPrebufferMs = 1500;   // start playing with this much audio buffered
constexpr int64_t kResumeMs = 1000;      // leave an underrun at this much audio buffered

// setVideoSwap(): true = pixels passed to the sprite and the panel as already swapped.
std::atomic<bool> s_videoSwap{false};

// Per-frame state for the JPEG callback (reached through JPEGDRAW::pUser).
struct FrameDraw {
    int offX = 0, offY = 0;      // placement of the picture inside the video area
    int bands = 0;               // bands in the video area
    int nextBand = 0;            // first band not sent to the panel yet
    uint32_t pushUs = 0;         // time spent issuing and waiting for panel DMA
    bool swapSource = false;     // legacy A/B path (setVideoSwap)
    bool blitSwap = false;       // the decoder writes big-endian RGB565: rows are copied as they are
    const OverlayLayer* overlay = nullptr;   // Player::overlay_ (frameMtx_ is held for the whole frame)
};

// Copies the overlay layers that cover the rows of one band into the sprite. Called after the JPEG
// rows of the band are complete and before the band goes to the panel. Plain memory copies only.
void composeOverlays(const FrameDraw& fd, int lcdY, int rows) {
    if (!fd.overlay) return;
    for (int k = 0; k < static_cast<int>(Overlay::kCount); ++k) {
        const OverlayLayer& l = fd.overlay[k];
        if (!l.spr || l.w <= 0 || l.h <= 0) continue;
        const int top = std::max(l.y, lcdY);
        const int bottom = std::min(l.y + l.h, lcdY + rows);
        if (bottom <= top) continue;
        const uint16_t* px = static_cast<const uint16_t*>(l.spr->getBuffer());
        if (!px) continue;
        if (l.keyed) {
            // Keyed: a pixel of 0 is transparent and the picture shows through. The layer has the back
            // buffer's storage format, so the other pixels are copied as they are.
            auto* dst = static_cast<uint16_t*>(display::buffer().getBuffer());
            if (!dst) continue;
            for (int r = top; r < bottom; ++r) {
                const uint16_t* s = px + (size_t)(r - l.y) * (size_t)l.w;
                uint16_t* d = dst + (size_t)r * (size_t)board::LCD_W + (size_t)l.x;
                for (int i = 0; i < l.w; ++i) {
                    if (s[i] != 0) d[i] = s[i];
                }
            }
            continue;
        }
        display::videoBlitSwap(l.x, top, l.w, bottom - top, px + (size_t)(top - l.y) * (size_t)l.w, l.w);
    }
}

// Sends one band of the video area to the panel by DMA (waits for the previous one).
void sendBand(FrameDraw& fd, int band) {
    const int lcdY = kVidY + pt::playercore::bandFirstRow(band);
    const int rows = pt::playercore::bandRowCount(band, kVidH);
    composeOverlays(fd, lcdY, rows);
    const uint32_t t0 = (uint32_t)micros();
    display::videoPushRows(lcdY, rows);
    fd.pushUs += (uint32_t)micros() - t0;
}

// JPEGDEC draw callback: writes each block into the sprite. Blocks arrive top to
// bottom, so once a block starts below a band, that band is complete and goes out.
int drawBlockCb(JPEGDRAW* d) {
    FrameDraw& fd = *static_cast<FrameDraw*>(d->pUser);
    const int ry = fd.offY + d->y;                 // row inside the video area
    while (fd.nextBand < fd.bands) {
        const int end = pt::playercore::bandFirstRow(fd.nextBand) +
                        pt::playercore::bandRowCount(fd.nextBand, kVidH);
        if (end > ry) break;
        sendBand(fd, fd.nextBand);
        fd.nextBand++;
    }
    const int sx = fd.offX + d->x;
    const int sy = kVidY + ry;
    if (fd.blitSwap) {
        // Big-endian output is the sprite's own storage: copy the visible part of the block
        // (rows iWidth apart, iWidthUsed pixels each) and clip it to the video area.
        int w = d->iWidthUsed, h = d->iHeight;
        if (sx + w > kLcdW) w = kLcdW - sx;
        if (sy + h > kVidY + kVidH) h = kVidY + kVidH - sy;
        if (w > 0 && h > 0) display::videoBlitSwap(sx, sy, w, h, d->pPixels, d->iWidth);
        return 1;
    }
    pt::playercore::putJpegBlock(sx, sy, d->iWidth, d->iHeight, d->iWidthUsed, d->pPixels,
        [&fd](int x, int y, int w, int h, const uint16_t* px) {
            display::videoDraw(x, y, w, h, px, fd.swapSource);
        });
    return 1;
}

} // namespace

void setVideoSwap(bool on) { s_videoSwap.store(on); }
bool videoSwap() { return s_videoSwap.load(); }

Player& Player::instance() {
    static Player p;
    return p;
}

void Player::init() {
    buffering_.reset();
#if defined(JPEG_SELFTEST) && JPEG_SELFTEST
    jpegSelfTest();   // board check of the colour converter and the picture (test builds only)
#endif
}

// The task entry points. spawnTask() passes each task a reference to its session (a
// heap-allocated shared_ptr); it is taken here, and released before the task deletes itself.
static std::shared_ptr<PlaybackSession> takeSession(void* pv) {
    auto* holder = static_cast<std::shared_ptr<PlaybackSession>*>(pv);
    std::shared_ptr<PlaybackSession> s = *holder;
    delete holder;
    return s;
}
static void netTaskTramp(void* pv) {
    {
        std::shared_ptr<PlaybackSession> s = takeSession(pv);
        Player::instance()._taskNet(s);
        s->running--;
    }
    vTaskDelete(nullptr);
}
static void audioTaskTramp(void* pv) {
    {
        std::shared_ptr<PlaybackSession> s = takeSession(pv);
        Player::instance()._taskAudio(s);
        s->running--;
    }
    vTaskDelete(nullptr);
}
static void videoTaskTramp(void* pv) {
    {
        std::shared_ptr<PlaybackSession> s = takeSession(pv);
        Player::instance()._taskVideo(s);
        s->running--;
    }
    vTaskDelete(nullptr);
}


// Numeric values mirror Player::ReopenCause (kept private in the header).
static const char* reopenCauseName(int c) {
    switch (c) {
        case 1: return "read-end";
        case 2: return "step-down";
        case 3: return "session-expired";
        case 4: return "seek";
        case 5: return "stall";
        default: return "unknown";
    }
}

static const char* stateName(PlayerState s) {
    switch (s) {
        case PlayerState::Idle:      return "Idle";
        case PlayerState::Loading:   return "Loading";
        case PlayerState::Buffering: return "Buffering";
        case PlayerState::Playing:   return "Playing";
        case PlayerState::Paused:    return "Paused";
        case PlayerState::Ended:     return "Ended";
        case PlayerState::Error:     return "Error";
    }
    return "?";
}

// Per-player-task stack headroom, sampled once a minute while playing. Each
// task passes its own function-local static timer so the three report
// independently.
static void logPlayerStackHwmOnce_(const char* tag, unsigned long& last) {
    unsigned long now = millis();
    if (now - last < 60000) return;
    last = now;
    UBaseType_t words = uxTaskGetStackHighWaterMark(NULL);
    LOGI("%s: stack high-water-mark %u words (%u bytes free)",
         tag, (unsigned)words, (unsigned)(words * sizeof(StackType_t)));
}

// origin: 0 = the net task (its Playing and Buffering are ignored while the user has
// paused), 1 = pause(), 2 = resume(). The pause flag and the state change together under
// mtx_, so a Playing from the net task can never land after a Paused.
void Player::setStateOrigin(PlayerState s, const std::string& msg, int origin) {
    PlayerState old;
    bool changed = false;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        if (origin == 0 && userPaused_.load() &&
            (s == PlayerState::Playing || s == PlayerState::Buffering)) {
            return;
        }
        if (origin == 1) userPaused_ = true;
        if (origin == 2) userPaused_ = false;
        old = state_;
        if (old == s && stateMsg_ == msg) return;   // nothing new: no log, no notification
        changed = old != s;
        state_ = s;
        stateMsg_ = msg;
        // A Playing -> Buffering transition without an audio underrun is a
        // network rebuffer. Underruns are counted separately in the net task.
        if (old == PlayerState::Playing && s == PlayerState::Buffering && !underrun_.load()) {
            rebuffers_++;
        }
    }
    if (!changed) return;
    LOGI("player: state %s -> %s (%s)", stateName(old), stateName(s),
         msg.empty() ? "-" : msg.c_str());
    if (g_app) {
        PlayerState cs = s;
        g_app->post([this, cs]() {
            if (onStateChanged_) onStateChanged_(cs);
        });
    }
}

void Player::setState(PlayerState s, const std::string& msg) { setStateOrigin(s, msg, 0); }

PlayerState Player::state() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return state_;
}
std::string Player::stateMessage() const {
    std::lock_guard<std::mutex> lk(mtx_);
    return stateMsg_;
}

float Player::positionSec() const {
    int64_t ms = clock_.nowMs();
    return ms / 1000.0f;
}
float Player::durationSec() const { return durationSec_; }
float Player::bufferedSec() const {
    if (sampleRate_ <= 0) return 0;
    return (float)audioBufferedSamples() / (float)sampleRate_;
}
PlayerStats Player::stats() const {
    PlayerStats s;
    {
        std::lock_guard<std::mutex> lk(statsMtx_);
        s = stats_;
    }
    s.requestedFps = fps_;
    {
        std::lock_guard<std::mutex> lk(videoMtx_);
        s.ringBytes = videoRing_.bytes();
    }
    return s;
}

bool Player::isActiveFor(const std::string& videoId, PlayerMode mode) const {
    std::lock_guard<std::mutex> lk(mtx_);
    if (videoId_ != videoId || mode_ != mode) return false;
    switch (state_) {
        case PlayerState::Loading:
        case PlayerState::Buffering:
        case PlayerState::Playing:
        case PlayerState::Paused:
            return true;
        default:
            return false;
    }
}

bool Player::open(const std::string& videoId, const pt::net::PlayInfo& info, float startSec, PlayerMode mode,
                  int fps) {
    // The same video already streaming: keep the connection, the audio and the picture.
    // Screens call open() again when they are re-entered (for example after the info
    // page or comments); that must not reconnect.
    if (isActiveFor(videoId, mode)) {
        LOGI("player: open %s ignored (already active, stream kept)", videoId.c_str());
        return true;
    }
    stop();
    if (session_ && session_->running.load() > 0) {
        // The previous session's tasks are still inside a blocking call. Starting over
        // them would share the ring, the source and the clock with them.
        LOGW("player: previous session still stopping, open refused");
        setState(PlayerState::Error, "playback still stopping, try again");
        return false;
    }

    videoId_ = videoId;
    playInfo_ = info;
    title_ = info.title;
    author_ = info.author;
    thumbnail_ = info.thumbnail;
    mode_ = mode;
    startSec_ = startSec;
    durationSec_ = (float)info.duration;

    fps_ = fps > 0 ? fps : settings::videoFps();
    if (fps_ < 1) fps_ = 10;
    sampleRate_ = settings::audioRate();
    if (sampleRate_ <= 0) sampleRate_ = 22050;
    width_ = settings::videoW();
    height_ = settings::videoH();
    if (width_ <= 0) width_ = 320;
    if (height_ <= 0) height_ = 180;
    setVolume(settings::volume());   // UI thread: the tasks only read the atomic

    audioCap_ = (size_t)sampleRate_ * 8;
    audioRing_.assign(audioCap_, 0);
    audioHead_ = audioTail_ = audioCount_ = 0;
    if (silence_.size() != 256) silence_.assign(256, 0);

    {
        std::lock_guard<std::mutex> fb(frameMtx_);
        std::lock_guard<std::mutex> vq(videoMtx_);
        if (mode_ == PlayerMode::Video && ensureVideoMemory()) {
            videoRing_.attach(ringMem_, ringCap_);
        } else {
            videoRing_.attach(nullptr, 0);
        }
    }
    haveFrame_ = false;
    msgShown_.clear();
    lastFrameLen_ = 0;
    haveHudBottom_ = false;
    haveHudTop_ = false;
    videoVisible_ = true;
    redrawAll_ = true;

    streamEnded_ = false;
    userPaused_ = false;
    underrun_ = false;
    hasPendingSeek_ = false;
    reopenRequested_ = false;
    needReopen_ = false;
    pendingVideo_ = false;
    endHandled_ = false;
    reopenTries_ = 0;
    {
        std::lock_guard<std::mutex> lk(statsMtx_);
        stats_ = PlayerStats();
    }
    stepPolicy_.resetSession();
    seenGen_ = 0xffffffffu;           // the first playing step of the session restarts the policy
    lastVideoStepMs_ = 0;
    diagFrameBytes_ = 0;
    diagStalls_ = diagStallMaxMs_ = 0;
    audioEndMs_ = videoEndMs_ = 0;
    skipAudioBeforeMs_ = skipVideoBeforeMs_ = 0;
    keepClock_ = false;
    curSkip_ = false;
    lastReopenAtMs_ = 0;
    underruns_ = 0;
    underrunsTotal_ = 0;
    rebuffers_ = 0;
    totalBytes_ = 0;
    bytesReceived_ = 0;
    lastStatsMs_ = millis();
    chunkV_ = chunkA_ = chunkP_ = 0;
    lastDiagMs_ = millis();
    diagShown_ = diagLate_ = diagDropped_ = diagRefused_ = 0;
    diagFrames_ = 0;
    diagDecodeUs_ = diagPushUs_ = 0;
    diagDecodeMaxUs_ = diagPushMaxUs_ = 0;
    refusedLogMs_ = 0;
    reopenCause_ = (int)ReopenCause::None;
    acodec_ = "adpcm";
    sourceScheme_ = "-";
    sourceHost_ = "-";

    buffering_ = pt::avclock::BufferingSM(pt::avclock::BufferingSM::Config{(int)kPrebufferMs, (int)kResumeMs, 0});
    buffering_.reset();

    // Thumbnail pixels belong to the net::thumbs cache: they are held only while pinned
    // and are never freed here (that double-freed the cache's memory).
    releaseThumb();
    if (mode_ == PlayerMode::AudioOnly && !thumbnail_.empty()) {
        thumbReqId_ = net::thumbs::request(thumbnail_, 320, 180, [this](uint32_t id, uint16_t* px, int w, int h) {
            if (id != thumbReqId_) return;   // an earlier open asked for this one
            releaseThumb();
            if (px) {
                net::thumbs::pin(px);
                thumbPixels_ = px;
                thumbW_ = w; thumbH_ = h;
            }
        });
    }

    hud::init(millis());

    setState(PlayerState::Loading, "loading");
    if (!startTasks()) {
        setState(PlayerState::Error, "not enough memory for playback");
        return false;
    }
    return true;
}

// Creates the tasks of a new session: av_net on internal RAM (TLS runs on its stack), av_audio
// and av_video on PSRAM stacks. False when a task could not be created (the others are stopped).
bool Player::startTasks() {
    session_ = std::make_shared<PlaybackSession>();
    const std::shared_ptr<PlaybackSession> s = session_;
    // av_audio first, on internal RAM (8 KB; a flash operation cannot stall it through a PSRAM
    // stack), then av_net (internal: TLS). Only av_video has a PSRAM stack: see the rule in player.h.
    bool ok = spawnTask(audioTaskTramp, "av_audio", 8192, 5, 1, false, s);
    if (ok) ok = spawnTask(netTaskTramp, "av_net", 16384, 2, 0, false, s);
    if (ok && mode_ == PlayerMode::Video) ok = spawnTask(videoTaskTramp, "av_video", 16384, 3, 1, true, s);
    if (!ok) {
        stopTasks(3000);
        return false;
    }
    LOGI("player: tasks started (%s), internal largest %u bytes, psram largest %u bytes",
         mode_ == PlayerMode::Video ? "net, audio, video" : "net, audio",
         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
         (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
    return true;
}

// Asks the current session's tasks to stop and waits up to waitMs for them. True when they
// have all exited. Otherwise the session is kept, and open() refuses to start over it.
bool Player::stopTasks(uint32_t waitMs) {
    if (!session_) return true;
    session_->stop = true;
    const uint32_t start = millis();
    while (session_->running.load() > 0 && millis() - start < waitMs) {
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    if (session_->running.load() > 0) {
        LOGW("player: %d task(s) still running after stop", session_->running.load());
        return false;
    }
    session_.reset();
    return true;
}

bool Player::spawnTask(TaskFunction_t fn, const char* name, uint32_t stackBytes, UBaseType_t prio,
                       BaseType_t core, bool stackInPsram, const std::shared_ptr<PlaybackSession>& session) {
    // A failed create is usually a short shortage of internal RAM: try a few more times.
    for (int attempt = 1; attempt <= 3; attempt++) {
        auto* holder = new std::shared_ptr<PlaybackSession>(session);
        session->running++;
        TaskHandle_t handle = nullptr;
        BaseType_t ok = pdFAIL;
        if (stackInPsram) {
            ok = xTaskCreatePinnedToCoreWithCaps(fn, name, stackBytes, holder, prio, &handle, core,
                                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        } else {
            ok = xTaskCreatePinnedToCore(fn, name, stackBytes, holder, prio, &handle, core);
        }
        if (ok == pdPASS) return true;
        session->running--;
        delete holder;
        LOGW("player: cannot create %s (try %d/3, internal largest %u, psram largest %u)", name, attempt,
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_SPIRAM));
        vTaskDelay(pdMS_TO_TICKS(150));
    }
    LOGE("player: task %s was not created", name);
    return false;
}


// Gives up the thumbnail picture: cancels its request and unpins the cache entry.
void Player::releaseThumb() {
    if (thumbReqId_) { net::thumbs::cancel(thumbReqId_); thumbReqId_ = 0; }
    if (thumbPixels_) { net::thumbs::unpin(thumbPixels_); thumbPixels_ = nullptr; }
    thumbW_ = thumbH_ = 0;
}

void Player::stop() {
    stopTasks(3000);
    releaseThumb();
    setState(PlayerState::Idle, "");
    if (g_app && mode_ == PlayerMode::Video) {
        g_app->setExclusiveDisplay(false);
    }
}

void Player::wakeHud() {
    hud::show(millis());
}

void Player::pause() {
    setStateOrigin(PlayerState::Paused, "paused", 1);
    clock_.setPaused(true);
    wakeHud();
}

void Player::resume() {
    // The net task moves the state on: its buffering state machine runs on every pass, so
    // a full audio ring cannot hold the state at Buffering (the old deadlock).
    underrun_ = false;
    setStateOrigin(PlayerState::Buffering, "buffering", 2);
    wakeHud();
}
void Player::toggle() {
    if (state() == PlayerState::Paused) resume(); else pause();
}

void Player::seekTo(float sec) {
    if (sec < 0) sec = 0;
    if (durationSec_ > 0 && sec > durationSec_) sec = durationSec_;
    userPaused_ = false;
    underrun_ = false;
    hasPendingSeek_ = true;
    pendingSeekSec_ = sec;
    {
        std::lock_guard<std::mutex> lk(audioMtx_);
        audioHead_ = audioTail_ = audioCount_ = 0;
    }
    clearVideoRing();
    setState(PlayerState::Buffering, "buffering");
    wakeHud();
}
void Player::seekBy(float sec) { seekTo(positionSec() + sec); }

void Player::setVideoVisible(bool visible) {
    if (mode_ != PlayerMode::Video) return;
    // A frame in flight finishes (its DMA too) before the screen changes hands.
    std::lock_guard<std::mutex> fb(frameMtx_);
    videoVisible_ = visible;
    if (visible) {
        redrawAll_ = true;
        hud::show(millis());
    }
    if (g_app) g_app->setExclusiveDisplay(visible);
}

bool Player::videoVisible() const { return videoVisible_.load(); }

// UI task. The frame lock is taken so the video task never composes a half-replaced layer. The old
// sprite is freed after the lock is released (its memory is no longer read by anyone).
void Player::setOverlay(Overlay which, std::unique_ptr<lgfx::LGFX_Sprite> spr, int x, int y, int w, int h,
                        bool keyed) {
    const int k = static_cast<int>(which);
    if (k < 0 || k >= static_cast<int>(Overlay::kCount)) return;
    const bool on = spr != nullptr;   // read before the sprite is moved into the layer
    std::unique_ptr<lgfx::LGFX_Sprite> old;
    {
        std::lock_guard<std::mutex> fb(frameMtx_);
        OverlayLayer& l = overlay_[k];
        old = std::move(l.spr);
        l.spr = std::move(spr);
        l.x = x; l.y = y;
        l.w = l.spr ? w : 0;
        l.h = l.spr ? h : 0;
        l.keyed = keyed && l.spr != nullptr;
        // A picture that does not move (paused, buffering) is not drawn again by the next frame.
        if (state() != PlayerState::Playing) redrawAll_ = true;
    }
    if (which == Overlay::Flash) {
        LOGI("player: large icon layer %s (state %s, %dx%d at %d,%d)", on ? "on" : "off",
             stateName(state()), w, h, x, y);
    }
}

// Called from the UI task only (the screens and open()). The output gain is a plain byte in
// audio_out, which the audio task reads inside write(): no settings are read on a task.
void Player::setVolume(uint8_t v) {
    if (v > 100) v = 100;
    volume_.store(v);
    audio_out::setVolume(v);
}

// mayRefresh: a 410 (the session has expired) may be answered with a new /play, once. The second
// 410 is an error, so the reopen cannot loop.
void Player::openSource(float startSec, bool mayRefresh) {
    connGen_.fetch_add(1);   // the video task restarts the step-down warm-up when a connection starts
    if (source_) { source_->close(); if (ownsSource_) delete source_; source_ = nullptr; ownsSource_ = false; }
    totalBytes_ = 0; // per-connection byte count for the reopen diagnostic

    bool isFile = playInfo_.sid.empty();
    if (isFile) {
        auto* fs = new source::FileAvSource();
        std::string err;
        if (!fs->open(videoId_, startSec, err)) {
            setState(PlayerState::Error, err);
            delete fs;
            return;
        }
        sourceScheme_ = "file";
        sourceHost_ = "-";
        source_ = fs; ownsSource_ = true;
    } else {
        auto* hs = new source::HttpAvSource();
        source::AvRequest req;
        req.sid = playInfo_.sid;
        req.startSec = startSec;
        req.w = width_; req.h = height_; req.fps = fps_;
        req.q = pt::playercore::videoQForFps(fps_, settings::videoQ());   // q=10 cap from 24 fps up
        req.rate = sampleRate_;
        req.video = (mode_ == PlayerMode::Video);
        req.audio = true;
        req.acodec = acodec_; // reconnects request the same codec as the first open
        req.baseUrl = settings::baseUrl();
        std::string err;
        if (!hs->open(req, err)) {
            if (hs->sessionExpired()) {
                delete hs;
                if (mayRefresh) {
                    reopenSession(startSec, /*refresh=*/true);
                    return;
                }
                setState(PlayerState::Error, "session expired");
                return;
            }
            setState(PlayerState::Error, err);
            delete hs;
            return;
        }
        sourceScheme_ = hs->scheme();
        sourceHost_ = hs->host();
        source_ = hs; ownsSource_ = true;
    }

    parser_.reset();
    parser_.onHeader = [this](const pt::ptav::Header& h) { onHeader(h); };
    parser_.onChunkBegin = [this](pt::ptav::ChunkType t, uint32_t pts, uint32_t len) -> uint8_t* {
        return onChunkBegin(t, pts, len);
    };
    parser_.onChunkEnd = [this]() { onChunkEnd(); };
    parser_.onError = [this](const std::string& code, const std::string& msg) { onErrorChunk(code, msg); };

    // A seamless reconnect keeps the clock and the buffering state: the audio the rings still hold
    // plays on, and the new stream continues after it (see _taskNet).
    if (!keepClock_) {
        clock_.reset((uint32_t)(startSec * 1000.0f), sampleRate_, (int)audio_out::dmaDepthSamples());
        buffering_.reset();
    }
    streamEnded_ = false;
    endHandled_ = false;
    startSec_ = startSec;
}

// Reconnects the av stream at posSec. The session id is reused: the stream endpoint answers for it.
// /play (a new resolve on the server, a round trip the rings have to bridge) runs only when refresh
// is set, that is when the session has expired.
void Player::reopenSession(float posSec, bool refresh) {
    if (refresh && !videoId_.empty() && !playInfo_.sid.empty()) {
        pt::net::PlayInfo newInfo;
        pt::net::ApiError ae;
        if (net::Api::playBlocking(videoId_, newInfo, ae)) {
            playInfo_ = newInfo;
            if (!newInfo.title.empty()) title_ = newInfo.title;
            if (!newInfo.author.empty()) author_ = newInfo.author;
        } else {
            if (!ae.message.empty()) LOGW("reopen play failed: %s", ae.message.c_str());
        }
    }
    openSource(posSec, /*mayRefresh=*/!refresh);
}

void Player::onHeader(const pt::ptav::Header& h) {
    width_ = h.width > 0 ? h.width : width_;
    height_ = h.height > 0 ? h.height : height_;
    if (h.fps > 0) fps_ = h.fps;
    if (h.sampleRate > 0) sampleRate_ = h.sampleRate;
    hasVideo_ = (h.flags & 1) != 0;
    hasAudio_ = (h.flags & 2) != 0;
    durationSec_ = h.durationMs > 0 ? h.durationMs / 1000.0f : durationSec_;
    if (audioRing_.size() != (size_t)sampleRate_ * 8) {
        audioCap_ = (size_t)sampleRate_ * 8;
        std::lock_guard<std::mutex> lk(audioMtx_);
        audioRing_.assign(audioCap_, 0);
        audioHead_ = audioTail_ = audioCount_ = 0;
    }
    if (!keepClock_) clock_.reset(h.startPositionMs, sampleRate_, (int)audio_out::dmaDepthSamples());
    keepClock_ = false;   // the header of the connection has been taken
}

uint8_t* Player::onChunkBegin(pt::ptav::ChunkType t, uint32_t pts, uint32_t len) {
    curChunkType_ = t;
    curChunkPts_ = pts;
    pendingVideo_ = false;
    curSkip_ = false;
    if (t == pt::ptav::ChunkType::Video) chunkV_++;
    else if (t == pt::ptav::ChunkType::Audio || t == pt::ptav::ChunkType::AudioAdpcm) chunkA_++;
    else chunkP_++;  // header / end / error / other

    if (t == pt::ptav::ChunkType::Video) {
        // After a seamless reconnect the new stream starts a little before the reader's position: a
        // frame the rings already hold is skipped (its payload is never copied).
        if ((int64_t)pts < skipVideoBeforeMs_) { curSkip_ = true; return nullptr; }
        // Hidden or without a ring: the payload is skipped, never copied.
        if (len == 0 || !videoWanted()) return nullptr;
        size_t off = 0;
        uint8_t* dst = nullptr;
        bool room = false;
        {
            std::lock_guard<std::mutex> lk(videoMtx_);
            room = videoRing_.reserve(len, off);
            if (room) dst = videoRing_.ptr(off);
        }
        if (!room) {
            // The ring is full: this frame is refused (the older ones stay, in order).
            // Audio is not affected; the picture simply skips this frame.
            {
                std::lock_guard<std::mutex> lk(statsMtx_);
                diagRefused_++;
            }
            const uint32_t now = millis();
            if (now - refusedLogMs_ >= 5000) {
                refusedLogMs_ = now;
                LOGW("player: video ring full, frame %u (%u bytes) refused", (unsigned)pts, (unsigned)len);
            }
            return nullptr;
        }
        pendingVideo_ = true;
        pendingVideoOff_ = off;
        pendingVideoLen_ = len;
        pendingVideoPts_ = pts;
        return dst;
    }
    if (t == pt::ptav::ChunkType::Audio || t == pt::ptav::ChunkType::AudioAdpcm) {
        // A block that ends before the reader's position is already in the ring: skipped.
        const uint32_t samples = pt::playercore::audioChunkSamples(t == pt::ptav::ChunkType::AudioAdpcm, len);
        if (pt::playercore::audioBlockEndMs((int64_t)pts, samples, sampleRate_) <= skipAudioBeforeMs_) {
            curSkip_ = true;
            return nullptr;
        }
        curAudioBytes_.assign(len, 0);
        return curAudioBytes_.empty() ? nullptr : curAudioBytes_.data();
    }
    if (t == pt::ptav::ChunkType::Error && len > 0) {
        curAudioBytes_.assign(len, 0);
        return curAudioBytes_.data();
    }
    return nullptr;
}

void Player::onChunkEnd() {
    // The read position: the end of every complete chunk, stored or not (the resume point of a seamless
    // reconnect). Audio is measured in its own track (the clock), video in its own.
    if (curChunkType_ == pt::ptav::ChunkType::Video) {
        const int64_t end = (int64_t)curChunkPts_ + framePeriodMs();
        if (end > videoEndMs_) videoEndMs_ = end;
    }
    if (curSkip_) {                    // already in the rings (seamless reconnect): nothing to do
        curSkip_ = false;
        curAudioBytes_.clear();
        return;
    }
    if (curChunkType_ == pt::ptav::ChunkType::Video) {
        if (pendingVideo_) {
            // The payload is complete: publish the frame.
            std::lock_guard<std::mutex> lk(videoMtx_);
            videoRing_.commit(pendingVideoPts_, pendingVideoOff_, pendingVideoLen_);
            pendingVideo_ = false;
        }
    } else if (curChunkType_ == pt::ptav::ChunkType::Audio) {
        const size_t nSamples = curAudioBytes_.size() / 2;
        if (nSamples > 0) {
            // The member buffer keeps its capacity: no heap allocation per audio chunk.
            pcm_.resize(nSamples);
            for (size_t i = 0; i < nSamples; i++) {
                pcm_[i] = (int16_t)(curAudioBytes_[i*2] | (curAudioBytes_[i*2+1] << 8));
            }
            pushAudio(pcm_.data(), nSamples);
            const int64_t end = pt::playercore::audioBlockEndMs((int64_t)curChunkPts_, (uint32_t)nSamples, sampleRate_);
            if (end > audioEndMs_) audioEndMs_ = end;
        }
    } else if (curChunkType_ == pt::ptav::ChunkType::AudioAdpcm) {
        // Decode IMA ADPCM chunk (header: i16 predictor, u8 step index, u8 reserved)
        if (curAudioBytes_.size() >= 4) {
#if __has_include("player/adpcm.h") || __has_include("adpcm.h")
            adpcmOut_.resize((curAudioBytes_.size() - 4) * 2);
            size_t nOut = 0;
            if (pt::adpcm::decodeChunk(curAudioBytes_.data(), curAudioBytes_.size(), adpcmOut_.data(), adpcmOut_.size(), nOut)) {
                if (nOut > 0) {
                    pushAudio(adpcmOut_.data(), nOut);
                    const int64_t end = pt::playercore::audioBlockEndMs((int64_t)curChunkPts_, (uint32_t)nOut, sampleRate_);
                    if (end > audioEndMs_) audioEndMs_ = end;
                }
            }
#endif
        }
    } else if (curChunkType_ == pt::ptav::ChunkType::End) {
        streamEnded_ = true;
    }
    curAudioBytes_.clear();
}

void Player::onErrorChunk(const std::string& code, const std::string& msg) {
    if (code == "botcheck") {
        setState(PlayerState::Error, "YouTube blocks the server's IP (botcheck).");
    } else if (code == "session_expired" || code == "expired") {
        reopenCause_ = (int)ReopenCause::SessionExpired;
        reopenRequested_ = true;
        reopenPos_ = positionSec();
    } else {
        std::string m = msg.empty() ? code : msg;
        setState(PlayerState::Error, m);
        if (g_app) g_app->post([this, m]() { if (onError_) onError_(m); });
    }
}

void Player::pushAudio(const int16_t* s, size_t n) {
    std::lock_guard<std::mutex> lk(audioMtx_);
    for (size_t i = 0; i < n; i++) {
        if (audioCount_ >= audioCap_) {
            // Safety drop. The net task clamps its read size to the ring
            // headroom, so this should be unreachable -- and it is an OVERflow,
            // never an underrun.
            audioTail_ = (audioTail_ + 1) % audioCap_;
            audioCount_--;
        }
        audioRing_[audioHead_] = s[i];
        audioHead_ = (audioHead_ + 1) % audioCap_;
        audioCount_++;
    }
}
size_t Player::popAudio(int16_t* dst, size_t n) {
    std::lock_guard<std::mutex> lk(audioMtx_);
    size_t got = 0;
    for (; got < n && audioCount_ > 0; got++) {
        dst[got] = audioRing_[audioTail_];
        audioTail_ = (audioTail_ + 1) % audioCap_;
        audioCount_--;
    }
    return got;
}
size_t Player::audioBufferedSamples() const {
    std::lock_guard<std::mutex> lk(audioMtx_);
    return audioCount_;
}
int64_t Player::audioBufferedMs() const {
    if (sampleRate_ <= 0) return 0;
    return (int64_t)audioBufferedSamples() * 1000 / sampleRate_;
}

// One INFO line every 5 s while the stream is active. Everything is a
// snapshot: no locks are held while printf runs.
void Player::logDiag() {
    uint32_t now = millis();
    if (now - lastDiagMs_ < 5000) return;
    lastDiagMs_ = now;

    PlayerState st;
    std::string msg;
    uint32_t rebuffersWindow = 0;
    {
        std::lock_guard<std::mutex> lk(mtx_);
        st = state_;
        msg = stateMsg_;
        rebuffersWindow = rebuffers_;
        rebuffers_ = 0; // reset per 5 s window
    }
    uint32_t shown = 0, late = 0, dropped = 0, refused = 0, frames = 0;
    uint64_t decodeUs = 0, pushUs = 0;
    uint32_t decodeMaxUs = 0, pushMaxUs = 0;
    uint64_t frameBytes = 0;
    uint32_t stalls = 0, stallMaxMs = 0;
    {
        std::lock_guard<std::mutex> lk(statsMtx_);
        shown = diagShown_; late = diagLate_; dropped = diagDropped_; refused = diagRefused_;
        frames = diagFrames_;
        decodeUs = diagDecodeUs_; pushUs = diagPushUs_;
        decodeMaxUs = diagDecodeMaxUs_; pushMaxUs = diagPushMaxUs_;
        frameBytes = diagFrameBytes_;
        stalls = diagStalls_; stallMaxMs = diagStallMaxMs_;
        diagShown_ = diagLate_ = diagDropped_ = diagRefused_ = 0;
        diagFrames_ = 0;
        diagDecodeUs_ = diagPushUs_ = 0;
        diagDecodeMaxUs_ = diagPushMaxUs_ = 0;
        diagFrameBytes_ = 0;
        diagStalls_ = diagStallMaxMs_ = 0;
    }
    // Decode time per KB of frame data (tenths of a ms): content-independent comparison of the decoder.
    const uint32_t dpkTenth = frameBytes >= 1024 ? (uint32_t)(decodeUs / 100 * 1024 / frameBytes) : 0;
    size_t vframes = 0, vbytes = 0;
    int64_t videoLead = 0;
    const int64_t clockMs = clock_.nowMs();
    {
        std::lock_guard<std::mutex> lk(videoMtx_);
        vframes = videoRing_.count();
        vbytes = videoRing_.bytes();
        if (!videoRing_.empty()) videoLead = (int64_t)videoRing_.newestPts() - clockMs;
    }
    const int64_t bufferedMs = audioBufferedMs();
    const int64_t lead = std::max(bufferedMs, videoLead);
    const uint32_t underrunsWindow = underruns_;
    underruns_ = 0; // reset per 5 s window

    // chunkP_ counts header/end/error ("other") chunks, NOT ADPCM audio.
    // A= already counts both PCM and ADPCM audio chunks, so label the other
    // counter X= and report the negotiated codec explicitly.
    // aw = samples the audio task wrote since open (the clock counts these), i2s = output
    // running, tasks = session tasks not yet exited.
    // fb = average JPEG bytes per shown frame, dpk = decode ms per KB of frame data (tenths of a ms in
    // the output: dpk=6.2 means 6.2 ms per KB), vstall = gaps of more than 60 ms between playing steps
    // of the video task (count / longest, a flash write or an interrupt stall shows here), ahead = how
    // far the reader is ahead of the clock on the audio track.
    const int64_t aheadMs = audioEndMs_ > 0 ? audioEndMs_ - clockMs : 0;
    LOGI("player: diag state=%s msg=%s src=%s://%s acodec=%s chunks V=%u A=%u X=%u bytes1s=%u "
         "audio=%dms lead=%dms ring=%uKB/%uframes refused=%u "
         "shown=%u late=%u dropped=%u dec=%u/%u push=%u/%u underruns=%u rebuffers=%u "
         "aw=%u i2s=%d tasks=%d pos=%.2f buf=%.2f fps=%d "
         "fb=%u dpk=%u.%u vstall=%u/%ums ahead=%dms",
         stateName(st), msg.empty() ? "-" : msg.c_str(),
         sourceScheme_.c_str(), sourceHost_.c_str(), acodec_.c_str(),
         (unsigned)chunkV_, (unsigned)chunkA_, (unsigned)chunkP_,
         (unsigned)bytesReceived_, (int)bufferedMs,
         (int)lead, (unsigned)(vbytes / 1024), (unsigned)vframes, (unsigned)refused,
         (unsigned)shown, (unsigned)late, (unsigned)dropped,
         (unsigned)(frames ? decodeUs / frames / 1000 : 0), (unsigned)(decodeMaxUs / 1000),
         (unsigned)(frames ? pushUs / frames / 1000 : 0), (unsigned)(pushMaxUs / 1000),
         (unsigned)underrunsWindow, (unsigned)rebuffersWindow,
         (unsigned)clock_.samplesWritten(), (int)audio_out::isRunning(),
         session_ ? (int)session_->running.load() : 0,
         positionSec(), bufferedSec(), fps_,
         (unsigned)(frames ? frameBytes / frames : 0), (unsigned)(dpkTenth / 10), (unsigned)(dpkTenth % 10),
         (unsigned)stalls, (unsigned)stallMaxMs, (int)aheadMs);
}

// ---- Video ----------------------------------------------------------------------

bool Player::ensureVideoMemory() {
    if (!ringMem_) {
        for (size_t cap = kRingBytes; cap >= kRingMinBytes; cap /= 2) {
            ringMem_ = static_cast<uint8_t*>(heap_caps_malloc(cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
            if (ringMem_) { ringCap_ = cap; break; }
        }
        if (!ringMem_) {
            LOGE("player: no PSRAM for the video ring");
            return false;
        }
        LOGI("player: video ring %u KB in PSRAM", (unsigned)(ringCap_ / 1024));
    }
    if (!lastFrame_) {
        lastFrame_ = static_cast<uint8_t*>(heap_caps_malloc(kLastFrameBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (!lastFrame_) LOGW("player: no PSRAM for the last-frame copy (paused picture is lost on redraw)");
    }
    if (!jpeg_) {
        // ~18 KB of JPEGDEC state: PSRAM by default (PT_JPEG_INTERNAL, see the top of this file).
        void* mem = nullptr;
#if PT_JPEG_INTERNAL
        mem = heap_caps_malloc(sizeof(JPEGDEC), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
#endif
        const bool internal = mem != nullptr;
        if (!mem) mem = heap_caps_malloc(sizeof(JPEGDEC), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
        if (mem) jpeg_ = new (mem) JPEGDEC();
        if (!jpeg_) LOGE("player: JPEGDEC alloc failed");
        else LOGI("player: JPEG decoder state in %s", internal ? "internal RAM" : "PSRAM");
    }
    return jpeg_ != nullptr;
}

bool Player::videoWanted() const {
    return mode_ == PlayerMode::Video && videoVisible_.load() && videoRing_.attached();
}

bool Player::screenIsOurs() const {
    return mode_ == PlayerMode::Video && videoVisible_.load() && g_app && g_app->exclusiveDisplay();
}

int Player::framePeriodMs() const {
    return fps_ > 0 ? 1000 / fps_ : 100;
}

bool Player::readerAhead() {
    // Only while the clock runs, and only while there is audio to play: the clock
    // advances as audio is written, so waiting with a thin audio ring could wait forever.
    if (state() != PlayerState::Playing || userPaused_.load() || underrun_.load()) return false;
    if (audioBufferedMs() < kResumeMs) return false;
    const int64_t clock = clock_.nowMs();
    int64_t lead = audioBufferedMs();
    {
        std::lock_guard<std::mutex> lk(videoMtx_);
        if (!videoRing_.empty()) {
            const int64_t videoLead = (int64_t)videoRing_.newestPts() - clock;
            if (videoLead > lead) lead = videoLead;
        }
    }
    {
        std::lock_guard<std::mutex> lk(statsMtx_);
        stats_.leadMs = lead;
    }
    return lead > kMaxLeadMs;
}

void Player::clearVideoRing() {
    std::lock_guard<std::mutex> fb(frameMtx_);   // no frame is being decoded from the ring
    std::lock_guard<std::mutex> vq(videoMtx_);
    videoRing_.clear();
}

// One frame: JPEG blocks go into the sprite as they decode, bands go to the panel
// behind them. Caller holds frameMtx_. Returns true when the picture decoded.
bool Player::decodeFrame(const uint8_t* data, size_t len, uint32_t& decodeUs, uint32_t& pushUs) {
    decodeUs = pushUs = 0;
    if (!jpeg_) return false;
    FrameDraw fd;
    fd.bands = pt::playercore::bandCount(kVidH);
    fd.overlay = overlay_;
    fd.swapSource = s_videoSwap.load();
    // Big-endian output (the sprite's storage) lets the rows be copied unchanged. The legacy
    // A/B path and a sprite that is not swap565 keep the native output and pushImage.
    fd.blitSwap = !fd.swapSource && display::spriteIsSwap();

    display::busLock();
    display::videoBegin();
    display::videoClip(0, kVidY, kLcdW, kVidH);
    const uint32_t t0 = (uint32_t)micros();
    // openRAM() resets the JPEGDEC state, so the pixel type and user pointer are set after it.
    const bool opened = jpeg_->openRAM(const_cast<uint8_t*>(data), (int)len, drawBlockCb);
    bool decoded = false;
    if (opened) {
        jpeg_->setPixelType(fd.blitSwap ? RGB565_BIG_ENDIAN : RGB565_LITTLE_ENDIAN);
        jpeg_->setUserPointer(&fd);
        const int w = jpeg_->getWidth();
        const int h = jpeg_->getHeight();
        fd.offX = w < kLcdW ? (kLcdW - w) / 2 : 0;
        fd.offY = h < kVidH ? (kVidH - h) / 2 : 0;
        if (w != kLcdW || h != kVidH) display::videoClear(0, kVidY, kLcdW, kVidH, colours::BLACK);
        decoded = jpeg_->decode(0, 0, 0) != 0;
        jpeg_->close();
        // The last band, and every band after a damaged frame.
        while (fd.nextBand < fd.bands) {
            sendBand(fd, fd.nextBand);
            fd.nextBand++;
        }
    }
    display::videoUnclip();
    const uint32_t tEnd = (uint32_t)micros();
    display::videoEnd();              // waits for the last DMA before the sprite can change
    const uint32_t tailUs = (uint32_t)micros() - tEnd;   // panel time too: not decode time
    display::busUnlock();
    const uint32_t total = (uint32_t)micros() - t0;
    pushUs = fd.pushUs + tailUs;
    decodeUs = total > pushUs ? total - pushUs : 0;
    return opened && decoded;
}

// Repaints the whole screen after it was handed back to the player: black picture
// area, HUD bands, and the last picture when there is one.
void Player::redrawScreen() {
    const hud::Bottom m = hud::model(*this, millis());
    const PlayerState st = state();
    std::string msg;
    if (st == PlayerState::Error) msg = stateMessage();
    else if (!haveFrame_ && (st == PlayerState::Loading || st == PlayerState::Buffering)) msg = i18n::tr(i18n::K_LOADING);

    display::busLock();
    display::videoBegin();
    display::videoClear(0, 0, kLcdW, board::LCD_H, colours::BLACK);
    hud::drawTop(*this, m.visible);
    hud::drawBottom(*this, m);
    if (!msg.empty()) hud::drawMessage(msg.c_str());
    const bool picture = msg.empty() && haveFrame_ && lastFrame_ != nullptr && lastFrameLen_ > 0;
    if (!picture) {
        display::videoPushRows(0, board::LCD_H);
    }
    display::videoEnd();
    display::busUnlock();

    if (picture) {
        // Re-decode the last picture into the video area (sends its bands itself),
        // then send the HUD bands, which were only drawn so far.
        uint32_t decodeUs = 0, pushUs = 0;
        decodeFrame(lastFrame_, lastFrameLen_, decodeUs, pushUs);
        display::busLock();
        display::videoBegin();
        display::videoPushRows(0, kVidY);
        display::videoPushRows(kBottomBandY, kBandH);
        display::videoEnd();
        display::busUnlock();
    }
    haveHudTop_ = true;
    hudTopOn_ = m.visible;
    haveHudBottom_ = true;
    hudBottom_ = m;
    msgShown_ = msg;
}

void Player::drawOverlays(PlayerState st, bool frameShown) {
    if (frameShown) msgShown_.clear();   // a new picture replaces whatever message was there

    // Message in the picture area: while loading (before the first frame) and on error.
    std::string msg;
    if (st == PlayerState::Error) msg = stateMessage();
    else if (!haveFrame_ && (st == PlayerState::Loading || st == PlayerState::Buffering)) msg = i18n::tr(i18n::K_LOADING);
    if (msg != msgShown_) {
        if (!msg.empty() || !msgShown_.empty()) {
            display::busLock();
            display::videoBegin();
            hud::drawMessage(msg.c_str());
            display::videoPushRows(kVidY, kVidH);
            display::videoEnd();
            display::busUnlock();
        }
        msgShown_ = msg;
    }

    // HUD bands: repainted and re-sent only when they change.
    const hud::Bottom m = hud::model(*this, millis());
    const bool topChanged = !haveHudTop_ || hudTopOn_ != m.visible;
    const bool bottomChanged = !haveHudBottom_ || hudBottom_ != m;
    if (topChanged || bottomChanged) {
        display::busLock();
        display::videoBegin();
        if (topChanged) {
            hud::drawTop(*this, m.visible);
            display::videoPushRows(0, kVidY);
        }
        if (bottomChanged) {
            hud::drawBottom(*this, m);
            display::videoPushRows(kBottomBandY, kBandH);
        }
        display::videoEnd();
        display::busUnlock();
        haveHudTop_ = true;
        hudTopOn_ = m.visible;
        haveHudBottom_ = true;
        hudBottom_ = m;
    }
}

// Frame-rate step-down (video task). The policy judges 5 s windows of frames that came due while
// playing: two bad windows in a row (late or failed frames above 10 % of the due ones) step the rate
// down 30 -> 24 -> 20 -> 15 -> 12 and reopen the stream there. See pt::playercore::StepDownPolicy.
void Player::windowStep(uint32_t nowMs, uint32_t due, uint32_t late, uint32_t failed) {
    const uint32_t gen = connGen_.load();
    if (gen != seenGen_) {            // a new connection: its warm-up starts now, as it plays
        seenGen_ = gen;
        stepPolicy_.restart(nowMs);
    }
    stepPolicy_.recordFrames(nowMs, due, late, failed);
    int newFps = fps_;
    if (!stepPolicy_.evaluate(nowMs, fps_, newFps)) return;
    LOGI("player: step-down to %d fps (late or dropped %u of %u due in the last bad windows) at pos=%.2f -> reopen",
         newFps, (unsigned)stepPolicy_.streakBad(), (unsigned)stepPolicy_.streakDue(), positionSec());
    fps_ = newFps;
    reopenCause_ = (int)ReopenCause::StepDown;
    needReopen_ = true;
    reopenPos_ = positionSec();
    std::lock_guard<std::mutex> lk(statsMtx_);
    stats_.stepDowns = stepPolicy_.stepDownCount();
}

bool Player::drawStep() {
    if (redrawAll_.exchange(false)) {
        redrawScreen();
        return false;
    }
    const PlayerState st = state();
    const bool playing = st == PlayerState::Playing && !userPaused_.load() && !underrun_.load();
    bool shown = false;
    if (playing) {
        // A gap of more than 60 ms between two playing steps means this task did not run (a flash
        // write, an interrupt, a preemption): counted, so the board log shows the stalls on their own.
        const uint32_t nowMs = millis();
        if (lastVideoStepMs_ != 0 && nowMs - lastVideoStepMs_ > 60) {
            std::lock_guard<std::mutex> lk(statsMtx_);
            diagStalls_++;
            if (nowMs - lastVideoStepMs_ > diagStallMaxMs_) diagStallMaxMs_ = nowMs - lastVideoStepMs_;
        }
        lastVideoStepMs_ = nowMs;
        const int64_t clockMs = clock_.nowMs();
        const int period = framePeriodMs();
        VideoRing::Entry cand{};
        bool have = false;
        uint32_t lateDrops = 0;
        {
            std::lock_guard<std::mutex> lk(videoMtx_);
            // Only late frames are dropped: more than one period behind the clock.
            while (!videoRing_.empty() && (int64_t)videoRing_.entry(0).pts + period < clockMs) {
                videoRing_.popFront();
                lateDrops++;
            }
            // Frames are shown in pts order: the oldest one that is due.
            if (!videoRing_.empty() && (int64_t)videoRing_.entry(0).pts <= clockMs) {
                cand = videoRing_.entry(0);
                have = true;
            }
        }
        if (lateDrops) {
            std::lock_guard<std::mutex> lk(statsMtx_);
            stats_.framesDropped += lateDrops;
            diagDropped_ += lateDrops;
            diagLate_ += lateDrops;
        }
        uint32_t failedNow = 0;    // frames that came due and failed to decode in this step
        if (have) {
            // The frame stays in the ring until it is decoded, so the bytes are valid here.
            const uint8_t* data = nullptr;
            {
                std::lock_guard<std::mutex> lk(videoMtx_);
                data = videoRing_.ptr(cand.off);
            }
            if (lastFrame_ && cand.len <= kLastFrameBytes) {
                std::memcpy(lastFrame_, data, cand.len);
                lastFrameLen_ = cand.len;
            } else {
                lastFrameLen_ = 0;   // too large to keep: no stale copy for a redraw
            }
            uint32_t decodeUs = 0, pushUs = 0;
            const bool ok = decodeFrame(data, cand.len, decodeUs, pushUs);
            {
                std::lock_guard<std::mutex> lk(videoMtx_);
                if (!videoRing_.empty() && videoRing_.entry(0).off == cand.off &&
                    videoRing_.entry(0).pts == cand.pts) {
                    videoRing_.popFront();
                }
            }
            if (ok) {
                shown = true;
                haveFrame_ = true;
                const uint32_t dMs = decodeUs / 1000, pMs = pushUs / 1000;
                {
                    std::lock_guard<std::mutex> lk(statsMtx_);
                    stats_.framesShown++;
                    diagFrameBytes_ += cand.len;
                    stats_.decodeMsLast = dMs;
                    if (dMs > stats_.decodeMsMax) stats_.decodeMsMax = dMs;
                    stats_.pushMsLast = pMs;
                    if (pMs > stats_.pushMsMax) stats_.pushMsMax = pMs;
                    diagShown_++;
                    diagFrames_++;
                    diagDecodeUs_ += decodeUs;
                    diagPushUs_ += pushUs;
                    if (decodeUs > diagDecodeMaxUs_) diagDecodeMaxUs_ = decodeUs;
                    if (pushUs > diagPushMaxUs_) diagPushMaxUs_ = pushUs;
                }
            } else {
                LOGW("player: frame at pts %u (%u bytes) did not decode", (unsigned)cand.pts, (unsigned)cand.len);
                failedNow = 1;
                std::lock_guard<std::mutex> lk(statsMtx_);
                stats_.framesDropped++;
                diagDropped_++;
            }
        }
        // Every playing step feeds the frame-rate policy (windows also advance when nothing came due).
        // Due frames: the late ones dropped above and the frame that was shown or failed.
        windowStep(nowMs, lateDrops + (have ? 1u : 0u), lateDrops, failedNow);
    } else {
        lastVideoStepMs_ = 0;   // not playing: the next playing step starts a new gap measurement
    }
    drawOverlays(st, shown);
    return shown;
}

// ---- Tasks ----------------------------------------------------------------------

// Playing with no clock progress for this long: the output is stuck. Reopen, then give up.
static constexpr uint32_t kStallMs = 6000;

// The reader waits for data in reads of 1 s. This many reads in a row without a byte, while the reader
// wants data, count as a cut: a connection that stopped sending but never closed would otherwise leave
// the playback in Buffering forever (the stall watch runs only while playing). 15 s covers a slow
// ffmpeg start after a seek.
static constexpr uint32_t kSilentReadsToCut = 15;

// Asks the net task for a new connection at posSec.
void Player::requestReopen(ReopenCause cause, float posSec) {
    reopenCause_ = (int)cause;
    reopenPos_ = posSec;
    reopenRequested_ = true;
}

void Player::closeSource() {
    if (source_) {
        source_->close();
        if (ownsSource_) delete source_;
        source_ = nullptr;
        ownsSource_ = false;
    }
}

// The end of the stream (net task). An end chunk ('E') or a socket EOF near the end drains
// the buffers; a cut stream reopens at the current position, a bounded number of times.
// Reopens are a budget of consecutive failures: a reopen that comes after 10 s of media progress since
// the last one starts a new budget, so a long video can be cut several times.
void Player::renewReopenBudget(float posSec) {
    const int64_t posMs = (int64_t)(posSec * 1000.0f);
    if (posMs - lastReopenAtMs_ >= 10000) reopenTries_ = 0;
    lastReopenAtMs_ = posMs;
}

void Player::judgeEnd(bool sawEndChunk) {
    endHandled_ = true;
    const float pos = positionSec();
    renewReopenBudget(pos);
    const char* how = sawEndChunk ? "end chunk" : "eof";
    switch (pt::playercore::endOfStream(pos, durationSec_, reopenTries_, kMaxReopens)) {
        case pt::playercore::EndAction::Drain:
            LOGI("player: stream end (%s) at %.2f of %.2f s: playing out the buffers",
                 how, pos, durationSec_);
            streamEnded_ = true;
            break;
        case pt::playercore::EndAction::Reopen:
            reopenTries_++;
            LOGW("player: stream cut (%s) at %.2f of %.2f s: reopen %u/%u", how, pos, durationSec_,
                 (unsigned)reopenTries_, (unsigned)kMaxReopens);
            requestReopen(ReopenCause::ReadEnd, pos);
            break;
        case pt::playercore::EndAction::Fail:
            LOGE("player: stream cut (%s) at %.2f of %.2f s: giving up", how, pos, durationSec_);
            setState(PlayerState::Error, "stream ended early");
            break;
    }
}

// Buffering state machine (net task). It runs on every pass of the net loop, also while
// the reads are paused, so the state follows the audio buffer. False once the stream has
// ended and every buffered sample has played out.
bool Player::updateBuffering() {
    const int bufferedMs = (int)audioBufferedMs();
    const pt::avclock::BufferState prev = buffering_.state();
    const bool changed = buffering_.update(bufferedMs, streamEnded_.load());
    const pt::avclock::BufferState bufState = buffering_.state();
    // Count the transition INTO underrun only (audio ring empty while Playing).
    if (changed && prev == pt::avclock::BufferState::Playing &&
        bufState == pt::avclock::BufferState::Underrun) {
        underruns_++;
        underrunsTotal_++;
        LOGI("player: audio underrun #%u at pos=%.2f", (unsigned)underrunsTotal_, positionSec());
    }
    if (userPaused_.load()) return true;   // pause() and resume() own the state while paused
    if (bufState == pt::avclock::BufferState::Prebuffer || bufState == pt::avclock::BufferState::Idle) {
        setState(PlayerState::Buffering, "buffering");
        clock_.setPaused(true);
    } else if (bufState == pt::avclock::BufferState::Playing) {
        if (underrun_.load() && bufferedMs >= kResumeMs) underrun_ = false;
        if (!underrun_.load()) clock_.setPaused(false);
        setState(PlayerState::Playing, "");
    } else if (bufState == pt::avclock::BufferState::Underrun) {
        underrun_ = true;
        clock_.setPaused(true);
        setState(PlayerState::Buffering, "buffering");
    } else if (bufState == pt::avclock::BufferState::Ended) {
        setState(PlayerState::Ended, "");
        if (g_app) g_app->post([this]() { if (onEnded_) onEnded_(); });
        return false;
    }
    return true;
}

void Player::_taskNet(std::shared_ptr<PlaybackSession> session) {
    PlaybackSession& ses = *session;
    static unsigned long hwmLast = 0;
    openSource(startSec_);
    if (state() == PlayerState::Error) {
        LOGI("player: av_net exit (open failed: %s)", stateMessage().c_str());
        closeSource();
        return;
    }

    // 4 KB read buffer kept OFF the 16 KB av_net stack: PSRAM heap leaves the
    // worker stack free for mbedTLS state used during openSource()/reopen.
    constexpr size_t kReadBufSize = 4096;
    uint8_t* buf = (uint8_t*)heap_caps_malloc(kReadBufSize, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!buf) {
        LOGE("player: av_net read buffer alloc failed");
        setState(PlayerState::Error, "out of memory");
        closeSource();
        return;
    }
    uint32_t lastProgress = millis();   // kbps window
    int64_t lastClock = clock_.nowMs();
    uint32_t lastClockChange = millis();
    uint32_t silentReads = 0;           // consecutive reads without a byte while the reader wants data

    while (!ses.stop.load()) {
        logPlayerStackHwmOnce_("av_net", hwmLast);
        logDiag();
        if (state() == PlayerState::Error) break;

        // handle seek command
        if (hasPendingSeek_.load()) {
            float pos = pendingSeekSec_.load();
            hasPendingSeek_ = false;
            reopenCause_ = (int)ReopenCause::Seek;
            // A seek starts over at the new position: nothing is kept, nothing is skipped.
            keepClock_ = false;
            skipAudioBeforeMs_ = skipVideoBeforeMs_ = 0;
            {
                std::lock_guard<std::mutex> lk(audioMtx_);
                audioHead_ = audioTail_ = audioCount_ = 0;
            }
            clearVideoRing();
            reopenSession(pos, /*refresh=*/false);
            lastClock = clock_.nowMs();
            lastClockChange = millis();
            continue;
        }
        // handle reopen request (session expired / read end / step-down / stall)
        if (reopenRequested_.load() || needReopen_.load()) {
            const int cause = reopenCause_.exchange((int)ReopenCause::None);
            const float pos = reopenPos_.load();
            reopenRequested_ = false;
            needReopen_ = false;
            // A seamless reconnect resumes where the reader stopped (the end of the audio it took from the
            // stream) and keeps the rings, the clock and the buffering state: the audio the rings hold plays
            // on, and the new stream continues after it. The session id is reused (no /play), unless it has
            // expired. A seek starts over instead (see above).
            const int64_t resumeMs = pt::playercore::seamlessResumeMs(audioEndMs_, videoEndMs_, hasAudio_);
            const bool seamless = cause != (int)ReopenCause::Seek && resumeMs > 0;
            const bool refresh = cause == (int)ReopenCause::SessionExpired;
            if (seamless) {
                skipAudioBeforeMs_ = audioEndMs_;
                skipVideoBeforeMs_ = videoEndMs_;
                keepClock_ = true;
                LOGI("player: reopen cause=%s seamless: resume at reader %.2f s (clock %.2f s, audio %lld ms buffered)",
                     reopenCauseName(cause), (double)resumeMs / 1000.0, positionSec(), (long long)audioBufferedMs());
                reopenSession((float)resumeMs / 1000.0f, refresh);
            } else {
                LOGI("player: reopen cause=%s at %.2f (bytes=%u http=%d)",
                     reopenCauseName(cause), pos, (unsigned)totalBytes_,
                     source_ ? source_->httpStatus() : 0);
                keepClock_ = false;
                skipAudioBeforeMs_ = skipVideoBeforeMs_ = 0;
                // The stream is not playing while it is reopened: the clock stops, the audio
                // output waits. A paused user stays paused.
                if (!userPaused_.load()) {
                    setState(PlayerState::Buffering, "buffering");
                    clock_.setPaused(true);
                }
                {
                    std::lock_guard<std::mutex> lk(audioMtx_);
                    audioHead_ = audioTail_ = audioCount_ = 0;
                }
                clearVideoRing();
                reopenSession(pos, refresh);
            }
            lastClock = clock_.nowMs();
            lastClockChange = millis();
            silentReads = 0;
            continue;
        }

        // Reads: while there is a connection that has not ended, the reader is not far ahead
        // of the clock, and the audio ring has room. The buffering state machine below runs
        // in every case, so these gates can never hold the state.
        if (source_ == nullptr || !source_->isOpen()) {
            vTaskDelay(pdMS_TO_TICKS(50));   // waiting for the next connection
        } else if (!streamEnded_.load() && !readerAhead()) {
            size_t want = kReadBufSize;
            const size_t ab = audioBufferedSamples();
            if (ab >= audioCap_) {
                want = 0;
            } else {
                const size_t headroomBytes = (audioCap_ - ab) * 2;
                if (want > headroomBytes) want = headroomBytes;
            }
            if (want > 0) {
                const int r = source_->read(buf, want, 1000);
                if (r > 0) {
                    parser_.feed(buf, r);
                    bytesReceived_ += r;
                    totalBytes_ += r;
                    silentReads = 0;
                } else if (r < 0 && !streamEnded_.load()) {
                    // EOF or transport error before an end chunk: the connection was cut.
                    LOGI("player: av read ended reason=%s http=%d scheme=%s bytes=%u pos=%.2f",
                         source_->lastReadReason(), source_->httpStatus(), sourceScheme_.c_str(),
                         (unsigned)totalBytes_, positionSec());
                    silentReads = 0;
                    judgeEnd(false);
                } else if (r == 0 && !streamEnded_.load() && ++silentReads >= kSilentReadsToCut) {
                    LOGW("player: no data for %u s while the reader waits (reason=%s): stream cut",
                         (unsigned)kSilentReadsToCut, source_->lastReadReason());
                    silentReads = 0;
                    judgeEnd(false);
                }
            } else {
                vTaskDelay(pdMS_TO_TICKS(5));
            }
        } else {
            vTaskDelay(pdMS_TO_TICKS(5));   // ahead of the clock, or the stream has ended
        }
        if (ses.stop.load()) break;

        // An end chunk is judged once per connection.
        if (streamEnded_.load() && !endHandled_) judgeEnd(true);

        // Stall watch: Playing, not paused, and the clock has not moved for kStallMs.
        if (state() == PlayerState::Playing && !userPaused_.load() && !underrun_.load()) {
            const int64_t now = clock_.nowMs();
            if (now != lastClock) {
                lastClock = now;
                lastClockChange = millis();
            } else if (millis() - lastClockChange > kStallMs) {
                lastClockChange = millis();
                LOGW("player: no progress for %u ms at %.2f s (audio %lld ms, written %u, i2s %d)",
                     (unsigned)kStallMs, positionSec(), (long long)audioBufferedMs(),
                     (unsigned)clock_.samplesWritten(), (int)audio_out::isRunning());
                renewReopenBudget(positionSec());
                if (reopenTries_ < kMaxReopens) {
                    reopenTries_++;
                    requestReopen(ReopenCause::Stall, positionSec());
                } else {
                    setState(PlayerState::Error, "playback stalled");
                    break;
                }
            }
        } else {
            lastClock = clock_.nowMs();
            lastClockChange = millis();
        }

        if (!updateBuffering()) break;   // Ended: every buffered sample has played out

        const uint32_t now = millis();
        if (now - lastProgress > 1000) {
            std::lock_guard<std::mutex> lk(statsMtx_);
            stats_.kbps = (bytesReceived_ * 8.0f) / (float)(now - lastProgress + 1);
            bytesReceived_ = 0;
            lastProgress = now;
            stats_.underruns = underrunsTotal_;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }

    closeSource();
    heap_caps_free(buf);
    LOGI("player: av_net exit (chunks V=%u A=%u X=%u, state=%s)",
         (unsigned)chunkV_, (unsigned)chunkA_, (unsigned)chunkP_, stateName(state()));
}

// Owns the I2S output. The channel belongs to this session: a channel the last session left
// running is stopped here, and a fresh one starts once playback starts.
void Player::_taskAudio(std::shared_ptr<PlaybackSession> session) {
    PlaybackSession& ses = *session;
    static unsigned long hwmLast = 0;
    audio_out::stop();
    std::vector<int16_t> tmp(512);
    uint32_t zeroWrites = 0;
    while (!ses.stop.load()) {
        logPlayerStackHwmOnce_("av_audio", hwmLast);
        if (userPaused_.load() || underrun_.load()) {
            if (audio_out::isRunning()) audio_out::write(silence_.data(), silence_.size());
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (state() != PlayerState::Playing) {
            vTaskDelay(pdMS_TO_TICKS(20));
            continue;
        }
        if (!audio_out::isRunning()) {
            if (!audio_out::begin(sampleRate_)) {
                LOGW("player: audio output did not start, retrying");
                vTaskDelay(pdMS_TO_TICKS(200));
                continue;
            }
            zeroWrites = 0;   // the output gain is set by setVolume() (UI thread)
        }
        const size_t got = popAudio(tmp.data(), tmp.size());
        if (got > 0) {
            const size_t written = audio_out::write(tmp.data(), got);
            clock_.onSamplesWritten(written);
            if (written == 0) {
                // The output takes nothing: after a few tries, restart it.
                if (++zeroWrites >= 3) {
                    LOGW("player: audio output takes no samples, restarting it");
                    audio_out::stop();
                    zeroWrites = 0;
                }
            } else {
                zeroWrites = 0;
            }
        } else {
            // Nothing buffered: keep the output fed with silence (the clock does not count it).
            if (audio_out::isRunning()) audio_out::write(silence_.data(), silence_.size());
            vTaskDelay(pdMS_TO_TICKS(10));
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }
    audio_out::stop();
    LOGI("player: av_audio exit");
}

void Player::_taskVideo(std::shared_ptr<PlaybackSession> session) {
    PlaybackSession& ses = *session;
    static unsigned long hwmLast = 0;
    if (mode_ != PlayerMode::Video) return;
    while (!ses.stop.load()) {
        logPlayerStackHwmOnce_("av_video", hwmLast);
        if (!screenIsOurs()) {
            // Another screen has the display (info page, comments...). The stream keeps
            // running; the frames that arrive meanwhile are not needed, so drop them.
            clearVideoRing();
            lastVideoStepMs_ = 0;   // no stall is measured while the screen is elsewhere
            vTaskDelay(pdMS_TO_TICKS(30));
            continue;
        }
        bool shown = false;
        {
            std::lock_guard<std::mutex> fb(frameMtx_);
            if (screenIsOurs()) shown = drawStep();
        }
        vTaskDelay(pdMS_TO_TICKS(shown ? 1 : 4));
    }
    LOGI("player: av_video exit (frames shown=%u dropped=%u)",
         (unsigned)stats().framesShown, (unsigned)stats().framesDropped);
}

} // namespace player
#endif // ARDUINO
