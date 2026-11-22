#include "core/signin_poll.h"

namespace signin {

PollResult classifyPoll(bool ok, const std::string& status, const std::string& accessToken,
                        const std::string& errorCode, int httpStatus) {
    if (ok) {
        // Approval needs a token. A bare 200 (no status, no token) is never a sign-in.
        if (status == "ok" || (status.empty() && !accessToken.empty())) {
            return accessToken.empty() ? PollResult::Failed : PollResult::Approved;
        }
        if (status == "pending") return PollResult::Pending;
        if (status == "slow_down") return PollResult::SlowDown;
        if (status == "denied") return PollResult::Denied;
        if (status == "expired") return PollResult::Expired;
        return PollResult::Failed;   // "error", an unknown status, or no status at all
    }
    // The request failed, or the server sent an error object.
    if (errorCode.find("pending") != std::string::npos) return PollResult::Pending;
    if (errorCode == "slow_down" || httpStatus == 429) return PollResult::SlowDown;
    if (errorCode == "access_denied") return PollResult::Denied;
    if (errorCode == "expired_token") return PollResult::Expired;
    if (errorCode == "timeout" || errorCode == "offline" || httpStatus == 0 || httpStatus >= 500) {
        return PollResult::Retry;
    }
    return PollResult::Failed;
}

} // namespace signin
