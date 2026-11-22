#include "test.h"
#include "core/signin_poll.h"
#include <string>

using signin::PollResult;
using signin::classifyPoll;

namespace {
// ok, body status, body accessToken, error code, HTTP status.
PollResult cls(bool ok, const char* status, const char* token, const char* code, int http) {
    return classifyPoll(ok, status, token, code, http);
}
} // namespace

// The shapes srv/podtube/account.py poll_token returns (HTTP 200 for each of them).
TEST(signin_poll_approved_with_tokens) {
    ASSERT_TRUE(cls(true, "ok", "tok", "", 200) == PollResult::Approved);
    ASSERT_TRUE(cls(true, "", "tok", "", 200) == PollResult::Approved);   // no status, but a token
}

TEST(signin_poll_pending_is_not_a_sign_in) {
    // The bug: a 200 with {"status":"pending"} used to store empty tokens and show "signed in".
    ASSERT_TRUE(cls(true, "pending", "", "", 200) == PollResult::Pending);
}

TEST(signin_poll_bare_200_is_never_approved) {
    ASSERT_TRUE(cls(true, "", "", "", 200) == PollResult::Failed);       // {}
    ASSERT_TRUE(cls(true, "ok", "", "", 200) == PollResult::Failed);     // {"status":"ok"} without tokens
}

TEST(signin_poll_status_shapes) {
    ASSERT_TRUE(cls(true, "slow_down", "", "", 200) == PollResult::SlowDown);
    ASSERT_TRUE(cls(true, "denied", "", "", 200) == PollResult::Denied);
    ASSERT_TRUE(cls(true, "expired", "", "", 200) == PollResult::Expired);
    ASSERT_TRUE(cls(true, "error", "", "", 200) == PollResult::Failed);
    ASSERT_TRUE(cls(true, "maybe", "", "", 200) == PollResult::Failed);
}

TEST(signin_poll_oauth_error_objects) {
    ASSERT_TRUE(cls(false, "", "", "authorization_pending", 400) == PollResult::Pending);
    ASSERT_TRUE(cls(false, "", "", "slow_down", 400) == PollResult::SlowDown);
    ASSERT_TRUE(cls(false, "", "", "access_denied", 400) == PollResult::Denied);
    ASSERT_TRUE(cls(false, "", "", "expired_token", 400) == PollResult::Expired);
}

TEST(signin_poll_transport_and_server_trouble_keeps_the_code) {
    ASSERT_TRUE(cls(false, "", "", "timeout", 0) == PollResult::Retry);
    ASSERT_TRUE(cls(false, "", "", "offline", 0) == PollResult::Retry);
    ASSERT_TRUE(cls(false, "", "", "http", 503) == PollResult::Retry);
    ASSERT_TRUE(cls(false, "", "", "internal", 500) == PollResult::Retry);
    ASSERT_TRUE(cls(false, "", "", "http", 429) == PollResult::SlowDown);
}

TEST(signin_poll_client_errors_stop_the_flow) {
    ASSERT_TRUE(cls(false, "", "", "bad", 400) == PollResult::Failed);            // missing deviceCode
    ASSERT_TRUE(cls(false, "", "", "invalid_grant", 400) == PollResult::Failed);
    ASSERT_TRUE(cls(false, "", "", "parse", 200) == PollResult::Failed);          // body that does not parse
}

// A normal approval: pending, pending, slow_down, pending, then tokens.
TEST(signin_poll_sequence_ends_with_approval) {
    PollResult seq[] = {
        cls(true, "pending", "", "", 200),
        cls(true, "pending", "", "", 200),
        cls(true, "slow_down", "", "", 200),
        cls(true, "pending", "", "", 200),
        cls(true, "ok", "tok", "", 200),
    };
    const PollResult want[] = {PollResult::Pending, PollResult::Pending, PollResult::SlowDown,
                               PollResult::Pending, PollResult::Approved};
    for (size_t i = 0; i < sizeof(seq) / sizeof(seq[0]); ++i) {
        ASSERT_TRUE(seq[i] == want[i]);
    }
}
