#pragma once
#include <string>

// What one answer of the auth/poll request means in the Google device-code sign-in. Pure: no
// Arduino or LovyanGFX, so test/native/signin_poll_test.cpp can check every shape the server sends.
//
// The server answers HTTP 200 for each outcome of the flow (srv/podtube/account.py poll_token):
//   {"status":"ok","accessToken":...,"refreshToken":...,"expiresIn":...}  approved
//   {"status":"pending"}                  the user has not approved yet
//   {"status":"slow_down"}                ask less often (the interval grows by 5 s)
//   {"status":"denied"}                   refused on the Google page
//   {"status":"expired"}                  the code ran out
//   {"status":"error","message":...}      anything else
// An answer without a token is never an approval. OAuth-style error objects
// ({"error":{"code":"authorization_pending"}}) are accepted as well.
namespace signin {

enum class PollResult {
    Approved,  // tokens came back: store them and finish
    Pending,   // not approved yet: wait the interval, then ask again
    SlowDown,  // ask less often: add 5 s to the interval, then wait
    Denied,    // refused on the Google page: show why and offer a new code
    Expired,   // the code ran out: show why and offer a new code
    Retry,     // no answer (offline, timeout, 5xx, 429 is SlowDown): keep the code and ask again
    Failed     // anything else: show the error and stop
};

// ok:          the request completed and the body parsed (HTTP 2xx)
// status:      the body's "status" field, "" when absent
// accessToken: the body's accessToken, "" when absent
// errorCode:   the code of an error object (or the transport's "timeout" / "offline"), "" when none
// httpStatus:  the HTTP status of the answer, 0 when there was none
PollResult classifyPoll(bool ok, const std::string& status, const std::string& accessToken,
                        const std::string& errorCode, int httpStatus);

} // namespace signin
