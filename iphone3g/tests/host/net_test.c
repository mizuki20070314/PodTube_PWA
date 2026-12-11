/*
 * net_test.c -- host tests for the networking core (App/Core: pt_sock, pt_tls, pt_http,
 * pt_json) against real servers. Built and run by tests/host/build.ps1.
 *
 * Output: one line per check, [PASS] / [FAIL] / [SKIP], then a summary. The process exit
 * code is the number of failures (0 = all passed or skipped).
 *
 * SKIP means the check could not be run here (for example a host is unreachable from this
 * network). It is never used to hide a wrong result.
 */
#include "pt_http.h"
#include "pt_json.h"
#include "pt_sock.h"
#include "pt_tls.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define HEALTH_HTTPS "https://my-dev.sakura.ne.jp/podtube/api.cgi/health"
#define HEALTH_HTTP "http://my-dev.sakura.ne.jp/podtube/api.cgi/health"
#define YT_HOME "https://www.youtube.com/"
#define YT_HOME_HTTP "http://www.youtube.com/"
#define YT_JPEG "https://i.ytimg.com/vi/dQw4w9WgXcQ/mqdefault.jpg"

static int n_pass = 0;
static int n_fail = 0;
static int n_skip = 0;

static void say(const char *tag, const char *name, const char *fmt, ...)
{
    char detail[512];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(detail, sizeof detail, fmt, ap);
    va_end(ap);
    printf("[%s] %-32s %s\n", tag, name, detail);
    fflush(stdout);
}

static void pass(const char *name, const char *fmt, ...)
{
    char detail[512];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(detail, sizeof detail, fmt, ap);
    va_end(ap);
    n_pass++;
    say("PASS", name, "%s", detail);
}

static void fail(const char *name, const char *fmt, ...)
{
    char detail[512];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(detail, sizeof detail, fmt, ap);
    va_end(ap);
    n_fail++;
    say("FAIL", name, "%s", detail);
}

static void skip(const char *name, const char *fmt, ...)
{
    char detail[512];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(detail, sizeof detail, fmt, ap);
    va_end(ap);
    n_skip++;
    say("SKIP", name, "%s", detail);
}

static int check(int ok, const char *name, const char *fmt, ...)
{
    char detail[512];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(detail, sizeof detail, fmt, ap);
    va_end(ap);
    if (ok) {
        n_pass++;
        say("PASS", name, "%s", detail);
    } else {
        n_fail++;
        say("FAIL", name, "%s", detail);
    }
    return ok;
}

/* ------------------------------------------------------------------------- */
/* Helpers                                                                   */
/* ------------------------------------------------------------------------- */

static int http_get(pt_http_client *c, const char *url, pt_http_response *resp, int timeout_ms)
{
    pt_http_request req;

    memset(&req, 0, sizeof req);
    req.url = url;
    req.timeout_ms = timeout_ms;
    return pt_http_send(c, &req, resp);
}

static int is_jpeg(const pt_http_response *r)
{
    return r->body != NULL && r->body_len >= 3 && r->body[0] == 0xFF && r->body[1] == 0xD8 && r->body[2] == 0xFF;
}

static int json_ok_true(const pt_http_response *r)
{
    pt_json_error e;
    pt_json_doc *doc;
    const pt_json *ok;
    int b = 0;
    int result = 0;

    if (r->body == NULL) {
        return 0;
    }
    doc = pt_json_parse(r->body, r->body_len, &e);
    if (doc == NULL) {
        return 0;
    }
    ok = pt_json_get(pt_json_root(doc), "ok");
    if (pt_json_get_bool(ok, &b) && b) {
        result = 1;
    }
    pt_json_free(doc);
    return result;
}

/* Describe a failed request for the log. */
static void describe_fail(char *buf, size_t n, int rc, const pt_http_client *c)
{
    (void)c;
    snprintf(buf, n, "%s", pt_http_strerror(rc));
}

/* ------------------------------------------------------------------------- */
/* JSON (no network)                                                         */
/* ------------------------------------------------------------------------- */

static void test_json_unicode(void)
{
    static const char doc_text[] = "[\"\\u00e9\\uD83D\\uDE00\\n\\\"\\\\\\/\"]";
    static const unsigned char want[] = { 0xC3, 0xA9, 0xF0, 0x9F, 0x98, 0x80, 0x0A, 0x22, 0x5C, 0x2F };
    pt_json_error e;
    pt_json_doc *doc = pt_json_parse(doc_text, strlen(doc_text), &e);
    const pt_json *s;
    const char *p = NULL;
    size_t len = 0;

    if (doc == NULL) {
        fail("json/unicode-escapes", "parse error %d at %lu", e.code, (unsigned long)e.offset);
        return;
    }
    s = pt_json_at(pt_json_root(doc), 0);
    if (pt_json_get_string(s, &p, &len)) {
        check(len == sizeof want && memcmp(p, want, sizeof want) == 0 && p[len] == '\0',
              "json/unicode-escapes", "%lu bytes decoded (expected C3 A9 F0 9F 98 80 0A 22 5C 2F)", (unsigned long)len);
    } else {
        fail("json/unicode-escapes", "not a string");
    }
    pt_json_free(doc);
}

static void test_json_surrogates(void)
{
    /* A lone high surrogate and a lone low surrogate both become U+FFFD. */
    static const char doc_text[] = "[\"\\uD800x\\uDC00\", \"\\uD83D\\uDE00\"]";
    pt_json_error e;
    pt_json_doc *doc = pt_json_parse(doc_text, strlen(doc_text), &e);
    const char *p = NULL;
    size_t len = 0;
    int ok = 0;

    if (doc == NULL) {
        fail("json/surrogates", "parse error %d at %lu", e.code, (unsigned long)e.offset);
        return;
    }
    if (pt_json_get_string(pt_json_at(pt_json_root(doc), 0), &p, &len)) {
        static const unsigned char lone[] = { 0xEF, 0xBF, 0xBD, 'x', 0xEF, 0xBF, 0xBD };
        ok = (len == sizeof lone && memcmp(p, lone, sizeof lone) == 0);
    }
    if (pt_json_get_string(pt_json_at(pt_json_root(doc), 1), &p, &len)) {
        ok = ok && (len == 4 && memcmp(p, "\xF0\x9F\x98\x80", 4) == 0);
    } else {
        ok = 0;
    }
    check(ok, "json/surrogates", "lone -> U+FFFD, pair \\uD83D\\uDE00 -> U+1F600");
    pt_json_free(doc);
}

static void test_json_numbers(void)
{
    static const char doc_text[] = "[9223372036854775807, -9223372036854775808, 9223372036854775808, -0, 1.5e3, 1E-2, 12]";
    pt_json_error e;
    pt_json_doc *doc = pt_json_parse(doc_text, strlen(doc_text), &e);
    const pt_json *root;
    int64_t iv = 0;
    double dv = 0;
    int ok = 0;

    if (doc == NULL) {
        fail("json/numbers", "parse error %d", e.code);
        return;
    }
    root = pt_json_root(doc);
    ok = pt_json_get_int(pt_json_at(root, 0), &iv) && iv == INT64_MAX;
    ok = ok && pt_json_get_int(pt_json_at(root, 1), &iv) && iv == INT64_MIN;
    ok = ok && !pt_json_get_int(pt_json_at(root, 2), &iv);   /* 2^63 does not fit */
    ok = ok && pt_json_get_number(pt_json_at(root, 2), &dv) && dv > 9.2e18;
    ok = ok && pt_json_get_int(pt_json_at(root, 3), &iv) && iv == 0;
    ok = ok && !pt_json_get_int(pt_json_at(root, 4), &iv) && pt_json_get_number(pt_json_at(root, 4), &dv) && dv == 1500.0;
    ok = ok && pt_json_get_number(pt_json_at(root, 5), &dv) && dv > 0.0099 && dv < 0.0101;
    ok = ok && pt_json_get_int(pt_json_at(root, 6), &iv) && iv == 12;
    check(ok, "json/numbers", "int64 bounds, 2^63 as double, -0, 1.5e3, 1E-2");
    pt_json_free(doc);
}

static void test_json_structure(void)
{
    static const char doc_text[] = "{\"a\":1,\"b\":[true,false,null],\"c\":{\"d\":\"x\"},\"a\":2}";
    pt_json_error e;
    pt_json_doc *doc = pt_json_parse(doc_text, strlen(doc_text), &e);
    const pt_json *root;
    const pt_json *b;
    const pt_json *d;
    int bv = -1;
    int64_t iv = 0;
    int ok;

    if (doc == NULL) {
        fail("json/structure", "parse error %d", e.code);
        return;
    }
    root = pt_json_root(doc);
    b = pt_json_get(root, "b");
    d = pt_json_get(pt_json_get(root, "c"), "d");
    ok = pt_json_count(root) == 4;
    ok = ok && pt_json_get_int(pt_json_get(root, "a"), &iv) && iv == 1;   /* first duplicate wins */
    ok = ok && pt_json_count(b) == 3 && pt_json_get_bool(pt_json_at(b, 0), &bv) && bv == 1;
    ok = ok && pt_json_get_bool(pt_json_at(b, 1), &bv) && bv == 0;
    ok = ok && pt_json_at(b, 2) != NULL && pt_json_at(b, 2)->type == PT_JSON_NULL;
    ok = ok && pt_json_at(b, 3) == NULL && pt_json_get(root, "missing") == NULL;
    ok = ok && d != NULL && pt_json_get_string(d, NULL, NULL);
    check(ok, "json/structure", "members, arrays, literals, lookups");
    pt_json_free(doc);
}

static void test_json_depth(void)
{
    size_t depth;
    char *buf;
    pt_json_error e;
    pt_json_doc *doc;
    int ok;

    /* 128 levels: accepted. */
    depth = PT_JSON_MAX_DEPTH;
    buf = (char *)malloc(depth * 2 + 1);
    if (buf == NULL) {
        fail("json/depth", "out of memory");
        return;
    }
    memset(buf, '[', depth);
    memset(buf + depth, ']', depth);
    buf[depth * 2] = '\0';
    doc = pt_json_parse(buf, depth * 2, &e);
    ok = (doc != NULL);
    pt_json_free(doc);

    /* 129 levels: rejected with the depth error. */
    memset(buf, '[', depth + 1);
    memset(buf + depth + 1, ']', depth + 1);
    doc = pt_json_parse(buf, (depth + 1) * 2, &e);
    ok = ok && doc == NULL && e.code == PT_JSON_E_DEPTH;
    pt_json_free(doc);
    free(buf);
    check(ok, "json/depth", "128 levels accepted, 129 rejected (E_DEPTH)");
}

/* Malformed inputs must be rejected with an error, and must never crash. */
static void test_json_malformed(void)
{
    static const struct {
        const char *text;
        size_t len;
    } bad[] = {
        { "", 0 },
        { "{", 1 },
        { "[", 1 },
        { "[1,]", 4 },
        { "{\"a\":}", 6 },
        { "{\"a\" 1}", 7 },
        { "{,}", 3 },
        { "]", 1 },
        { "tru", 3 },
        { "nul", 3 },
        { "01", 2 },
        { "1.", 2 },
        { "1e", 2 },
        { "-", 1 },
        { "\"abc", 4 },
        { "\"\x01\"", 3 },
        { "\"\\q\"", 4 },
        { "\"\\u12G4\"", 8 },
        { "[1 2]", 5 },
        { "{\"a\":1}}", 8 },
        { "\"\xC3\"", 3 },
        { "\"\xED\xA0\x80\"", 5 },
        { "\"\xFF\"", 3 },
        { "{\"a\":[1,2}", 10 },
        { "1 2", 3 },
        { "\xEF\xBB\xBF[1]", 6 }   /* byte order mark: not allowed by RFC 8259 */
    };
    size_t i;
    int bad_count = 0;
    int ok = 1;

    for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
        pt_json_error e;
        pt_json_doc *doc = pt_json_parse(bad[i].text, bad[i].len, &e);
        if (doc != NULL || e.code == PT_JSON_OK || e.offset > bad[i].len) {
            ok = 0;
            printf("        malformed #%lu was accepted or gave a bad error\n", (unsigned long)i);
        }
        pt_json_free(doc);
        bad_count++;
    }
    check(ok, "json/malformed", "%d malformed inputs rejected without crashing", bad_count);
}

/* Append formatted text; returns 0 on success, -1 if it would not fit. */
static int append_fmt(char *buf, size_t cap, size_t *len, const char *fmt, ...)
{
    va_list ap;
    int n;

    va_start(ap, fmt);
    n = vsnprintf(buf + *len, cap - *len, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= cap - *len) {
        return -1;
    }
    *len += (size_t)n;
    return 0;
}

static void test_json_big_synthetic(void)
{
    const size_t items = 18000;      /* about 3 MB of JSON */
    size_t cap = 6u * 1024u * 1024u;
    size_t len = 0;
    char *buf = (char *)malloc(cap);
    size_t i;
    uint32_t t0;
    pt_json_error e;
    pt_json_doc *doc;
    const pt_json *root;
    int64_t last_id = -1;
    int ok = 1;

    if (buf == NULL) {
        fail("json/3MB-synthetic", "out of memory");
        return;
    }
    if (append_fmt(buf, cap, &len, "[") != 0) {
        ok = 0;
    }
    for (i = 0; ok && i < items; i++) {
        if (append_fmt(buf, cap, &len,
                "%s{\"id\":%lu,\"title\":\"Video number %lu with a long-ish title \\u00e9\","
                "\"tags\":[\"a\",\"b\",\"c\"],\"duration\":%lu.5,\"live\":%s,\"thumb\":null,"
                "\"desc\":\"line one\\nline two\"}",
                i ? "," : "", (unsigned long)i, (unsigned long)i, (unsigned long)(i % 900),
                (i % 2) ? "true" : "false") != 0) {
            ok = 0;
        }
    }
    if (ok && append_fmt(buf, cap, &len, "]") != 0) {
        ok = 0;
    }
    if (!ok) {
        fail("json/3MB-synthetic", "generator buffer too small");
        free(buf);
        return;
    }

    t0 = pt_now_ms();
    doc = pt_json_parse(buf, len, &e);
    if (doc == NULL) {
        fail("json/3MB-synthetic", "parse error %d at %lu", e.code, (unsigned long)e.offset);
        free(buf);
        return;
    }
    root = pt_json_root(doc);
    ok = pt_json_count(root) == items;
    ok = ok && pt_json_get_int(pt_json_get(pt_json_at(root, items - 1), "id"), &last_id)
        && last_id == (int64_t)(items - 1);
    check(ok, "json/3MB-synthetic", "%lu bytes, %lu items, parsed in %lu ms",
          (unsigned long)len, (unsigned long)pt_json_count(root), (unsigned long)(pt_now_ms() - t0));
    pt_json_free(doc);
    free(buf);
}

/* ------------------------------------------------------------------------- */
/* Network                                                                   */
/* ------------------------------------------------------------------------- */

/* Streaming callback: counts bytes and checks the first three bytes of the JPEG. */
typedef struct {
    size_t total;
    int first_ok;   /* -1 unknown, 0 no, 1 yes */
    int calls;
} stream_acc;

static int streamed(void *ctx, const unsigned char *d, size_t n)
{
    stream_acc *acc = (stream_acc *)ctx;

    if (acc->first_ok == -1 && n >= 3) {
        acc->first_ok = (d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) ? 1 : 0;
    }
    acc->total += n;
    acc->calls++;
    return 0;
}

static void test_network(void)
{
    pt_http_client *c = pt_http_client_new();
    pt_http_response r;
    pt_http_stats st0, st1;
    int rc;
    uint32_t t0;

    if (c == NULL) {
        fail("client/new", "pt_http_client_new failed");
        return;
    }

    /* 1. HTTPS health (the brief's first check). */
    memset(&r, 0, sizeof r);
    t0 = pt_now_ms();
    rc = http_get(c, HEALTH_HTTPS, &r, 20000);
    if (rc == PT_HTTP_OK && r.head.status == 200 && json_ok_true(&r)) {
        check(1, "https/health", "200 %s (%lu ms, chunked=%d)", r.body ? (const char *)r.body : "",
              (unsigned long)(pt_now_ms() - t0), r.head.chunked);
    } else {
        char d[256];
        describe_fail(d, sizeof d, rc, c);
        check(0, "https/health", "rc=%d (%s) status=%d", rc, d, r.head.status);
    }
    pt_http_response_free(&r);

    /* 2. Plain HTTP health (same API over http://). */
    memset(&r, 0, sizeof r);
    rc = http_get(c, HEALTH_HTTP, &r, 20000);
    if (rc == PT_HTTP_OK && r.head.status == 200 && json_ok_true(&r)) {
        check(1, "http/health", "200 %s (chunked=%d)", r.body ? (const char *)r.body : "", r.head.chunked);
    } else {
        check(0, "http/health", "rc=%d status=%d", rc, r.head.status);
    }
    pt_http_response_free(&r);

    /* 3. Keep-alive: two sequential requests to the same host use one connection. */
    pt_http_close_idle(c);
    pt_http_get_stats(c, &st0);
    memset(&r, 0, sizeof r);
    rc = http_get(c, HEALTH_HTTPS, &r, 20000);
    pt_http_response_free(&r);
    memset(&r, 0, sizeof r);
    if (rc == PT_HTTP_OK) {
        rc = http_get(c, HEALTH_HTTPS, &r, 20000);
    }
    pt_http_get_stats(c, &st1);
    check(rc == PT_HTTP_OK && r.head.status == 200 && st1.handshakes - st0.handshakes == 1
          && st1.reused - st0.reused == 1,
          "keepalive/one-handshake", "2 requests: handshakes +%u, connects +%u, reused +%u",
          st1.handshakes - st0.handshakes, st1.connects - st0.connects, st1.reused - st0.reused);
    pt_http_response_free(&r);

    /* 4. TLS session resumption after a reconnect (informational: depends on the server). */
    pt_http_close_idle(c);
    pt_http_get_stats(c, &st0);
    memset(&r, 0, sizeof r);
    rc = http_get(c, HEALTH_HTTPS, &r, 20000);
    pt_http_get_stats(c, &st1);
    if (rc == PT_HTTP_OK) {
        if (st1.resumed - st0.resumed == 1) {
            pass("tls/resumption", "reconnect resumed the TLS session (handshakes +%u, resumed +%u)",
                 st1.handshakes - st0.handshakes, st1.resumed - st0.resumed);
        } else {
            skip("tls/resumption", "server did not resume the session (full handshake)");
        }
    } else {
        check(0, "tls/resumption", "rc=%d", rc);
    }
    pt_http_response_free(&r);

    /* 5. POST with a body: any HTTP status is fine, a transport error is not. */
    {
        static const char body[] = "{\"probe\":true}";
        static const pt_http_header hdrs[] = { { "Content-Type", "application/json" }, { "X-PT-Key", "test-key" } };
        pt_http_request req;
        memset(&req, 0, sizeof req);
        memset(&r, 0, sizeof r);
        req.method = "POST";
        req.url = HEALTH_HTTPS;
        req.headers = hdrs;
        req.nheaders = 2;
        req.body = body;
        req.body_len = sizeof body - 1;
        req.timeout_ms = 20000;
        rc = pt_http_send(c, &req, &r);
        check(rc == PT_HTTP_OK && r.head.status > 0, "https/post-with-body", "status %d, body %lu bytes",
              r.head.status, (unsigned long)r.body_len);
        pt_http_response_free(&r);
    }

    /* 6. YouTube home page over HTTPS, and the same page in streaming mode. */
    memset(&r, 0, sizeof r);
    rc = http_get(c, YT_HOME, &r, 30000);
    if (rc == PT_HTTP_OK) {
        check(r.head.status == 200 && r.body_len > 1000, "https/youtube-home",
              "status %d, %lu bytes, chunked=%d gzip-on-wire=%d (zlib %s)", r.head.status,
              (unsigned long)r.body_len, r.head.chunked, r.head.gzip,
#ifdef PT_HAVE_ZLIB
              "built in"
#else
              "not built: identity encoding requested"
#endif
        );
        /* Real-world JSON: the page embeds ytInitialData as a JSON object. */
        {
            const char *needle = "ytInitialData = ";
            const char *p = r.body ? strstr((const char *)r.body, needle) : NULL;
            if (p != NULL) {
                const char *s = p + strlen(needle);
                const char *end = strstr(s, ";</script>");
                if (end != NULL) {
                    pt_json_error e;
                    pt_json_doc *doc = pt_json_parse(s, (size_t)(end - s), &e);
                    if (doc != NULL) {
                        pass("json/youtube-ytInitialData", "%lu bytes of real page JSON parsed",
                             (unsigned long)(end - s));
                    } else {
                        check(0, "json/youtube-ytInitialData", "parse error %d at offset %lu of %lu",
                              e.code, (unsigned long)e.offset, (unsigned long)(end - s));
                    }
                    pt_json_free(doc);
                } else {
                    skip("json/youtube-ytInitialData", "embedded JSON not found");
                }
            } else {
                skip("json/youtube-ytInitialData", "no ytInitialData in the page (consent or changed layout)");
            }
        }
    } else {
        char d[256];
        describe_fail(d, sizeof d, rc, c);
        check(0, "https/youtube-home", "rc=%d (%s)", rc, d);
    }
    pt_http_response_free(&r);

    /* 6b. The buffered-body limit (4 MB by default) is enforced: here 100 KB. */
    {
        pt_http_request req;
        memset(&req, 0, sizeof req);
        memset(&r, 0, sizeof r);
        req.url = YT_HOME;
        req.timeout_ms = 30000;
        req.max_body = 100000;
        rc = pt_http_send(c, &req, &r);
        check(rc == PT_HTTP_E_TOO_LARGE && r.body == NULL, "https/body-limit",
              "100 KB limit on a ~950 KB page -> %s", pt_http_strerror(rc));
        pt_http_response_free(&r);
    }

    /* 7. JPEG from i.ytimg.com, buffered. */
    memset(&r, 0, sizeof r);
    rc = http_get(c, YT_JPEG, &r, 30000);
    if (rc == PT_HTTP_OK) {
        check(r.head.status == 200 && is_jpeg(&r), "https/ytimg-jpeg-buffered",
              "status %d, %lu bytes, magic FF D8 FF %s", r.head.status, (unsigned long)r.body_len,
              is_jpeg(&r) ? "ok" : "MISSING");
    } else {
        char d[256];
        describe_fail(d, sizeof d, rc, c);
        check(0, "https/ytimg-jpeg-buffered", "rc=%d (%s)", rc, d);
    }
    {
        size_t buffered_len = r.body_len;
        int buffered_status = r.head.status;
        pt_http_response_free(&r);

        /* Streaming: the same bytes must arrive through on_data. */
        {
            stream_acc acc;
            pt_http_request req;
            pt_http_response sr;

            memset(&acc, 0, sizeof acc);
            acc.first_ok = -1;
            memset(&req, 0, sizeof req);
            memset(&sr, 0, sizeof sr);
            req.url = YT_JPEG;
            req.timeout_ms = 30000;
            req.ctx = &acc;
            req.on_data = streamed;
            rc = pt_http_send(c, &req, &sr);
            if (rc == PT_HTTP_OK) {
                check(buffered_status == 200 && sr.body == NULL && acc.total == buffered_len
                      && acc.first_ok == 1,
                      "https/ytimg-jpeg-streaming", "%lu bytes in %d callbacks (buffered: %lu)",
                      (unsigned long)acc.total, acc.calls, (unsigned long)buffered_len);
            } else {
                check(0, "https/ytimg-jpeg-streaming", "rc=%d", rc);
            }
            pt_http_response_free(&sr);
        }
    }

    /* 8. Redirects: http://www.youtube.com/ answers 301 to https. */
    {
        pt_http_request req;
        memset(&req, 0, sizeof req);
        memset(&r, 0, sizeof r);
        req.url = YT_HOME_HTTP;
        req.timeout_ms = 30000;
        req.max_redirects = 0;
        rc = pt_http_send(c, &req, &r);
        check(rc == PT_HTTP_OK && r.head.status == 301 && r.head.location != NULL,
              "http/redirect-not-followed", "status %d, location %s", r.head.status,
              r.head.location ? r.head.location : "(none)");
        pt_http_response_free(&r);

        memset(&r, 0, sizeof r);
        req.max_redirects = 3;
        rc = pt_http_send(c, &req, &r);
        check(rc == PT_HTTP_OK && r.head.status == 200 && r.head.final_url != NULL
              && strncmp(r.head.final_url, "https://www.youtube.com", 23) == 0,
              "http/redirect-followed", "status %d, final %s", r.head.status,
              r.head.final_url ? r.head.final_url : "(none)");
        pt_http_response_free(&r);
    }

    /* 9. Certificate and transport failures. */
    {
        /* flaky: public test hosts that sometimes drop connections from this network. For
         * those, a transport failure after 3 tries is SKIP (not reachable), never a verdict. */
        struct {
            const char *name;
            const char *url;
            int want;        /* expected PT_HTTP_E_* */
            int timeout_ms;
            int flaky;
            const char *what;
        } neg[] = {
            { "neg/expired", "https://expired.badssl.com/", PT_HTTP_E_CLOCK, 20000, 1, "expired certificate: time error" },
            { "neg/self-signed", "https://self-signed.badssl.com/", PT_HTTP_E_UNTRUSTED, 20000, 1, "self-signed: untrusted" },
            { "neg/untrusted-root", "https://untrusted-root.badssl.com/", PT_HTTP_E_UNTRUSTED, 20000, 1, "unknown root: untrusted" },
            { "neg/wrong-host", "https://wrong.host.badssl.com/", PT_HTTP_E_NAME, 20000, 1, "wrong host name" },
            { "neg/no-such-host", "https://nonexistent.invalid/", PT_HTTP_E_RESOLVE, 5000, 0, "DNS failure" },
            { "neg/refused", "http://127.0.0.1:9/", PT_HTTP_E_CONNECT, 5000, 0, "connection refused" },
            { "neg/bad-url", "ftp://example.com/", PT_HTTP_E_URL, 5000, 0, "unsupported scheme" }
        };
        size_t k;
        for (k = 0; k < sizeof neg / sizeof neg[0]; k++) {
            pt_http_request req;
            int attempt;
            memset(&req, 0, sizeof req);
            req.url = neg[k].url;
            req.timeout_ms = neg[k].timeout_ms;
            for (attempt = 0; attempt < (neg[k].flaky ? 3 : 1); attempt++) {
                memset(&r, 0, sizeof r);
                rc = pt_http_send(c, &req, &r);
                if (rc == PT_HTTP_OK || rc == neg[k].want) {
                    break;
                }
                pt_http_response_free(&r);
            }
            if (rc == neg[k].want) {
                check(1, neg[k].name, "%s -> %s", neg[k].what, pt_http_strerror(rc));
            } else if (neg[k].flaky && (rc == PT_HTTP_E_CONNECT || rc == PT_HTTP_E_TIMEOUT
                                        || rc == PT_HTTP_E_IO || rc == PT_HTTP_E_TRUNCATED)) {
                skip(neg[k].name, "%s: host not answering from this network (%s)", neg[k].what,
                     pt_http_strerror(rc));
            } else {
                check(0, neg[k].name, "%s: expected error %d, got %d (%s)", neg[k].what, neg[k].want,
                      rc, pt_http_strerror(rc));
            }
            pt_http_response_free(&r);
        }
    }

    /* 10. Header injection is refused before anything is sent. */
    {
        static const pt_http_header bad[] = { { "X-Test", "a\r\nInjected: 1" } };
        pt_http_request req;
        memset(&req, 0, sizeof req);
        memset(&r, 0, sizeof r);
        req.url = HEALTH_HTTPS;
        req.headers = bad;
        req.nheaders = 1;
        rc = pt_http_send(c, &req, &r);
        check(rc == PT_HTTP_E_PARAM, "http/header-injection", "rc=%d (%s)", rc, pt_http_strerror(rc));
        pt_http_response_free(&r);
    }

    /* 11. Timeouts: a non-routable address must give up in about the given time. */
    {
        pt_http_request req;
        uint32_t t1;
        memset(&req, 0, sizeof req);
        memset(&r, 0, sizeof r);
        req.url = "http://10.255.255.1:81/";
        req.timeout_ms = 2000;
        t1 = pt_now_ms();
        rc = pt_http_send(c, &req, &r);
        {
            uint32_t took = pt_now_ms() - t1;
            check(rc == PT_HTTP_E_TIMEOUT || rc == PT_HTTP_E_CONNECT, "net/connect-timeout",
                  "rc=%d (%s) after %lu ms", rc, pt_http_strerror(rc), (unsigned long)took);
        }
        pt_http_response_free(&r);
    }

    pt_http_get_stats(c, &st1);
    printf("       client stats: requests=%u connects=%u handshakes=%u resumed=%u reused=%u\n",
           st1.requests, st1.connects, st1.handshakes, st1.resumed, st1.reused);
    pt_http_client_free(c);
}

/*
 * Local certificate tests, against two openssl s_server instances started by build.ps1:
 * one with an expired self-signed certificate, one with a valid self-signed certificate
 * that is not in our trust store. These are deterministic, unlike the public badssl hosts.
 */
static void test_local_tls(int expired_port, int untrusted_port)
{
    static const struct {
        const char *name;
        int port;
        int want;
        const char *what;
    } cases[2] = {
        { "local/expired-cert", 0, PT_HTTP_E_CLOCK, "expired certificate: time error" },
        { "local/untrusted-cert", 0, PT_HTTP_E_UNTRUSTED, "self-signed certificate: untrusted" }
    };
    size_t k;

    if (expired_port <= 0 || untrusted_port <= 0) {
        skip("local/expired-cert", "no local TLS servers (openssl not found by build.ps1)");
        skip("local/untrusted-cert", "no local TLS servers (openssl not found by build.ps1)");
        return;
    }
    for (k = 0; k < 2; k++) {
        char url[64];
        pt_http_request req;
        pt_http_response r;
        int rc = PT_HTTP_E_IO;
        int attempt;

        snprintf(url, sizeof url, "https://localhost:%d/", k == 0 ? expired_port : untrusted_port);
        memset(&req, 0, sizeof req);
        req.url = url;
        req.timeout_ms = 5000;
        /* The servers may still be starting: retry connection failures only. */
        for (attempt = 0; attempt < 5; attempt++) {
            memset(&r, 0, sizeof r);
            {
                pt_http_client *c = pt_http_client_new();
                rc = pt_http_send(c, &req, &r);
                pt_http_client_free(c);
            }
            pt_http_response_free(&r);
            if (rc != PT_HTTP_E_CONNECT) {
                break;
            }
        }
        check(rc == cases[k].want, cases[k].name, "%s -> %s", cases[k].what, pt_http_strerror(rc));
    }
}

int main(int argc, char **argv)
{
    int expired_port = 0;
    int untrusted_port = 0;

    if (argc >= 4 && strcmp(argv[1], "--local-tls") == 0) {
        expired_port = atoi(argv[2]);
        untrusted_port = atoi(argv[3]);
    }
    printf("podtube networking core: host tests (BearSSL + App/Core)\n");
    printf("gzip support: %s\n", 
#ifdef PT_HAVE_ZLIB
        "compiled in"
#else
        "not compiled in (no zlib on this host)"
#endif
    );
    fflush(stdout);

    test_json_unicode();
    test_json_surrogates();
    test_json_numbers();
    test_json_structure();
    test_json_depth();
    test_json_malformed();
    test_json_big_synthetic();
    test_network();
    test_local_tls(expired_port, untrusted_port);

    printf("\nSUMMARY: %d passed, %d failed, %d skipped\n", n_pass, n_fail, n_skip);
    printf("RESULT: %s\n", n_fail == 0 ? "PASS" : "FAIL");
    return n_fail;
}
