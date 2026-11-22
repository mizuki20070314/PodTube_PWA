#include "screens/signin.h"
#include "core/i18n.h"
#include "core/app.h"
#include "core/nav.h"
#include "core/account.h"
#include "core/settings.h"
#include "core/signin_poll.h"
#include "core/utf8.h"
#include "ui/theme.h"
#include "ui/footer.h"
#include "net/api.h"
#include <LovyanGFX.hpp>
#include <cstdio>

namespace {
// Draws text wrapped to w px, at most maxLines lines of 16 px. Returns the y below the block.
int drawWrapped(lgfx::LGFX_Sprite& c, const std::string& text, int x, int y, int w, int maxLines,
                uint16_t colour) {
    const lgfx::IFont* f = &fonts::lgfxJapanGothicP_12;
    const auto wfn = [&c, f](const char* p, size_t n) -> int { return theme::charWidth(c, f, p, n); };
    for (const auto& line : pt::utf8::wrap(ui::drawableText(text, f), w, maxLines, wfn)) {
        theme::drawText(c, line, x, y, colour, f);
        y += 16;
    }
    return y;
}
} // namespace

void SignInScreen::stopRequests() {
    if (deviceReqId) { net::Api::cancel(deviceReqId); deviceReqId = 0; }
    if (pollReqId) { net::Api::cancel(pollReqId); pollReqId = 0; }
    if (profileReqId) { net::Api::cancel(profileReqId); profileReqId = 0; }
    wd.stop();
    app->setBusy(false);
}

void SignInScreen::fail(const std::string& msg) {
    stopRequests();
    state = ERROR_ST;
    errorMsg = msg;
    app->markDirty();
}

void SignInScreen::scheduleNext() {
    nextPoll = millis() + interval * 1000UL;
    app->markDirty();
}

uint32_t SignInScreen::secondsLeft() const {
    const uint32_t now = millis();
    if (now >= expiresAt) return 0;
    return (expiresAt - now + 999) / 1000;   // rounded up: the last second still shows 0:01
}

void SignInScreen::startDevice() {
    stopRequests();
    state = BUSY;
    app->setBusy(true);
    wd.start();
    app->markDirty();
    deviceReqId = net::Api::authDevice([this](net::Result<pt::net::DeviceCode> r) {
        deviceReqId = 0;
        wd.stop();
        app->setBusy(false);
        if (!r.ok) {
            fail(scr::errorText(r.error));
            return;
        }
        userCode = r.value.userCode;
        deviceCode = r.value.deviceCode;
        verificationUrl = r.value.verificationUrl;
        interval = r.value.interval > 0 ? r.value.interval : 5;
        if (interval < 2) interval = 2;
        expiresAt = millis() + (r.value.expiresIn > 0 ? r.value.expiresIn * 1000UL : 600000UL);
        shownLeft = 0xFFFFFFFFu;
        state = POLLING;
        scheduleNext();   // the first answer comes one interval after the code is shown
    });
}

void SignInScreen::pollOnce() {
    if (deviceCode.empty()) return;
    pollReqId = net::Api::authPoll(deviceCode, [this](net::Result<pt::net::Tokens> r) {
        pollReqId = 0;
        // A 200 with {"status":"pending"} is an answer, not a sign-in: see core/signin_poll.h.
        switch (signin::classifyPoll(r.ok, r.value.status, r.value.accessToken, r.error.code, r.error.status)) {
            case signin::PollResult::Approved:
                approved(r.value);
                return;
            case signin::PollResult::Pending:
            case signin::PollResult::Retry:   // no answer: keep the code, ask again at the interval
                scheduleNext();
                return;
            case signin::PollResult::SlowDown:
                interval += 5;                // the server asks for a longer wait
                scheduleNext();
                return;
            case signin::PollResult::Denied:
                fail(i18n::tr(i18n::K_SIGNIN_DENIED));
                return;
            case signin::PollResult::Expired:
                fail(i18n::tr(i18n::K_CODE_EXPIRED));
                return;
            case signin::PollResult::Failed:
                break;
        }
        fail(r.ok ? std::string(i18n::tr(i18n::K_ERROR_GENERIC)) : scr::errorText(r.error));
    });
}

void SignInScreen::approved(const pt::net::Tokens& t) {
    account::setTokens(t.accessToken, t.refreshToken, t.expiresIn);
    account::setDisplayName("");   // the name of the account that just signed in, not an older one
    stopRequests();                // the poll timer and the busy flag; the tokens are kept
    state = FINISHING;
    wd.start();                    // the name is optional: do not wait for it for long
    app->markDirty();
    profileReqId = net::Api::acctProfile([this](net::Result<pt::net::ChannelItem> pr) {
        profileReqId = 0;
        if (pr.ok && !pr.value.name.empty()) account::setDisplayName(pr.value.name);
        finishSignIn();
    });
}

void SignInScreen::finishSignIn() {
    stopRequests();
    const std::string name = account::displayName();
    std::string msg = i18n::tr(i18n::K_SIGNIN_DONE);
    if (!name.empty()) msg += ": " + name;
    app->toast(msg);
    app->pop();   // back to the screen that opened sign-in; nothing of this screen is used after it
}

void SignInScreen::onEnter() {
    if (account::signedIn()) {
        state = DONE;
    } else {
        state = IDLE;
    }
}

void SignInScreen::onLeave() {
    stopRequests();
}

void SignInScreen::onResume() { app->markDirty(); }

void SignInScreen::tick() {
    if (state == BUSY && wd.expired()) {
        fail(i18n::tr(i18n::K_TIMEOUT));
        return;
    }
    if (state == FINISHING && wd.expired()) {
        finishSignIn();   // the name took too long: signed in without it (this pops the screen)
        return;
    }
    if (state == POLLING) {
        if (millis() > expiresAt) {
            fail(i18n::tr(i18n::K_CODE_EXPIRED));
            return;
        }
        const uint32_t left = secondsLeft();
        if (left != shownLeft) {   // the countdown moved on: redraw
            shownLeft = left;
            app->markDirty();
        }
        if (millis() >= nextPoll && !pollReqId) {
            nextPoll = millis() + 1000000; // prevent reentry until the answer arrives
            pollOnce();
        }
    }
}

void SignInScreen::onEvent(const InputEvent& ev) {
    if (scr::isBack(ev)) {
        if (state == POLLING) {
            stopRequests();
            state = IDLE;
            app->markDirty();
            return;
        }
        if (state == FINISHING) {
            finishSignIn();
            return;
        }
        app->pop();
        return;
    }
    if (state == FINISHING) return;   // the keys wait until the name is fetched
    if (scr::isOk(ev)) {
        if (state == IDLE || state == ERROR_ST) { startDevice(); return; }
        if (state == DONE) {
            // sign out (local tokens; the server session is not revoked here)
            account::clear();
            state = IDLE;
            app->toast(i18n::tr(i18n::K_SIGNOUT));
            app->markDirty();
            return;
        }
        return;
    }
    if (scr::isLetter(ev, 'r')) {
        if (state == IDLE || state == ERROR_ST) startDevice();
        return;
    }
    app->markDirty();
}

void SignInScreen::draw(lgfx::LGFX_Sprite& c, bool full) {
    const lgfx::IFont* f12 = &fonts::lgfxJapanGothicP_12;
    c.fillScreen(theme::BG);
    theme::drawText(c, i18n::tr(i18n::K_SIGNIN), 8, 20, theme::TEXT, &fonts::lgfxJapanGothicP_16);
    int y = 40;
    if (state == IDLE) {
        // Say what happens before the user presses Enter.
        const i18n::Key steps[] = {i18n::K_SIGNIN_STEP_1, i18n::K_SIGNIN_STEP_2,
                                   i18n::K_SIGNIN_STEP_3, i18n::K_SIGNIN_STEP_4};
        for (const i18n::Key k : steps) {
            y = drawWrapped(c, i18n::tr(k), 8, y, 304, 3, theme::TEXT) + 6;
        }
        theme::drawText(c, i18n::tr(i18n::K_PRESS_ENTER_SIGNIN), 8, y + 6, theme::ACCENT, f12);
        ui::drawFooterHint(c, {{"Enter", i18n::tr(i18n::K_LBL_SIGN_IN)}, {"Back", i18n::tr(i18n::K_LBL_BACK)}});
    } else if (state == BUSY) {
        scr::drawLoading(c, 8, y);
        ui::drawFooterHint(c, {{"Back", i18n::tr(i18n::K_LBL_BACK)}});
    } else if (state == POLLING) {
        theme::drawText(c, i18n::tr(i18n::K_DEVICE_CODE), 8, y, theme::TEXT, f12);
        y += 12;
        theme::drawText(c, userCode, 8, y, theme::ACCENT, &fonts::lgfxJapanGothicP_16);
        y += 24;
        theme::drawText(c, i18n::tr(i18n::K_VERIFICATION_URL), 8, y, theme::TEXT, f12);
        y += 12;
        // The URL is cut to the left of the QR code.
        theme::drawText(c, theme::fitText(c, f12, verificationUrl, 184), 8, y, theme::TEXT, f12);
        // How long the code stays valid. It sits on the left, under the URL, so the QR code is not covered.
        const uint32_t s = secondsLeft();
        char left[16];
        char line[48];
        std::snprintf(left, sizeof(left), "%u:%02u", static_cast<unsigned>(s / 60), static_cast<unsigned>(s % 60));
        std::snprintf(line, sizeof(line), i18n::tr(i18n::K_SIGNIN_EXPIRES_IN), left);
        theme::drawText(c, line, 8, 120, theme::META, f12);
        if (!verificationUrl.empty()) {
            c.qrcode(verificationUrl.c_str(), 200, 40, 100, 4);
        }
        theme::drawText(c, i18n::tr(i18n::K_POLLING), 8, 150, theme::META, f12);
        drawWrapped(c, i18n::tr(i18n::K_SIGNIN_POLL_HINT), 8, 168, 304, 2, theme::TEXT);
        ui::drawFooterHint(c, {{"Back", i18n::tr(i18n::K_LBL_BACK)}});
    } else if (state == FINISHING) {
        scr::drawLoading(c, 8, y);
        ui::drawFooterHint(c, {{"Back", i18n::tr(i18n::K_LBL_BACK)}});
    } else if (state == DONE) {
        theme::drawText(c, i18n::tr(i18n::K_SIGNED_IN_AS), 8, y, theme::META, f12);
        y += 16;
        theme::drawText(c, theme::fitText(c, f12, account::displayName(), 300), 8, y, theme::TEXT, f12);
        ui::drawFooterHint(c, {{"Enter", i18n::tr(i18n::K_LBL_SIGN_OUT)}, {"Back", i18n::tr(i18n::K_LBL_BACK)}});
    } else {
        scr::drawErrorView(c, 0, y, 320, errorMsg, false);   // shows R 再試行
        ui::drawFooterHint(c, {{"R", i18n::tr(i18n::K_LBL_RETRY)}, {"Back", i18n::tr(i18n::K_LBL_BACK)}});
    }
}
