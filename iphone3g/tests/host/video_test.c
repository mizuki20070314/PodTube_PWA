/*
 * video_test.c -- host tests for the video path: pt_proxy (the local range relay) and pt_yt (the
 * YouTube player response). Built by build.ps1 into video_test_<variant>.exe.
 *
 * Offline checks (always run): a fake upstream on 127.0.0.1 serves a 2,000,000-byte file with
 * Range support, plus a 403 path, and the proxy is tested against it. Live checks (need the
 * network; SKIP when YouTube cannot be reached): resolve real videos, then fetch itag 18 through
 * the proxy with Range requests.
 *
 * Exit code: the number of failed checks (0 = all passed or skipped).
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pt_http.h"
#include "pt_json.h"
#include "pt_proxy.h"
#include "pt_sig.h"
#include "pt_sock.h"
#include "pt_thread.h"
#include "pt_yt.h"

#define FAKE_SIZE 2000000u
#define PROXY_HOST "127.0.0.1"

static int n_pass = 0;
static int n_fail = 0;
static int n_skip = 0;

static void say(const char *tag, const char *name, const char *fmt, va_list ap)
{
    printf("[%s] %s: ", tag, name);
    vprintf(fmt, ap);
    printf("\n");
    fflush(stdout);
}

static void skip(const char *name, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    say("SKIP", name, fmt, ap);
    va_end(ap);
    n_skip++;
}

static int check(int ok, const char *name, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    say(ok ? "PASS" : "FAIL", name, fmt, ap);
    va_end(ap);
    if (ok) {
        n_pass++;
    } else {
        n_fail++;
    }
    return ok;
}

/* ------------------------------------------------------------------------- */
/* the fake upstream: a file of FAKE_SIZE bytes with a known pattern         */
/* ------------------------------------------------------------------------- */

static unsigned char pat(size_t i)
{
    return (unsigned char)((i ^ (i >> 7) ^ (i >> 15)) & 0xffu);
}

static pt_socket g_fake_listener = PT_INVALID_SOCKET;

/* Reads a decimal number at *p (advancing it). 0 when there is no digit. */
static int read_num(const char **p, size_t *out)
{
    size_t v = 0;
    int any = 0;

    while (**p >= '0' && **p <= '9') {
        v = v * 10 + (size_t)(**p - '0');
        (*p)++;
        any = 1;
    }
    *out = v;
    return any;
}

/* A single range after "bytes=" against a file of total bytes. 1 when satisfiable. */
static int parse_range(const char *p, size_t total, size_t *start, size_t *end)
{
    size_t a = 0, b = 0;

    if (*p == '-') {
        p++;
        if (!read_num(&p, &b) || b == 0) {
            return 0;
        }
        if (b > total) {
            b = total;
        }
        *start = total - b;
        *end = total - 1;
        return 1;
    }
    if (!read_num(&p, &a) || *p != '-') {
        return 0;
    }
    p++;
    if (*p == '\0' || *p == '\r') {
        *end = total - 1;
    } else {
        if (!read_num(&p, &b) || b < a) {
            return 0;
        }
        *end = (b < total) ? b : total - 1;
    }
    if (a >= total) {
        return 0;
    }
    *start = a;
    return 1;
}

static int send_bytes(pt_socket c, const char *p, size_t n)
{
    while (n > 0) {
        int w = pt_sock_send(c, p, n);
        if (w <= 0) {
            return -1;
        }
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

static int send_pattern(pt_socket c, size_t from, size_t to)
{
    char buf[16384];
    size_t i = from;

    while (i <= to) {
        size_t k, n = 0;
        for (k = 0; k < sizeof buf && i + k <= to; k++) {
            buf[k] = (char)pat(i + k);
            n++;
        }
        if (send_bytes(c, buf, n) != 0) {
            return -1;
        }
        i += n;
    }
    return 0;
}

static void fake_serve(pt_socket c)
{
    char head[2048];
    size_t len = 0;
    char path[64];
    char resp[256];
    const char *rp;
    const char *r;
    int n;

    for (;;) {
        n = pt_sock_recv(c, head + len, sizeof head - 1 - len);
        if (n <= 0) {
            pt_sock_close(c);
            return;
        }
        len += (size_t)n;
        head[len] = '\0';
        if (strstr(head, "\r\n\r\n") != NULL || len + 1 >= sizeof head) {
            break;
        }
    }
    if (sscanf(head, "GET %63s", path) != 1) {
        pt_sock_close(c);
        return;
    }
    if (strcmp(path, "/forbidden.mp4") == 0) {
        n = snprintf(resp, sizeof resp, "HTTP/1.1 403 Forbidden\r\nContent-Length: 4\r\nConnection: close\r\n\r\nnope");
        send_bytes(c, resp, (size_t)n);
    } else if (strcmp(path, "/file.mp4") == 0) {
        size_t start = 0, end = FAKE_SIZE - 1;
        int partial = 0;

        r = strstr(head, "Range: bytes=");
        if (r != NULL) {
            rp = r + 13;
            if (!parse_range(rp, FAKE_SIZE, &start, &end)) {
                n = snprintf(resp, sizeof resp, "HTTP/1.1 416 Range Not Satisfiable\r\nContent-Length: 0\r\n"
                             "Content-Range: bytes */%lu\r\nConnection: close\r\n\r\n", (unsigned long)FAKE_SIZE);
                send_bytes(c, resp, (size_t)n);
                pt_sock_close(c);
                return;
            }
            partial = 1;
        }
        if (partial) {
            n = snprintf(resp, sizeof resp, "HTTP/1.1 206 Partial Content\r\nContent-Type: video/mp4\r\n"
                         "Content-Length: %lu\r\nContent-Range: bytes %lu-%lu/%lu\r\nConnection: close\r\n\r\n",
                         (unsigned long)(end - start + 1), (unsigned long)start, (unsigned long)end,
                         (unsigned long)FAKE_SIZE);
        } else {
            n = snprintf(resp, sizeof resp, "HTTP/1.1 200 OK\r\nContent-Type: video/mp4\r\n"
                         "Content-Length: %lu\r\nConnection: close\r\n\r\n", (unsigned long)FAKE_SIZE);
        }
        if (send_bytes(c, resp, (size_t)n) == 0) {
            send_pattern(c, start, end);
        }
    } else {
        n = snprintf(resp, sizeof resp, "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n");
        send_bytes(c, resp, (size_t)n);
    }
    pt_sock_close(c);
}

static void fake_accept_main(void *arg)
{
    (void)arg;
    for (;;) {
        pt_socket c = pt_sock_accept(g_fake_listener);

        if (c == PT_INVALID_SOCKET) {
            pt_sleep_ms(10);
            continue;
        }
        fake_serve(c);
    }
}

static unsigned short start_fake_upstream(void)
{
    unsigned short port = 0;

    g_fake_listener = pt_sock_listen_loopback(&port);
    if (g_fake_listener == PT_INVALID_SOCKET || pt_thread_start(fake_accept_main, NULL) != 0) {
        return 0;
    }
    return port;
}

/* ------------------------------------------------------------------------- */
/* client helpers                                                            */
/* ------------------------------------------------------------------------- */

static char *g_log_lines[64];
static int g_log_count = 0;

/* C99 has no strdup(). */
static char *copy_text(const char *s)
{
    size_t n = strlen(s);
    char *d = (char *)malloc(n + 1);

    if (d != NULL) {
        memcpy(d, s, n + 1);
    }
    return d;
}

static void collect_log(const char *line)
{
    if (g_log_count < 64) {
        g_log_lines[g_log_count] = copy_text(line);
        g_log_count++;
    }
    printf("    %s\n", line);
}

static int has_log(const char *needle)
{
    int i;

    for (i = 0; i < g_log_count; i++) {
        if (g_log_lines[i] != NULL && strstr(g_log_lines[i], needle) != NULL) {
            return 1;
        }
    }
    return 0;
}

static const char *resp_header(const pt_http_response *r, const char *name)
{
    size_t i;

    for (i = 0; i < r->head.nheaders; i++) {
        const char *h = r->head.headers[i].name;
        if (h != NULL && strcmp(h, name) == 0) {
            return r->head.headers[i].value;
        }
    }
    return NULL;
}

/* A request to the proxy: GET or HEAD, with an optional Range header. */
static int proxy_request(unsigned short port, const char *token, const char *method, const char *range,
                         pt_http_response *resp)
{
    char url[160];
    pt_http_header hdr[1];
    pt_http_request req;
    pt_http_client *c;
    int rc;

    snprintf(url, sizeof url, "http://%s:%u/v/%s.mp4", PROXY_HOST, (unsigned)port, token);
    hdr[0].name = "Range";
    hdr[0].value = (range != NULL) ? range : "";
    memset(&req, 0, sizeof req);
    memset(resp, 0, sizeof *resp);
    req.method = method;
    req.url = url;
    req.headers = (range != NULL) ? hdr : NULL;
    req.nheaders = (range != NULL) ? 1 : 0;
    req.timeout_ms = 20000;
    c = pt_http_client_new();
    if (c == NULL) {
        return PT_HTTP_E_NOMEM;
    }
    rc = pt_http_send(c, &req, resp);
    pt_http_client_free(c);
    return rc;
}

/* ------------------------------------------------------------------------- */
/* offline checks                                                            */
/* ------------------------------------------------------------------------- */

static int bytes_match(const unsigned char *got, size_t got_len, size_t from)
{
    size_t i;

    for (i = 0; i < got_len; i++) {
        if (got[i] != pat(from + i)) {
            return 0;
        }
    }
    return 1;
}

static void test_proxy_offline(unsigned short upstream)
{
    unsigned short port = 0;
    char tok[PT_PROXY_TOKEN_LEN];
    char tok_forbidden[PT_PROXY_TOKEN_LEN];
    char tok_down[PT_PROXY_TOKEN_LEN];
    char file_url[160];
    char down_url[160];
    char forbidden_url[160];
    pt_proxy_stats st;
    pt_http_response resp;
    int rc;
    int i;

    rc = pt_proxy_start(&port);
    check(rc == PT_PROXY_OK && port != 0, "proxy/start", "listening on 127.0.0.1:%u (%s)", (unsigned)port,
          pt_proxy_strerror(rc));
    if (rc != PT_PROXY_OK || port == 0) {
        return;
    }
    rc = pt_proxy_start(&port);
    check(rc == PT_PROXY_OK, "proxy/start-twice", "second start returns the same listener");

    snprintf(file_url, sizeof file_url, "http://%s:%u/file.mp4", PROXY_HOST, (unsigned)upstream);
    snprintf(forbidden_url, sizeof forbidden_url, "http://%s:%u/forbidden.mp4", PROXY_HOST, (unsigned)upstream);
    snprintf(down_url, sizeof down_url, "http://%s:1/file.mp4", PROXY_HOST);

    check(pt_proxy_register(file_url, 0, tok) == PT_PROXY_E_PARAM, "proxy/register-zero-length",
          "a length of 0 is refused");
    check(pt_proxy_register("ftp://example.com/x.mp4", 10, tok) == PT_PROXY_E_PARAM, "proxy/register-scheme",
          "only http(s) is accepted");
    check(pt_proxy_register("http://example.com/a b.mp4", 10, tok) == PT_PROXY_E_PARAM, "proxy/register-space",
          "spaces and control characters are refused");
    rc = pt_proxy_register(file_url, (int64_t)FAKE_SIZE, tok);
    check(rc == PT_PROXY_OK && strlen(tok) == 32, "proxy/register", "token of 32 hex characters (%s)", tok);
    if (rc != PT_PROXY_OK) {
        return;
    }
    check(pt_proxy_register(forbidden_url, 4, tok_forbidden) == PT_PROXY_OK, "proxy/register-403",
          "a second registration");
    check(pt_proxy_register(down_url, 100, tok_down) == PT_PROXY_OK, "proxy/register-down", "a registration with no upstream");

    /* 404 and 405 */
    rc = proxy_request(port, "00000000000000000000000000000000", "GET", NULL, &resp);
    check(rc == PT_HTTP_OK && resp.head.status == 404, "proxy/unknown-token", "GET of an unknown token -> %d",
          resp.head.status);
    pt_http_response_free(&resp);
    rc = proxy_request(port, tok, "POST", NULL, &resp);
    check(rc == PT_HTTP_OK && resp.head.status == 405, "proxy/method", "POST -> %d", resp.head.status);
    pt_http_response_free(&resp);

    /* the whole file, then ranges and HEAD */
    rc = proxy_request(port, tok, "GET", NULL, &resp);
    check(rc == PT_HTTP_OK && resp.head.status == 200 && resp.body_len == FAKE_SIZE
          && bytes_match(resp.body, resp.body_len, 0),
          "proxy/full-get", "200, %lu bytes, content matches (%s; type %s)", (unsigned long)resp.body_len,
          pt_http_strerror(rc), resp.head.content_type != NULL ? resp.head.content_type : "-");
    pt_http_response_free(&resp);

    rc = proxy_request(port, tok, "GET", "bytes=1000000-1065535", &resp);
    check(rc == PT_HTTP_OK && resp.head.status == 206 && resp.body_len == 65536
          && bytes_match(resp.body, resp.body_len, 1000000)
          && resp_header(&resp, "Content-Range") != NULL
          && strcmp(resp_header(&resp, "Content-Range"), "bytes 1000000-1065535/2000000") == 0,
          "proxy/range-middle", "206, 65536 bytes from 1000000, Content-Range relayed");
    pt_http_response_free(&resp);

    rc = proxy_request(port, tok, "GET", "bytes=1999900-", &resp);
    check(rc == PT_HTTP_OK && resp.head.status == 206 && resp.body_len == 100
          && bytes_match(resp.body, resp.body_len, 1999900),
          "proxy/range-tail", "open-ended range to the end: 206, 100 bytes");
    pt_http_response_free(&resp);

    rc = proxy_request(port, tok, "GET", "bytes=-100", &resp);
    check(rc == PT_HTTP_OK && resp.head.status == 206 && resp.body_len == 100
          && bytes_match(resp.body, resp.body_len, 1999900),
          "proxy/range-suffix", "suffix range: 206, last 100 bytes");
    pt_http_response_free(&resp);

    rc = proxy_request(port, tok, "GET", "bytes=5-3,7-8", &resp);
    check(rc == PT_HTTP_OK && resp.head.status == 200 && resp.body_len == FAKE_SIZE,
          "proxy/multi-range-ignored", "a multi-range is not forwarded: the whole file (200)");
    pt_http_response_free(&resp);

    rc = proxy_request(port, tok, "HEAD", NULL, &resp);
    check(rc == PT_HTTP_OK && resp.head.status == 200 && resp.body_len == 0
          && resp_header(&resp, "Content-Length") != NULL && strcmp(resp_header(&resp, "Content-Length"), "2000000") == 0,
          "proxy/head", "HEAD: 200, Content-Length 2000000, no body");
    pt_http_response_free(&resp);

    /* upstream says 403: relayed as-is, no body */
    rc = proxy_request(port, tok_forbidden, "GET", NULL, &resp);
    check(rc == PT_HTTP_OK && resp.head.status == 403 && resp.body_len == 0, "proxy/upstream-403",
          "upstream 403 relayed (status %d, body %lu bytes)", resp.head.status, (unsigned long)resp.body_len);
    pt_http_response_free(&resp);

    /* nothing listens upstream: 502 */
    rc = proxy_request(port, tok_down, "GET", NULL, &resp);
    check(rc == PT_HTTP_OK && (resp.head.status == 502 || resp.head.status == 504), "proxy/upstream-down",
          "no upstream: %d", resp.head.status);
    pt_http_response_free(&resp);

    /* the registry keeps PT_PROXY_SLOTS entries: the least recently used one goes */
    {
        char first[PT_PROXY_TOKEN_LEN];
        char other[PT_PROXY_TOKEN_LEN];
        int evicted_ok = 1;

        check(pt_proxy_register(file_url, 10, first) == PT_PROXY_OK, "proxy/lru-first", "registered");
        for (i = 0; i < PT_PROXY_SLOTS; i++) {
            if (pt_proxy_register(file_url, 10, other) != PT_PROXY_OK) {
                evicted_ok = 0;
            }
        }
        rc = proxy_request(port, first, "HEAD", NULL, &resp);
        check(rc == PT_HTTP_OK && resp.head.status == 404 && evicted_ok, "proxy/lru-eviction",
              "after %d more registrations the first token is gone (%d)", PT_PROXY_SLOTS, resp.head.status);
        pt_http_response_free(&resp);
        pt_proxy_unregister(other);
    }

    /* a client that goes away mid-transfer: the relay must stop, and the connection must be released */
    {
        pt_proxy_stats before, after;
        pt_socket s;
        struct sockaddr_in sa;
        char req[256];
        char buf[65536];
        char tok2[PT_PROXY_TOKEN_LEN];
        size_t got = 0;
        int waited;

        if (pt_proxy_register(file_url, (int64_t)FAKE_SIZE, tok2) != PT_PROXY_OK) {
            check(0, "proxy/client-disconnect", "registration failed");
            return;
        }
        pt_proxy_get_stats(&before);
        s = pt_sock_create(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        memset(&sa, 0, sizeof sa);
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        sa.sin_port = htons(port);
        if (s != PT_INVALID_SOCKET && pt_sock_connect(s, (struct sockaddr *)&sa, sizeof sa) == 0) {
            snprintf(req, sizeof req, "GET /v/%s.mp4 HTTP/1.1\r\nHost: x\r\n\r\n", tok2);
            send_bytes(s, req, strlen(req));
            while (got < 100000) {
                int r = pt_sock_recv(s, buf, sizeof buf);
                if (r <= 0) {
                    break;
                }
                got += (size_t)r;
            }
            pt_sock_close(s);
        }
        for (waited = 0; waited < 400; waited++) {
            pt_proxy_get_stats(&after);
            if (after.active == 0) {
                break;
            }
            pt_sleep_ms(25);
        }
        check(got >= 100000 && after.active == 0, "proxy/client-disconnect",
              "read %lu bytes, then closed; connections open afterwards: %u", (unsigned long)got, after.active);
        check(has_log("end=client-closed") || has_log("end=ok") || has_log("upstream-cut"), "proxy/disconnect-log",
              "the log says how the transfer ended");
        rc = proxy_request(port, tok2, "GET", "bytes=0-99", &resp);
        check(rc == PT_HTTP_OK && resp.head.status == 206 && resp.body_len == 100
              && bytes_match(resp.body, resp.body_len, 0),
              "proxy/after-disconnect", "the next request still works (206, 100 bytes)");
        pt_http_response_free(&resp);
        pt_proxy_unregister(tok2);
        (void)before;
    }

    pt_proxy_get_stats(&st);
    check(st.requests >= 10 && st.relayed >= 5 && st.port == port, "proxy/stats",
          "requests %u, relayed %u, last status %d", st.requests, st.relayed, st.last_status);
    pt_proxy_unregister(tok);
    pt_proxy_unregister(tok_forbidden);
    pt_proxy_unregister(tok_down);
}

static void test_yt_offline(void)
{
    pt_http_client *c = pt_http_client_new();
    pt_yt_info info;
    int rc;

    memset(&info, 0, sizeof info);
    rc = pt_yt_player(c, "short", NULL, NULL, &info);
    check(rc == PT_YT_E_PARAM, "yt/invalid-id", "an id of the wrong length is refused (%s)", pt_yt_strerror(rc));
    pt_yt_info_free(&info);
    rc = pt_yt_player(c, "VWMOAdnXKs!", NULL, NULL, &info);
    check(rc == PT_YT_E_PARAM, "yt/invalid-chars", "an id with a bad character is refused");
    pt_yt_info_free(&info);
    pt_http_client_free(c);
}

/* ------------------------------------------------------------------------- */
/* live checks                                                               */
/* ------------------------------------------------------------------------- */

static int is_network_error(int rc, const pt_yt_info *info)
{
    return rc == PT_YT_E_NETWORK && (info->http_err == PT_HTTP_E_RESOLVE || info->http_err == PT_HTTP_E_CONNECT
                                     || info->http_err == PT_HTTP_E_TIMEOUT || info->http_err == PT_HTTP_E_IO);
}

/* Resolves a video, then fetches itag 18 through the proxy. Returns 1 when the live checks ran. */
static int live_video(pt_http_client *c, unsigned short proxy_port, const char *vid, int expect_playable)
{
    pt_yt_info info;
    const pt_yt_format *f;
    char tok[PT_PROXY_TOKEN_LEN];
    char name[80];
    char range[64];
    pt_http_response resp;
    int rc;
    int64_t len;
    size_t half;

    snprintf(name, sizeof name, "yt/%s", vid);
    memset(&info, 0, sizeof info);
    rc = pt_yt_player(c, vid, NULL, NULL, &info);
    if (is_network_error(rc, &info)) {
        skip(name, "no network to YouTube (%s)", pt_http_strerror(info.http_err));
        pt_yt_info_free(&info);
        return 0;
    }
    if (!check(rc == PT_YT_OK && info.status != NULL, name, "player: %s, status %s, http %d, title \"%s\"",
               pt_yt_strerror(rc), info.status ? info.status : "-", info.http_status,
               info.title ? info.title : "-")) {
        pt_yt_info_free(&info);
        return 1;
    }
    f = pt_yt_find_itag(&info, 18);
    if (!expect_playable) {
        check(f == NULL || strcmp(info.status, "OK") != 0, name, "a video that is not playable has no itag 18 (%s)",
              info.status);
        pt_yt_info_free(&info);
        return 1;
    }
    check(strcmp(info.status, "OK") == 0 && f != NULL, name, "status OK and itag 18 with a plain URL (formats %lu)",
          (unsigned long)info.n_formats);
    if (f == NULL) {
        pt_yt_info_free(&info);
        return 1;
    }
    check(f->mime != NULL && strstr(f->mime, "avc1.42001E") != NULL && strstr(f->mime, "mp4a.40.2") != NULL,
          name, "itag 18 is H.264 Baseline + AAC-LC: %s", f->mime ? f->mime : "-");
    check(f->width == 640 && f->height == 360 && f->content_length > 1000000, name,
          "640x360, %lld bytes (duration %.0f s)", (long long)f->content_length, info.length_seconds);
    len = f->content_length;

    rc = pt_proxy_register(f->url, len, tok);
    if (!check(rc == PT_PROXY_OK, name, "registered with the proxy (%s)", pt_proxy_strerror(rc))) {
        pt_yt_info_free(&info);
        return 1;
    }
    rc = proxy_request(proxy_port, tok, "GET", "bytes=0-65535", &resp);
    check(rc == PT_HTTP_OK && resp.head.status == 206 && resp.body_len == 65536 && resp.body != NULL
          && memcmp(resp.body + 4, "ftyp", 4) == 0,
          name, "range 0-65535 through the proxy: %d, %lu bytes, box '%.4s' at offset 4", resp.head.status,
          (unsigned long)resp.body_len, resp.body != NULL ? (const char *)resp.body + 4 : "");
    snprintf(range, sizeof range, "bytes %d-%d/%lld", 0, 65535, (long long)len);
    check(resp_header(&resp, "Content-Range") != NULL && strcmp(resp_header(&resp, "Content-Range"), range) == 0,
          name, "Content-Range is %s", range);
    pt_http_response_free(&resp);

    /* Measured on 2 videos: googlevideo serves this URL by range only for about the first minute of the
     * media (about 1.4 MB to 5.3 MB); beyond that it answers 403, and so does an open-ended range. The
     * proxy must work inside the window and relay the refusal outside it. */
    snprintf(range, sizeof range, "bytes=1000000-1065535");
    rc = proxy_request(proxy_port, tok, "GET", range, &resp);
    check(rc == PT_HTTP_OK && resp.head.status == 206 && resp.body_len == 65536, name,
          "inside the window (%s): %d, %lu bytes", range, resp.head.status, (unsigned long)resp.body_len);
    pt_http_response_free(&resp);

    half = (size_t)(len / 2);
    snprintf(range, sizeof range, "bytes=%lu-%lu", (unsigned long)half, (unsigned long)(half + 65535));
    {
        pt_http_request dreq;
        pt_http_header dhdr[1];
        pt_http_response direct;
        int direct_status;

        memset(&dreq, 0, sizeof dreq);
        dhdr[0].name = "Range";
        dhdr[0].value = range;
        dreq.method = "GET";
        dreq.url = f->url;
        dreq.headers = dhdr;
        dreq.nheaders = 1;
        dreq.timeout_ms = 20000;
        memset(&direct, 0, sizeof direct);
        pt_http_send(c, &dreq, &direct);
        direct_status = direct.head.status;
        pt_http_response_free(&direct);
        rc = proxy_request(proxy_port, tok, "GET", range, &resp);
        check(rc == PT_HTTP_OK && resp.head.status == direct_status, name,
              "beyond the window (%s): the proxy relays googlevideo's answer (direct %d, proxy %d)", range,
              direct_status, resp.head.status);
    }
    pt_http_response_free(&resp);

    rc = proxy_request(proxy_port, tok, "HEAD", NULL, &resp);
    check(rc == PT_HTTP_OK && resp.head.status == 200 && resp_header(&resp, "Content-Length") != NULL,
          name, "HEAD: %d, Content-Length %s", resp.head.status,
          resp_header(&resp, "Content-Length") ? resp_header(&resp, "Content-Length") : "-");
    pt_http_response_free(&resp);

    pt_proxy_unregister(tok);
    pt_yt_info_free(&info);
    return 1;
}

/* dQw4w9WgXcQ: its itag 18 is refused by googlevideo. The proxy must relay that status, not hide it. */
static void live_refused(pt_http_client *c, unsigned short proxy_port)
{
    pt_yt_info info;
    const pt_yt_format *f;
    char tok[PT_PROXY_TOKEN_LEN];
    pt_http_response direct, via;
    pt_http_request req;
    pt_http_header hdr[1];
    int rc;

    memset(&info, 0, sizeof info);
    rc = pt_yt_player(c, "dQw4w9WgXcQ", NULL, NULL, &info);
    if (is_network_error(rc, &info)) {
        skip("yt/dQw4w9WgXcQ", "no network to YouTube");
        pt_yt_info_free(&info);
        return;
    }
    f = pt_yt_find_itag(&info, 18);
    if (f == NULL) {
        skip("yt/dQw4w9WgXcQ", "no itag 18 URL for this video (status %s)", info.status ? info.status : "-");
        pt_yt_info_free(&info);
        return;
    }
    memset(&req, 0, sizeof req);
    hdr[0].name = "Range";
    hdr[0].value = "bytes=0-99";
    req.method = "GET";
    req.url = f->url;
    req.headers = hdr;
    req.nheaders = 1;
    req.timeout_ms = 20000;
    memset(&direct, 0, sizeof direct);
    rc = pt_http_send(c, &req, &direct);
    {
        int direct_status = direct.head.status;
        pt_http_response_free(&direct);
        /* a GET does not use the registered length (only HEAD does), so a missing contentLength is no obstacle here */
        rc = pt_proxy_register(f->url, (f->content_length > 0) ? f->content_length : 1, tok);
        if (rc != PT_PROXY_OK) {
            check(0, "yt/dQw4w9WgXcQ-relay", "could not register the URL (%s)", pt_proxy_strerror(rc));
            pt_yt_info_free(&info);
            return;
        }
        printf("    dQw4w9WgXcQ: itag 18 contentLength %lld, direct status %d\n", (long long)f->content_length,
               direct_status);
        proxy_request(proxy_port, tok, "GET", "bytes=0-99", &via);
        check(via.head.status == direct_status && via.head.status != 0, "yt/dQw4w9WgXcQ-relay",
              "the proxy relays the upstream status: direct %d, through the proxy %d (403 expected today)",
              direct_status, via.head.status);
        pt_http_response_free(&via);
        pt_proxy_unregister(tok);
    }
    pt_yt_info_free(&info);
}

static void test_yt_live(unsigned short proxy_port)
{
    pt_http_client *c = pt_http_client_new();
    char *visitor = NULL;
    int rc;

    if (c == NULL) {
        return;
    }
    rc = pt_yt_fetch_visitor(c, NULL, &visitor);
    if (rc == PT_YT_E_NETWORK) {
        skip("yt/visitor", "no network to YouTube");
    } else {
        check(rc == PT_YT_OK && visitor != NULL && strlen(visitor) > 10, "yt/visitor",
              "a visitor id of %lu characters (%s)", visitor ? (unsigned long)strlen(visitor) : 0UL,
              pt_yt_strerror(rc));
    }
    free(visitor);
    if (live_video(c, proxy_port, "VWMOAdnXKsw", 1)) {
        live_video(c, proxy_port, "2exWEKrUjro", 1);
    }
    live_refused(c, proxy_port);
    pt_http_client_free(c);
}

/* ------------------------------------------------------------------------- */
/* signatures and the WEB_EMBEDDED_PLAYER client                             */
/* ------------------------------------------------------------------------- */

static int streq(const char *a, const char *b)
{
    return a != NULL && b != NULL && strcmp(a, b) == 0;
}

/* Offline: pt_sig (the challenges of a URL and the URL built from their answers). */
static void test_sig_offline(void)
{
    pt_sig_parts p;
    char *out = NULL;
    const char *cipher;
    int rc;

    memset(&p, 0, sizeof p);
    rc = pt_sig_split(NULL, "https://r1.example.com/videoplayback?expire=1&n=AbC-1&ratebypass=yes", &p);
    check(rc == PT_SIG_OK && p.s == NULL && p.sp == NULL && streq(p.n, "AbC-1"), "sig/split-plain",
          "n read from a plain URL (rc %d)", rc);
    rc = pt_sig_finish(&p, "NEW.n", NULL, &out);
    check(rc == PT_SIG_OK && streq(out, "https://r1.example.com/videoplayback?expire=1&n=NEW.n&ratebypass=yes"),
          "sig/finish-plain", "n replaced in place: %s", out != NULL ? out : "-");
    free(out);
    out = NULL;
    pt_sig_parts_free(&p);

    cipher = "s=AB%2CCD%3DE.F&sp=sig&url=https%3A%2F%2Fr2.example.com%2Fvideoplayback%3Fn%3DXyZ%26mime%3Dvideo%252Fmp4";
    rc = pt_sig_split(cipher, NULL, &p);
    check(rc == PT_SIG_OK && streq(p.s, "AB,CD=E.F") && streq(p.sp, "sig")
          && streq(p.url, "https://r2.example.com/videoplayback?n=XyZ&mime=video%2Fmp4") && streq(p.n, "XyZ"),
          "sig/split-cipher", "s, sp, url and n decoded (rc %d)", rc);
    rc = pt_sig_finish(&p, "N2", "SIG+OK/=", &out);
    check(rc == PT_SIG_OK && streq(out, "https://r2.example.com/videoplayback?n=N2&mime=video%2Fmp4&sig=SIG%2BOK%2F%3D"),
          "sig/finish-cipher", "answers in place, signature encoded: %s", out != NULL ? out : "-");
    free(out);
    out = NULL;
    pt_sig_parts_free(&p);

    cipher = "s=ZZ&url=https%3A%2F%2Fr3.example.com%2Fv%3Fa%3D1";
    rc = pt_sig_split(cipher, NULL, &p);
    check(rc == PT_SIG_OK && streq(p.sp, "signature") && p.n == NULL, "sig/split-default-sp",
          "sp defaults to \"signature\" and there is no n");
    rc = pt_sig_finish(&p, NULL, "Q", &out);
    check(rc == PT_SIG_OK && streq(out, "https://r3.example.com/v?a=1&signature=Q"), "sig/finish-no-n",
          "signature added: %s", out != NULL ? out : "-");
    free(out);
    out = NULL;
    pt_sig_parts_free(&p);

    rc = pt_sig_split(NULL, "https://r4.example.com/v?sn=1&xn=2&a=n%3D3&n=Z", &p);
    check(rc == PT_SIG_OK && streq(p.n, "Z"), "sig/split-n-boundary",
          "sn=, xn= and an encoded n= inside a value are not n");
    pt_sig_parts_free(&p);

    check(pt_sig_split("s=ABC", NULL, &p) == PT_SIG_E_FORMAT, "sig/split-no-url", "a cipher without url is refused");
    check(pt_sig_split("url=https%3A%2F%2Fx.example%2Fv", NULL, &p) == PT_SIG_E_FORMAT, "sig/split-no-s",
          "a cipher without s is refused");
    check(pt_sig_split(NULL, "ftp://x.example/v", &p) == PT_SIG_E_PARAM, "sig/split-not-http", "only http(s) URLs");
    check(pt_sig_split(NULL, NULL, &p) == PT_SIG_E_PARAM, "sig/split-nothing", "no url and no cipher is refused");
    rc = pt_sig_split(NULL, "https://r5.example.com/v?n=Q", &p);
    check(rc == PT_SIG_OK && pt_sig_finish(&p, NULL, NULL, &out) == PT_SIG_E_PARAM, "sig/finish-missing-answer",
          "an n without its answer is refused");
    pt_sig_parts_free(&p);
}

/* Offline: the player response parser (a cipher format and a plain one). */
static const char fixture_player[] =
    "{\"playabilityStatus\":{\"status\":\"OK\"},"
    "\"videoDetails\":{\"title\":\"T\",\"author\":\"A\",\"lengthSeconds\":\"100\",\"isLive\":false},"
    "\"streamingData\":{\"formats\":[{\"itag\":18,\"mimeType\":\"video/mp4; codecs='avc1.42001E, mp4a.40.2'\","
    "\"width\":640,\"height\":360,\"contentLength\":\"1234567\","
    "\"signatureCipher\":\"s=ABC&sp=sig&url=https%3A%2F%2Fx.example%2Fv%3Fn%3DQ\"}],"
    "\"adaptiveFormats\":[{\"itag\":137,\"url\":\"https://y.example/v?n=R\",\"contentLength\":\"9\"}]}}";

static void test_yt_parse_offline(void)
{
    pt_yt_info info;
    const pt_yt_format *f;
    int rc;

    memset(&info, 0, sizeof info);
    rc = pt_yt_parse_player(fixture_player, strlen(fixture_player), &info);
    check(rc == PT_YT_OK && streq(info.status, "OK") && info.n_formats == 2, "yt/parse-fixture",
          "status OK, %lu formats (rc %d)", (unsigned long)info.n_formats, rc);
    check(pt_yt_find_itag(&info, 18) == NULL, "yt/plain-only-finds-url", "itag 18 has only a cipher");
    f = pt_yt_find_itag_any(&info, 18);
    check(f != NULL && streq(f->cipher, "s=ABC&sp=sig&url=https%3A%2F%2Fx.example%2Fv%3Fn%3DQ")
          && f->content_length == 1234567, "yt/find-itag-any", "cipher kept, contentLength read");
    f = pt_yt_find_itag(&info, 137);
    check(f != NULL && streq(f->url, "https://y.example/v?n=R") && f->cipher == NULL, "yt/find-itag-plain",
          "the plain URL is kept");
    pt_yt_info_free(&info);
}

/* A growing text buffer for the request bodies of the live checks. */
typedef struct sbuf {
    char *p;
    size_t len;
    size_t cap;
} sbuf;

static void sb_add(sbuf *b, const char *s)
{
    size_t n = strlen(s);

    if (b->len + n + 1 > b->cap) {
        size_t cap = (b->cap != 0) ? b->cap : 256;
        char *np;

        while (cap < b->len + n + 1) {
            cap *= 2;
        }
        np = (char *)realloc(b->p, cap);
        if (np == NULL) {
            return;
        }
        b->p = np;
        b->cap = cap;
    }
    memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = '\0';
}

/* A JSON string of s (the challenges are plain text; quote and backslash are escaped anyway). */
static void sb_json(sbuf *b, const char *s)
{
    char one[2];

    sb_add(b, "\"");
    for (; *s != '\0'; s++) {
        if (*s == '"' || *s == '\\') {
            sb_add(b, "\\");
        }
        one[0] = *s;
        one[1] = '\0';
        sb_add(b, one);
    }
    sb_add(b, "\"");
}

/* The member of a JSON object, or NULL when the object is NULL or not an object. */
static const pt_json *jmember(const pt_json *obj, const char *key)
{
    return (obj != NULL && obj->type == PT_JSON_OBJECT) ? pt_json_get(obj, key) : NULL;
}

/* A copy of a JSON string value, or NULL. */
static char *json_str(const pt_json *obj, const char *key)
{
    const char *s = NULL;
    size_t n = 0;
    char *out;
    const pt_json *v = (obj != NULL && obj->type == PT_JSON_OBJECT) ? pt_json_get(obj, key) : NULL;

    if (v == NULL || !pt_json_get_string(v, &s, &n)) {
        return NULL;
    }
    out = (char *)malloc(n + 1);
    if (out != NULL) {
        memcpy(out, s, n);
        out[n] = '\0';
    }
    return out;
}

/* One request to the server, with the access key in its header. Returns the status (0 with no answer). */
static int api_request(pt_http_client *c, const char *url, const char *key, const char *body, pt_http_response *resp)
{
    pt_http_header hdr[3];
    size_t nh = 0;
    pt_http_request req;
    int rc;

    memset(resp, 0, sizeof *resp);
    memset(&req, 0, sizeof req);
    hdr[nh].name = "Accept";
    hdr[nh++].value = "application/json";
    if (key != NULL && key[0] != '\0') {
        hdr[nh].name = "X-PT-Key";
        hdr[nh++].value = key;
    }
    if (body != NULL) {
        hdr[nh].name = "Content-Type";
        hdr[nh++].value = "application/json";
    }
    req.method = (body != NULL) ? "POST" : "GET";
    req.url = url;
    req.headers = hdr;
    req.nheaders = nh;
    req.body = body;
    req.body_len = (body != NULL) ? strlen(body) : 0;
    req.timeout_ms = 60000;
    req.max_body = 1024u * 1024u;
    rc = pt_http_send(c, &req, resp);
    return (rc == PT_HTTP_OK) ? resp->head.status : 0;
}

/*
 * Live: the phone's flow for one video. The server gives the embed context and the player (ejs/player?v=),
 * this client posts the WEB_EMBEDDED_PLAYER request (its IP is the one the stream URL is bound to), the
 * server solves the challenges (ejs/solve), and the proxy reads the stream at 0, the middle and the end.
 */
static int live_web_video(pt_http_client *c, unsigned short proxy_port, const char *api_base, const char *key,
                          const char *vid)
{
    char url[512];
    char name[80];
    char range[80];
    pt_http_response resp;
    pt_json_error je;
    pt_json_doc *doc = NULL;
    char *player = NULL, *ctx = NULL, *flags = NULL, *visitor = NULL, *ver = NULL, *ua = NULL;
    long sts = 0;
    pt_yt_web_context wc;
    pt_yt_info info;
    const pt_yt_format *f;
    pt_sig_parts parts;
    char *n_ans = NULL, *s_ans = NULL, *final_url = NULL;
    char tok[PT_PROXY_TOKEN_LEN];
    int64_t len;
    int64_t sv;
    int rc, st, ok = 0;
    size_t i;

    snprintf(name, sizeof name, "web/%s", vid);
    snprintf(url, sizeof url, "%sejs/player?v=%s", api_base, vid);
    st = api_request(c, url, key, NULL, &resp);
    if (st == 0) {
        skip(name, "no answer from the server");
        pt_http_response_free(&resp);
        return 0;
    }
    if (!check(st == 200, name, "ejs/player?v=%s: http %d", vid, st)) {
        pt_http_response_free(&resp);
        return 0;
    }
    doc = pt_json_parse(resp.body, resp.body_len, &je);
    if (doc != NULL) {
        const pt_json *root = pt_json_root(doc);
        const pt_json *emb = jmember(root, "embed");
        const pt_json *sv_j = jmember(root, "sts");

        player = json_str(root, "player");
        if (sv_j != NULL) {
            pt_json_get_int(sv_j, &sv);
            sts = (long)sv;
        }
        ctx = json_str(emb, "context");
        flags = json_str(emb, "flags");
        visitor = json_str(emb, "visitor");
        ver = json_str(emb, "clientVersion");
        ua = json_str(emb, "userAgent");
    }
    pt_json_free(doc);
    pt_http_response_free(&resp);
    if (!check(player != NULL && ctx != NULL && visitor != NULL && ver != NULL && ua != NULL && sts > 0, name,
               "player, sts %ld and the embed context of the answer", sts)) {
        goto done;
    }

    memset(&wc, 0, sizeof wc);
    wc.context = ctx;
    wc.visitor = visitor;
    wc.client_version = ver;
    wc.user_agent = ua;
    wc.flags = (flags != NULL) ? flags : "";
    wc.signature_timestamp = sts;
    memset(&info, 0, sizeof info);
    rc = pt_yt_web_player(c, vid, &wc, NULL, &info);
    if (is_network_error(rc, &info)) {
        skip(name, "no network to YouTube (%s)", pt_http_strerror(info.http_err));
        goto info_done;
    }
    f = pt_yt_find_itag_any(&info, 18);
    if (!check(rc == PT_YT_OK && info.status != NULL && strcmp(info.status, "OK") == 0 && f != NULL
               && f->content_length > 1000000, name, "WEB_EMBEDDED_PLAYER: status %s, itag 18 %s, %lld bytes",
               info.status ? info.status : "-", f ? "found" : "missing",
               f ? (long long)f->content_length : 0LL)) {
        goto info_done;
    }
    len = f->content_length;

    memset(&parts, 0, sizeof parts);
    rc = pt_sig_split(f->cipher, f->url, &parts);
    if (!check(rc == PT_SIG_OK && parts.url != NULL, name, "challenges of the format: %s (n %s, s %s)",
               pt_sig_strerror(rc), parts.n ? "yes" : "no", parts.s ? "yes" : "no")) {
        goto info_done;
    }
    if (parts.n != NULL || parts.s != NULL) {
        sbuf b;
        size_t cnt;

        memset(&b, 0, sizeof b);
        sb_add(&b, "{\"player\":");
        sb_json(&b, player);
        sb_add(&b, ",\"s\":[");
        if (parts.s != NULL) {
            sb_json(&b, parts.s);
        }
        sb_add(&b, "],\"n\":[");
        if (parts.n != NULL) {
            sb_json(&b, parts.n);
        }
        sb_add(&b, "]}");
        snprintf(url, sizeof url, "%sejs/solve", api_base);
        st = api_request(c, url, key, b.p != NULL ? b.p : "", &resp);
        free(b.p);
        doc = pt_json_parse(resp.body, resp.body_len, &je);
        cnt = 0;
        if (st == 200 && doc != NULL) {
            const pt_json *root = pt_json_root(doc);
            const pt_json *so = jmember(root, "s");
            const pt_json *no = jmember(root, "n");
            if (parts.s != NULL) {
                s_ans = json_str(so, parts.s);
                cnt += (s_ans != NULL);
            }
            if (parts.n != NULL) {
                n_ans = json_str(no, parts.n);
                cnt += (n_ans != NULL);
            }
        }
        pt_json_free(doc);
        pt_http_response_free(&resp);
        if (!check((parts.s == NULL || s_ans != NULL) && (parts.n == NULL || n_ans != NULL), name,
                   "ejs/solve: http %d, %lu answers", st, (unsigned long)cnt)) {
            goto parts_done;
        }
    }
    rc = pt_sig_finish(&parts, n_ans, s_ans, &final_url);
    if (!check(rc == PT_SIG_OK && final_url != NULL, name, "final URL built (%s)", pt_sig_strerror(rc))) {
        goto parts_done;
    }
    rc = pt_yt_stream_ready(c, final_url, 12000, &st);
    if (!check(rc == PT_YT_OK, name, "first range answered 206 within 12 s (last answer %d)", st)) {
        goto parts_done;
    }
    rc = pt_proxy_register(final_url, len, tok);
    if (!check(rc == PT_PROXY_OK, name, "registered with the proxy (%s)", pt_proxy_strerror(rc))) {
        goto parts_done;
    }
    ok = 1;
    {
        unsigned long pos[3];
        const char *where[3] = { "start", "middle", "end" };

        pos[0] = 0;
        pos[1] = (unsigned long)(len / 2);
        pos[2] = (unsigned long)(len - 65536);
        for (i = 0; i < 3; i++) {
            pt_http_response r;
            int code;

            snprintf(range, sizeof range, "bytes=%lu-%lu", pos[i], pos[i] + 65535UL);
            code = proxy_request(proxy_port, tok, "GET", range, &r);
            if (!check(code == PT_HTTP_OK && r.head.status == 206 && r.body_len == 65536, name,
                       "ranged read at %s through the proxy: %d, %lu bytes", where[i],
                       code == PT_HTTP_OK ? r.head.status : -1, (unsigned long)r.body_len)) {
                ok = 0;
            }
            pt_http_response_free(&r);
        }
    }
    pt_proxy_unregister(tok);

parts_done:
    pt_sig_parts_free(&parts);
info_done:
    pt_yt_info_free(&info);
done:
    free(n_ans);
    free(s_ans);
    free(final_url);
    free(player);
    free(ctx);
    free(flags);
    free(visitor);
    free(ver);
    free(ua);
    return ok;
}

/* Live: the server's solver refuses a request it must not run (checked with the key, no YouTube involved). */
static void test_ejs_refusals(pt_http_client *c, const char *api_base, const char *key)
{
    char url[400];
    pt_http_response resp;
    int st;

    snprintf(url, sizeof url, "%sejs/solve", api_base);
    st = api_request(c, url, key, "{\"player\":\"/etc/passwd\",\"s\":[],\"n\":[\"a\"]}", &resp);
    check(st == 400, "ejs/solve-refused", "a player path outside the player directory: http %d", st);
    pt_http_response_free(&resp);
}

/* Reads the access key from a file: the first line, without the line end. Never printed. */
static int read_key(const char *path, char *key, size_t cap)
{
    FILE *f = fopen(path, "rb");
    size_t n;

    if (f == NULL) {
        return 0;
    }
    n = fread(key, 1, cap - 1, f);
    fclose(f);
    key[n] = '\0';
    while (n > 0 && (key[n - 1] == '\n' || key[n - 1] == '\r' || key[n - 1] == ' ')) {
        key[--n] = '\0';
    }
    return n > 0;
}

static void test_web_live(unsigned short proxy_port, const char *api_base, const char *key)
{
    pt_http_client *c = pt_http_client_new();

    if (c == NULL) {
        return;
    }
    live_web_video(c, proxy_port, api_base, key, "VWMOAdnXKsw");
    live_web_video(c, proxy_port, api_base, key, "2exWEKrUjro");
    test_ejs_refusals(c, api_base, key);
    pt_http_client_free(c);
}

int main(int argc, char **argv)
{
    unsigned short upstream;
    unsigned short proxy_port = 0;
    const char *api_base = "https://my-dev.sakura.ne.jp/podtube/api.cgi/";
    const char *key_file = NULL;
    char key[256];
    int i;

    key[0] = '\0';
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--api-base") == 0 && i + 1 < argc) {
            api_base = argv[++i];
        } else if (strcmp(argv[i], "--api-key-file") == 0 && i + 1 < argc) {
            key_file = argv[++i];
        }
    }
    if (key_file != NULL && !read_key(key_file, key, sizeof key)) {
        printf("the access key file could not be read: the server checks are skipped\n");
    }
    if (pt_sock_init() != 0) {
        printf("winsock could not start\n");
        return 1;
    }
    upstream = start_fake_upstream();
    if (upstream == 0) {
        printf("the fake upstream could not start\n");
        return 1;
    }
    printf("fake upstream on 127.0.0.1:%u\n", (unsigned)upstream);
    pt_proxy_set_log(collect_log);

    test_yt_offline();
    test_sig_offline();
    test_yt_parse_offline();
    test_proxy_offline(upstream);
    if (pt_proxy_start(&proxy_port) == PT_PROXY_OK) {
        test_yt_live(proxy_port);
        if (key[0] != '\0') {
            test_web_live(proxy_port, api_base, key);
        } else {
            skip("web/live", "no --api-key-file: the server's solver is not checked");
        }
    }

    printf("\nvideo_test: %d passed, %d failed, %d skipped\n", n_pass, n_fail, n_skip);
    return n_fail;
}
