#pragma once
#include "core/app.h"
#include "net/models.h"
#include "screens/common.h"
#include <string>

// Google device-code sign-in: IDLE -> BUSY (code requested) -> POLLING (code and URL shown; the
// server is asked at its interval until the user approves) -> FINISHING (tokens stored, the account
// name fetched, then back to the caller with a toast). Denied, expired or a failed request ends in
// ERROR_ST, which shows the reason with a retry (R). Back during POLLING cancels and returns to IDLE.
class SignInScreen : public Screen {
public:
    const char* name() const override { return "SignInScreen"; }
    void onEnter() override;
    void onLeave() override;
    void onResume() override;
    void onEvent(const InputEvent&) override;
    void tick() override;
    void draw(lgfx::LGFX_Sprite& canvas, bool full) override;
private:
    enum State { IDLE, BUSY, POLLING, FINISHING, DONE, ERROR_ST } state = IDLE;
    std::string userCode;
    std::string deviceCode;
    std::string verificationUrl;
    std::string errorMsg;
    int interval = 5;
    uint32_t nextPoll = 0;
    uint32_t expiresAt = 0;
    uint32_t shownLeft = 0xFFFFFFFFu;   // the countdown second on screen; a change redraws
    uint32_t deviceReqId = 0;
    uint32_t pollReqId = 0;
    uint32_t profileReqId = 0;
    scr::Watchdog wd;
    void startDevice();
    void pollOnce();
    void approved(const pt::net::Tokens& t);
    void finishSignIn();
    void scheduleNext();
    uint32_t secondsLeft() const;
    void stopRequests();
    void fail(const std::string& msg);
};
