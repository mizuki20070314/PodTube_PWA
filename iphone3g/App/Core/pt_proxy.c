/*
 * pt_proxy.c -- see pt_proxy.h. Portable C99 over pt_sock, pt_thread, pt_http and BearSSL's
 * HMAC-DRBG (seeded from the system RNG: /dev/urandom on Darwin, the Win32 RNG on Windows).
 */
#include "pt_proxy.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bearssl.h"
#include "pt_http.h"
#include "pt_sock.h"
#include "pt_thread.h"

#define PT_PROXY_HEAD_MAX 8192          /* request head, including the blank line */
#define PT_PROXY_PATH_MAX 96
#define PT_PROXY_RANGE_MAX 160
#define PT_PROXY_LINE_MAX 320
#define PT_PROXY_IO_TIMEOUT_MS 15000    /* client sockets: a stalled player is dropped */
#define PT_PROXY_UP_TIMEOUT_MS 15000    /* upstream socket operations */
#define PT_PROXY_ACCEPT_POLL_MS 250

/* ------------------------------------------------------------------------- */
/* state                                                                     */
/* ------------------------------------------------------------------------- */

typedef struct pt_proxy_reg {
    int used;
    char token[PT_PROXY_TOKEN_LEN];
    char *url;
    int64_t length;
    unsigned long seq;          /* last use; the smallest is evicted first */
} pt_proxy_reg;

/* Guarded by g_mu (the registry, the stats and the flags). The listener is set before the
 * accept thread starts and is not changed after that. */
static pt_mutex *g_mu = NULL;
static pt_socket g_listener = PT_INVALID_SOCKET;
static int g_started = 0;
static pt_proxy_log_fn g_log = NULL;
static pt_proxy_stats g_stats;
static pt_proxy_reg g_regs[PT_PROXY_SLOTS];
static unsigned long g_seq = 0;

static void plog(const char *line)
{
    if (g_log != NULL) {
        g_log(line);
    }
}

static int ensure_mutex(void)
{
    if (g_mu == NULL) {
        g_mu = pt_mutex_new();
    }
    return g_mu != NULL;
}

/* ------------------------------------------------------------------------- */
/* tokens and the registry                                                   */
/* ------------------------------------------------------------------------- */

static int random_token(char out[PT_PROXY_TOKEN_LEN])
{
    static const char hex[] = "0123456789abcdef";
    unsigned char raw[16];
    br_hmac_drbg_context ctx;
    br_prng_seeder seeder;
    size_t i;

    seeder = br_prng_seeder_system(NULL);
    if (seeder == NULL) {
        return -1;
    }
    br_hmac_drbg_init(&ctx, &br_sha256_vtable, NULL, 0);
    if (!seeder(&ctx.vtable)) {
        return -1;
    }
    br_hmac_drbg_generate(&ctx, raw, sizeof raw);
    for (i = 0; i < sizeof raw; i++) {
        out[2 * i] = hex[raw[i] >> 4];
        out[2 * i + 1] = hex[raw[i] & 15];
    }
    out[2 * sizeof raw] = '\0';
    return 0;
}

/* Is path exactly /v/<32 lowercase hex>.mp4 ? If so, copies the token. */
static int path_token(const char *path, char token[PT_PROXY_TOKEN_LEN])
{
    size_t i, n = strlen(path);

    if (n != 3 + 32 + 4 || memcmp(path, "/v/", 3) != 0 || memcmp(path + 35, ".mp4", 4) != 0) {
        return 0;
    }
    for (i = 0; i < 32; i++) {
        char c = path[3 + i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return 0;
        }
    }
    memcpy(token, path + 3, 32);
    token[32] = '\0';
    return 1;
}

/* Is path /h/<32 lowercase hex>/<index.m3u8 or <1 to 6 digits>.ts> ? If so, copies the token and the file name (the
 * baseline rendition of a session: a base registration, see pt_proxy_register_base). */
static int path_hls(const char *path, char token[PT_PROXY_TOKEN_LEN], char name[16])
{
    size_t i, n = strlen(path);

    if (n < 36 + 4 || memcmp(path, "/h/", 3) != 0 || path[35] != '/') {
        return 0;
    }
    for (i = 0; i < 32; i++) {
        char c = path[3 + i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
            return 0;
        }
    }
    if (strcmp(path + 36, "index.m3u8") == 0 || strcmp(path + 36, "master.m3u8") == 0) {
        strcpy(name, path + 36);
    } else {
        if (n - 36 > 9 || memcmp(path + n - 3, ".ts", 3) != 0 || n - 36 - 3 == 0) {
            return 0;
        }
        for (i = 36; i < n - 3; i++) {
            if (path[i] < '0' || path[i] > '9') {
                return 0;
            }
        }
        memcpy(name, path + 36, n - 36);
        name[n - 36] = '\0';
    }
    memcpy(token, path + 3, 32);
    token[32] = '\0';
    return 1;
}

/* Copies the URL and length of a registration into the caller's buffers. 1 if found. */
static int registry_find(const char *token, char *url_out, size_t url_cap, int64_t *len_out)
{
    size_t i;
    int found = 0;

    pt_mutex_lock(g_mu);
    for (i = 0; i < PT_PROXY_SLOTS; i++) {
        if (g_regs[i].used && strcmp(g_regs[i].token, token) == 0) {
            if (strlen(g_regs[i].url) < url_cap) {
                strcpy(url_out, g_regs[i].url);
                *len_out = g_regs[i].length;
                g_regs[i].seq = ++g_seq;
                found = 1;
            }
            break;
        }
    }
    pt_mutex_unlock(g_mu);
    return found;
}

/* ------------------------------------------------------------------------- */
/* request parsing                                                           */
/* ------------------------------------------------------------------------- */

static int ieq_n(const char *a, const char *b, size_t n)
{
    size_t i;

    for (i = 0; i < n; i++) {
        char x = a[i];
        char y = b[i];
        if (x >= 'A' && x <= 'Z') {
            x = (char)(x + ('a' - 'A'));
        }
        if (y >= 'A' && y <= 'Z') {
            y = (char)(y + ('a' - 'A'));
        }
        if (x != y) {
            return 0;
        }
    }
    return 1;
}

/* Reads the request head up to and including the blank line. -1 on a closed, stalled or oversized head. */
static int read_head(pt_socket s, char *buf, size_t cap)
{
    size_t len = 0;

    for (;;) {
        int n;

        if (len + 1 >= cap) {
            return -1;
        }
        n = pt_sock_recv(s, buf + len, cap - 1 - len);
        if (n <= 0) {
            return -1;
        }
        len += (size_t)n;
        buf[len] = '\0';
        if (strstr(buf, "\r\n\r\n") != NULL) {
            return 0;
        }
    }
}

/* The value of the first header with this name (case-insensitive, trimmed) in out. 1 if found. */
static int header_value(const char *head, const char *name, char *out, size_t cap)
{
    const char *p = strstr(head, "\r\n");
    size_t nl = strlen(name);

    while (p != NULL) {
        const char *line = p + 2;
        const char *eol = strstr(line, "\r\n");
        const char *colon = NULL;
        const char *q;
        const char *v;
        size_t n;

        if (eol == NULL || line == eol) {
            break;
        }
        for (q = line; q < eol; q++) {
            if (*q == ':') {
                colon = q;
                break;
            }
        }
        if (colon != NULL && (size_t)(colon - line) == nl && ieq_n(line, name, nl)) {
            v = colon + 1;
            while (v < eol && (*v == ' ' || *v == '\t')) {
                v++;
            }
            n = (size_t)(eol - v);
            while (n > 0 && (v[n - 1] == ' ' || v[n - 1] == '\t')) {
                n--;
            }
            if (n + 1 > cap) {
                return 0;
            }
            memcpy(out, v, n);
            out[n] = '\0';
            return 1;
        }
        p = eol;
    }
    return 0;
}

/* A single byte range: "bytes=" then digits and at most one '-' with a digit somewhere. */
static int range_valid(const char *v)
{
    const char *p;
    int digits = 0;
    int dash = 0;

    if (strlen(v) < 7 || !ieq_n(v, "bytes=", 6)) {
        return 0;
    }
    for (p = v + 6; *p != '\0'; p++) {
        if (*p >= '0' && *p <= '9') {
            digits++;
        } else if (*p == '-' && !dash) {
            dash = 1;
        } else {
            return 0;
        }
    }
    return dash && digits > 0;
}

static const char *reason_of(int status)
{
    switch (status) {
        case 200: return "OK";
        case 206: return "Partial Content";
        case 400: return "Bad Request";
        case 403: return "Forbidden";
        case 404: return "Not Found";
        case 405: return "Method Not Allowed";
        case 416: return "Range Not Satisfiable";
        case 500: return "Internal Server Error";
        case 502: return "Bad Gateway";
        case 503: return "Service Unavailable";
        case 504: return "Gateway Timeout";
        default: return (status >= 300 && status < 400) ? "Redirect" : "Upstream Error";
    }
}

static int send_all(pt_socket s, const char *p, size_t n)
{
    while (n > 0) {
        int w = pt_sock_send(s, p, n);
        if (w <= 0) {
            return -1;
        }
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

/* A status line with no body. */
static void send_status(pt_socket s, int status)
{
    char buf[160];
    int n = snprintf(buf, sizeof buf, "HTTP/1.1 %d %s\r\nContent-Length: 0\r\nConnection: close\r\n\r\n",
                     status, reason_of(status));

    if (n > 0 && (size_t)n < sizeof buf) {
        send_all(s, buf, (size_t)n);
    }
}

/* ------------------------------------------------------------------------- */
/* relay                                                                     */
/* ------------------------------------------------------------------------- */

typedef struct relay {
    pt_socket client;
    int head_sent;       /* the status line and headers are on the wire */
    int client_failed;   /* a write to the player failed: the player has gone */
    int status;          /* upstream status, or the status we answered with */
    int64_t bytes;       /* body bytes written to the player */
    const char *ctype;   /* Content-Type of the answer (NULL: video/mp4) */
} relay;

static const char *http_header(const pt_http_head *h, const char *name)
{
    size_t i, nl = strlen(name);

    for (i = 0; i < h->nheaders; i++) {
        const char *n = h->headers[i].name;
        if (n != NULL && strlen(n) == nl && ieq_n(n, name, nl)) {
            return h->headers[i].value;
        }
    }
    return NULL;
}

static int relay_headers(void *ctx, const pt_http_head *head)
{
    relay *r = (relay *)ctx;
    char buf[1024];
    int n;

    r->status = head->status;
    if (head->status != 200 && head->status != 206) {
        /* answer with upstream's status and no body; a non-zero return stops the transfer */
        send_status(r->client, head->status);
        r->head_sent = 1;
        return 1;
    }
    n = snprintf(buf, sizeof buf, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nAccept-Ranges: bytes\r\n",
                 head->status, reason_of(head->status), (r->ctype != NULL) ? r->ctype : "video/mp4");
    if (head->content_length >= 0) {
        n += snprintf(buf + n, sizeof buf - (size_t)n, "Content-Length: %lld\r\n",
                      (long long)head->content_length);
    }
    if (head->status == 206) {
        const char *cr = http_header(head, "content-range");
        if (cr != NULL && strlen(cr) < 200) {
            n += snprintf(buf + n, sizeof buf - (size_t)n, "Content-Range: %s\r\n", cr);
        }
    }
    n += snprintf(buf + n, sizeof buf - (size_t)n, "Connection: close\r\n\r\n");
    if (n <= 0 || (size_t)n >= sizeof buf) {
        return 1;
    }
    r->head_sent = 1;
    if (send_all(r->client, buf, (size_t)n) != 0) {
        r->client_failed = 1;
        return 1;
    }
    return 0;
}

static int relay_data(void *ctx, const unsigned char *data, size_t len)
{
    relay *r = (relay *)ctx;

    if (r->client_failed) {
        return 1;
    }
    if (send_all(r->client, (const char *)data, len) != 0) {
        r->client_failed = 1;
        return 1;
    }
    r->bytes += (int64_t)len;
    return 0;
}

/* ------------------------------------------------------------------------- */
/* one connection                                                            */
/* ------------------------------------------------------------------------- */

static void log_line(const char *method, const char *token, const char *range, int status,
                     int64_t bytes, uint32_t ms, const char *end)
{
    char line[PT_PROXY_LINE_MAX];

    snprintf(line, sizeof line, "PTPROXY %s tok=%.6s range=%s status=%d bytes=%lld ms=%lu end=%s",
             method, (token != NULL) ? token : "-", (range != NULL) ? range : "-", status,
             (long long)bytes, (unsigned long)ms, end);
    plog(line);
}

static void count_answer(int status)
{
    pt_mutex_lock(g_mu);
    g_stats.requests++;
    g_stats.last_status = status;
    if (status == 200 || status == 206) {
        g_stats.relayed++;
    }
    pt_mutex_unlock(g_mu);
}

static void serve(pt_socket s)
{
    char head[PT_PROXY_HEAD_MAX];
    char path[PT_PROXY_PATH_MAX];
    char method[8];
    char url[PT_PROXY_MAX_URL + 1];
    char token[PT_PROXY_TOKEN_LEN];
    char name[16];
    char range[PT_PROXY_RANGE_MAX];
    char hdr_range[PT_PROXY_RANGE_MAX + 16];
    const char *sp1;
    const char *sp2;
    int64_t length = 0;
    int have_range = 0;
    int is_head;
    uint32_t t0 = pt_now_ms();
    relay r;

    memset(&r, 0, sizeof r);
    r.client = s;
    if (read_head(s, head, sizeof head) != 0) {
        return;   /* nothing usable arrived: the connection is simply closed */
    }
    sp1 = strchr(head, ' ');
    sp2 = (sp1 != NULL) ? strchr(sp1 + 1, ' ') : NULL;
    if (sp1 == NULL || sp2 == NULL || (size_t)(sp1 - head) >= sizeof method
        || (size_t)(sp2 - sp1 - 1) >= sizeof path) {
        send_status(s, 400);
        count_answer(400);
        log_line("-", NULL, NULL, 400, 0, pt_now_ms() - t0, "bad-request");
        return;
    }
    memcpy(method, head, (size_t)(sp1 - head));
    method[sp1 - head] = '\0';
    memcpy(path, sp1 + 1, (size_t)(sp2 - sp1 - 1));
    path[sp2 - sp1 - 1] = '\0';

    if (strcmp(method, "GET") == 0) {
        is_head = 0;
    } else if (strcmp(method, "HEAD") == 0) {
        is_head = 1;
    } else {
        send_status(s, 405);
        count_answer(405);
        log_line(method, NULL, NULL, 405, 0, pt_now_ms() - t0, "method");
        return;
    }
    if (path_hls(path, token, name)) {
        /* /h/<token>/index.m3u8 or /h/<token>/<n>.ts: the base of the registration plus the file name (the baseline
         * rendition, read by the movie player through this proxy). GET only. */
        int64_t base_len = 0;

        if (is_head || !registry_find(token, url, sizeof url, &base_len) || base_len != -1
            || strlen(url) + strlen(name) >= sizeof url) {
            send_status(s, is_head ? 405 : 404);
            count_answer(is_head ? 405 : 404);
            log_line(method, token, NULL, is_head ? 405 : 404, 0, pt_now_ms() - t0, "hls-refused");
            return;
        }
        strcat(url, name);
        r.ctype = (strcmp(name, "index.m3u8") == 0 || strcmp(name, "master.m3u8") == 0)
                      ? "application/vnd.apple.mpegurl" : "video/mp2t";
    } else if (!path_token(path, token) || !registry_find(token, url, sizeof url, &length) || length < 0) {
        send_status(s, 404);
        count_answer(404);
        log_line(method, path_token(path, token) ? token : NULL, NULL, 404, 0, pt_now_ms() - t0, "no-such-token");
        return;
    }
    if (header_value(head, "range", range, sizeof range)) {
        if (range_valid(range)) {
            have_range = 1;
        } else {
            range[0] = '\0';   /* not a single byte range: answer the whole file */
        }
    }

    if (is_head) {
        char buf[320];
        int n = snprintf(buf, sizeof buf, "HTTP/1.1 200 OK\r\nContent-Type: video/mp4\r\n"
                         "Accept-Ranges: bytes\r\nContent-Length: %lld\r\nConnection: close\r\n\r\n",
                         (long long)length);
        if (n > 0 && (size_t)n < sizeof buf) {
            send_all(s, buf, (size_t)n);
        }
        count_answer(200);
        log_line("HEAD", token, have_range ? range : "-", 200, 0, pt_now_ms() - t0, "ok");
        return;
    }

    /* GET: the upstream request carries the player's range; identity coding (video is not compressed) */
    {
        pt_http_client *client = pt_http_client_new();
        pt_http_header hdrs[2];
        size_t nh = 0;
        pt_http_request req;
        pt_http_response resp;
        int rc;
        const char *end;

        if (client == NULL) {
            send_status(s, 503);
            count_answer(503);
            log_line(method, token, have_range ? range : "-", 503, 0, pt_now_ms() - t0, "no-memory");
            return;
        }
        if (have_range) {
            snprintf(hdr_range, sizeof hdr_range, "bytes=%s", range + 6);
            hdrs[nh].name = "Range";
            hdrs[nh++].value = hdr_range;
        }
        hdrs[nh].name = "Accept-Encoding";
        hdrs[nh++].value = "identity";

        memset(&req, 0, sizeof req);
        memset(&resp, 0, sizeof resp);
        req.method = "GET";
        req.url = url;
        req.headers = hdrs;
        req.nheaders = nh;
        req.timeout_ms = PT_PROXY_UP_TIMEOUT_MS;
        req.max_redirects = 0;
        req.on_headers = relay_headers;
        req.on_data = relay_data;
        req.ctx = &r;

        rc = pt_http_send(client, &req, &resp);
        pt_http_response_free(&resp);
        pt_http_client_free(client);

        if (rc == PT_HTTP_OK) {
            end = "ok";
        } else if (r.client_failed) {
            end = "client-closed";
        } else if (rc == PT_HTTP_E_ABORTED && r.head_sent) {
            end = "upstream-status";       /* answered with upstream's error status: no body */
        } else if (!r.head_sent) {
            r.status = (rc == PT_HTTP_E_TIMEOUT) ? 504 : 502;
            send_status(s, r.status);
            end = (rc == PT_HTTP_E_TIMEOUT) ? "upstream-timeout" : "upstream-error";
        } else {
            end = "upstream-cut";         /* the body was cut short: nothing more can be said to the player */
        }
        count_answer(r.status);
        log_line(method, token, have_range ? range : "-", r.status, r.bytes, pt_now_ms() - t0, end);
    }
}

/* ------------------------------------------------------------------------- */
/* threads                                                                   */
/* ------------------------------------------------------------------------- */

typedef struct conn_arg {
    pt_socket sock;
} conn_arg;

static void conn_main(void *arg)
{
    conn_arg *a = (conn_arg *)arg;
    pt_socket s = a->sock;

    free(a);
    serve(s);
    pt_sock_close(s);
    pt_mutex_lock(g_mu);
    if (g_stats.active > 0) {
        g_stats.active--;
    }
    pt_mutex_unlock(g_mu);
}

static void admit(pt_socket c)
{
    conn_arg *a;
    int refuse = 0;

    pt_sock_set_timeout_ms(c, PT_PROXY_IO_TIMEOUT_MS);
    pt_mutex_lock(g_mu);
    if (g_stats.active >= PT_PROXY_MAX_CONN) {
        refuse = 1;
        g_stats.refused++;
        g_stats.requests++;
        g_stats.last_status = 503;
    } else {
        g_stats.active++;
    }
    pt_mutex_unlock(g_mu);
    if (refuse) {
        send_status(c, 503);
        pt_sock_close(c);
        log_line("-", NULL, NULL, 503, 0, 0, "too-many-connections");
        return;
    }
    a = (conn_arg *)malloc(sizeof *a);
    if (a == NULL) {
        pt_sock_close(c);
        pt_mutex_lock(g_mu);
        if (g_stats.active > 0) {
            g_stats.active--;
        }
        pt_mutex_unlock(g_mu);
        return;
    }
    a->sock = c;
    if (pt_thread_start(conn_main, a) != 0) {
        free(a);
        pt_sock_close(c);
        pt_mutex_lock(g_mu);
        if (g_stats.active > 0) {
            g_stats.active--;
        }
        pt_mutex_unlock(g_mu);
    }
}

static void accept_main(void *arg)
{
    (void)arg;
    for (;;) {
        int r = pt_sock_poll_readable(g_listener, PT_PROXY_ACCEPT_POLL_MS);
        pt_socket c;

        if (r < 0) {
            pt_sleep_ms(100);
            continue;
        }
        if (r == 0) {
            continue;
        }
        c = pt_sock_accept(g_listener);
        if (c != PT_INVALID_SOCKET) {
            admit(c);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* public API                                                                */
/* ------------------------------------------------------------------------- */

int pt_proxy_start(unsigned short *port_out)
{
    unsigned short port = 0;
    int rc = PT_PROXY_OK;

    if (!ensure_mutex()) {
        return PT_PROXY_E_NOMEM;
    }
    pt_mutex_lock(g_mu);
    if (!g_started) {
        pt_socket l = pt_sock_listen_loopback(&port);

        if (l == PT_INVALID_SOCKET) {
            rc = PT_PROXY_E_SOCKET;
        } else if (pt_thread_start(accept_main, NULL) != 0) {
            pt_sock_close(l);
            rc = PT_PROXY_E_SOCKET;
        } else {
            g_listener = l;
            g_stats.port = port;
            g_started = 1;
        }
    }
    if (rc == PT_PROXY_OK && port_out != NULL) {
        *port_out = (unsigned short)g_stats.port;
    }
    pt_mutex_unlock(g_mu);
    return rc;
}

/* content_length > 0: a file of that length (/v/<token>.mp4); -1: a base URL (/h/<token>/<name>, see path_hls). */
static int register_any(const char *url, int64_t content_length, char token_out[PT_PROXY_TOKEN_LEN])
{
    char tok[PT_PROXY_TOKEN_LEN];
    char *copy;
    size_t n, i, slot = 0;
    int free_slot = -1;

    if (url == NULL || token_out == NULL || content_length == 0 || content_length < -1) {
        return PT_PROXY_E_PARAM;
    }
    n = strlen(url);
    if (n == 0 || n > PT_PROXY_MAX_URL) {
        return PT_PROXY_E_PARAM;
    }
    if (strncmp(url, "https://", 8) != 0 && strncmp(url, "http://", 7) != 0) {
        return PT_PROXY_E_PARAM;
    }
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)url[i];
        if (c <= 0x20 || c >= 0x7f) {
            return PT_PROXY_E_PARAM;
        }
    }
    if (!ensure_mutex()) {
        return PT_PROXY_E_NOMEM;
    }
    if (random_token(tok) != 0) {
        return PT_PROXY_E_RANDOM;
    }
    copy = (char *)malloc(n + 1);
    if (copy == NULL) {
        return PT_PROXY_E_NOMEM;
    }
    memcpy(copy, url, n + 1);

    pt_mutex_lock(g_mu);
    for (i = 0; i < PT_PROXY_SLOTS; i++) {
        if (!g_regs[i].used) {
            free_slot = (int)i;
            break;
        }
    }
    if (free_slot >= 0) {
        slot = (size_t)free_slot;
    } else {
        for (i = 1; i < PT_PROXY_SLOTS; i++) {
            if (g_regs[i].seq < g_regs[slot].seq) {
                slot = i;
            }
        }
        free(g_regs[slot].url);
    }
    g_regs[slot].used = 1;
    memcpy(g_regs[slot].token, tok, PT_PROXY_TOKEN_LEN);
    g_regs[slot].url = copy;
    g_regs[slot].length = content_length;
    g_regs[slot].seq = ++g_seq;
    pt_mutex_unlock(g_mu);

    memcpy(token_out, tok, PT_PROXY_TOKEN_LEN);
    return PT_PROXY_OK;
}

int pt_proxy_register(const char *url, int64_t content_length, char token_out[PT_PROXY_TOKEN_LEN])
{
    if (content_length <= 0) {
        return PT_PROXY_E_PARAM;
    }
    return register_any(url, content_length, token_out);
}

int pt_proxy_register_base(const char *base_url, char token_out[PT_PROXY_TOKEN_LEN])
{
    size_t n = (base_url != NULL) ? strlen(base_url) : 0;

    if (n == 0 || base_url[n - 1] != '/') {
        return PT_PROXY_E_PARAM;
    }
    return register_any(base_url, -1, token_out);
}

void pt_proxy_unregister(const char *token)
{
    size_t i;

    if (token == NULL || g_mu == NULL) {
        return;
    }
    pt_mutex_lock(g_mu);
    for (i = 0; i < PT_PROXY_SLOTS; i++) {
        if (g_regs[i].used && strcmp(g_regs[i].token, token) == 0) {
            free(g_regs[i].url);
            g_regs[i].url = NULL;
            g_regs[i].used = 0;
            break;
        }
    }
    pt_mutex_unlock(g_mu);
}

void pt_proxy_get_stats(pt_proxy_stats *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof *out);
    if (g_mu == NULL) {
        return;
    }
    pt_mutex_lock(g_mu);
    *out = g_stats;
    pt_mutex_unlock(g_mu);
}

void pt_proxy_set_log(pt_proxy_log_fn fn)
{
    g_log = fn;
}

const char *pt_proxy_strerror(int err)
{
    switch (err) {
        case PT_PROXY_OK: return "ok";
        case PT_PROXY_E_PARAM: return "not an http(s) URL, too long, or no length";
        case PT_PROXY_E_NOMEM: return "out of memory";
        case PT_PROXY_E_SOCKET: return "the local listener could not be started";
        case PT_PROXY_E_RANDOM: return "no random bytes for a token";
        default: return "unknown proxy error";
    }
}
