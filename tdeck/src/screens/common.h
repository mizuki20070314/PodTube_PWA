#pragma once
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <string>
#include "hal/input.h"
#include "net/models.h"

// Helpers shared by the screens. No screen classes here.
namespace scr {

// Back = Backspace or ESC, as a key press (a Char event is never Back).
bool isBack(const InputEvent& ev);
// OK = Click or Enter.
bool isOk(const InputEvent& ev);
// Letter shortcut in either case. Only for screens without a text field.
bool isLetter(const InputEvent& ev, char lower);

// A loading state must end (content or error view) within kLimitMs.
class Watchdog {
public:
    static constexpr uint32_t kLimitMs = 20000;
    void start();
    void stop() { active_ = false; }
    bool active() const { return active_; }
    bool expired() const;
private:
    bool active_ = false;
    uint32_t since_ = 0;
};

// Error for a request that did not finish within the watchdog limit.
pt::net::ApiError timeoutError();
// Text shown for an API error.
std::string errorText(const pt::net::ApiError& e);
// Text for a stream the player could not start (Player::open() returned false): the
// localized message, then the reason the player gives, when it gives one.
std::string playFailedText();

// Loading text (the spinner is App::setBusy).
void drawLoading(lgfx::LGFX_Sprite& c, int x, int y);
// Error block: message (max 3 lines), optional bot-check note, "R 再試行" (a key hint).
// Returns the y just below the block.
int drawErrorView(lgfx::LGFX_Sprite& c, int x, int y, int w, const std::string& msg, bool botcheck);

// Save a video for offline playback. Runs asynchronously and reports with toasts.
void startDownload(const std::string& videoId);

} // namespace scr
