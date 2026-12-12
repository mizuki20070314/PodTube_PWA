/*
 * pt_proxy.h -- a local HTTP server on 127.0.0.1 that relays registered media URLs to the
 * player. MPMoviePlayerController on iOS 4 only plays plain http:// URLs, and the video's
 * googlevideo host is reached over TLS 1.2, so the app serves this:
 *
 *   GET or HEAD /v/<token>.mp4   the URL registered under <token>, fetched with pt_http over
 *                                HTTPS. The client's Range header is forwarded; the status
 *                                (200, 206, or whatever upstream says), Content-Range and body
 *                                are relayed, streamed in chunks of at most 64 KB.
 *   anything else                404 (405 for other methods)
 *
 * Tokens are 128 random bits (32 hex characters), so a registration is reachable only by the
 * app. The listener is bound to 127.0.0.1 only. One thread per connection, each with its own
 * pt_http_client; every connection is closed after its answer. If the player closes the socket
 * mid-transfer, the upstream transfer is aborted at once (the write fails inside on_data).
 * Up to PT_PROXY_MAX_CONN connections run at once; more get 503.
 *
 * Threading: pt_proxy_start() must be called once, before the other functions are used from
 * other threads. Register, unregister and stats are thread-safe.
 */
#ifndef PT_PROXY_H
#define PT_PROXY_H

#include <stdint.h>

#define PT_PROXY_TOKEN_LEN 33      /* 32 hex characters and the NUL */
#define PT_PROXY_MAX_URL 4096      /* longest URL that can be registered */
#define PT_PROXY_SLOTS 16          /* registrations kept; the least recently used is dropped */
#define PT_PROXY_MAX_CONN 8        /* connections served at once */

enum pt_proxy_err {
    PT_PROXY_OK = 0,
    PT_PROXY_E_PARAM,       /* not an http(s) URL, too long, control characters, or length <= 0 */
    PT_PROXY_E_NOMEM,
    PT_PROXY_E_SOCKET,      /* the listener could not be created */
    PT_PROXY_E_RANDOM       /* no random bytes for the token */
};

typedef struct pt_proxy_stats {
    unsigned int requests;     /* requests answered (or refused) since the start */
    unsigned int relayed;      /* answers with status 200 or 206 */
    unsigned int refused;      /* connections answered 503 */
    int last_status;           /* status of the last answer; 0 before the first one */
    unsigned int active;       /* connections open now */
    unsigned int port;         /* the listening port; 0 before pt_proxy_start() */
} pt_proxy_stats;

/* Starts the listener and its accept thread. Idempotent. *port_out (may be NULL) gets the port. */
int pt_proxy_start(unsigned short *port_out);

/*
 * Registers a URL of content_length bytes. token_out receives the 32-character token; the path
 * is /v/<token>.mp4. Registrations stay until pt_proxy_unregister() or until they are the least
 * recently used one when all slots are taken.
 */
int pt_proxy_register(const char *url, int64_t content_length, char token_out[PT_PROXY_TOKEN_LEN]);

/*
 * Registers a base URL (it ends with '/', e.g. https://host/api.cgi/hls/<sid>/bl/). Its files are served at
 * /h/<token>/master.m3u8, /h/<token>/index.m3u8 and /h/<token>/<n>.ts (GET, Range), each fetched as base + name over TLS; the answers carry
 * their own Content-Type (application/vnd.apple.mpegurl, video/mp2t). The movie player reads them as an HLS stream.
 */
int pt_proxy_register_base(const char *base_url, char token_out[PT_PROXY_TOKEN_LEN]);

void pt_proxy_unregister(const char *token);

void pt_proxy_get_stats(pt_proxy_stats *out);

/* One line per request, without a newline: "PTPROXY GET tok=... range=... status=... bytes=... ms=... end=...". */
typedef void (*pt_proxy_log_fn)(const char *line);
void pt_proxy_set_log(pt_proxy_log_fn fn);

const char *pt_proxy_strerror(int err);

#endif /* PT_PROXY_H */
