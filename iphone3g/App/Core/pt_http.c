/*
 * pt_http.c -- HTTP/1.1 client over pt_tls (see pt_http.h).
 */
#include "pt_http.h"
#include "pt_sock.h"
#include "pt_tls.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef PT_HAVE_ZLIB
#  include <zlib.h>
#endif

#define PT_HTTP_DEFAULT_TIMEOUT_MS 20000
#define PT_HTTP_DEFAULT_MAX_BODY (4u * 1024u * 1024u)
#define PT_HTTP_MAX_HEAD_BYTES (64u * 1024u)
#define PT_HTTP_MAX_LINE 8192u
#define PT_HTTP_MAX_HEADERS 256u
#define PT_HTTP_MAX_POOL 4
#define PT_HTTP_POOL_IDLE_MS 15000u
#define PT_HTTP_RBUF_SIZE 16384
#define PT_HTTP_MAX_REDIRECTS 3
#define PT_HTTP_MAX_URL 4096
#define PT_HTTP_HOST_MAX 254
#define PT_HTTP_USER_AGENT "PodTube/1.0"

/* ------------------------------------------------------------------------- */
/* Growable byte buffer                                                      */
/* ------------------------------------------------------------------------- */

typedef struct {
    unsigned char *p;
    size_t len;
    size_t cap;
} pt_buf;

static int buf_reserve(pt_buf *b, size_t extra)
{
    size_t need;
    size_t ncap;
    unsigned char *np;

    if (extra > SIZE_MAX - b->len) {
        return -1;
    }
    need = b->len + extra;
    if (need <= b->cap) {
        return 0;
    }
    ncap = b->cap ? b->cap : 256;
    while (ncap < need) {
        if (ncap > SIZE_MAX / 2) {
            ncap = need;
            break;
        }
        ncap *= 2;
    }
    np = (unsigned char *)realloc(b->p, ncap);
    if (np == NULL) {
        return -1;
    }
    b->p = np;
    b->cap = ncap;
    return 0;
}

static int buf_put(pt_buf *b, const void *data, size_t n)
{
    if (buf_reserve(b, n) != 0) {
        return -1;
    }
    if (n > 0) {
        memcpy(b->p + b->len, data, n);
    }
    b->len += n;
    return 0;
}

static int buf_puts(pt_buf *b, const char *s)
{
    return buf_put(b, s, strlen(s));
}

static void buf_free(pt_buf *b)
{
    free(b->p);
    b->p = NULL;
    b->len = 0;
    b->cap = 0;
}

#define PUTS_OR_NOMEM(b, s) do { if (buf_puts((b), (s)) != 0) { return PT_HTTP_E_NOMEM; } } while (0)

/* ------------------------------------------------------------------------- */
/* Small string helpers                                                      */
/* ------------------------------------------------------------------------- */

static int ieq(const char *a, const char *b)
{
    for (;;) {
        unsigned char ca = (unsigned char)*a++;
        unsigned char cb = (unsigned char)*b++;
        if (tolower(ca) != tolower(cb)) {
            return 0;
        }
        if (ca == '\0') {
            return 1;
        }
    }
}

static int ci_prefix(const char *s, const char *prefix)
{
    while (*prefix != '\0') {
        if (*s == '\0' || tolower((unsigned char)*s) != (unsigned char)*prefix) {
            return 0;
        }
        s++;
        prefix++;
    }
    return 1;
}

static int is_tchar(unsigned char c)
{
    if (c <= 32 || c >= 127) {
        return 0;
    }
    return strchr("()<>@,;:\\\"/[]?={}", c) == NULL;
}

static int token_ok(const char *s)
{
    if (*s == '\0') {
        return 0;
    }
    for (; *s != '\0'; s++) {
        if (!is_tchar((unsigned char)*s)) {
            return 0;
        }
    }
    return 1;
}

static int header_value_ok(const char *s)
{
    for (; *s != '\0'; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '\t') {
            continue;
        }
        if (c < 32 || c == 127) {
            return 0;
        }
    }
    return 1;
}

/* Copy the first token of a comma-separated list (lower-cased, trimmed) into out.
 * Returns a pointer past the separator, or NULL when the list is exhausted. */
static const char *next_list_token(const char *s, char *out, size_t outsz)
{
    size_t n = 0;

    while (*s == ' ' || *s == '\t' || *s == ',') {
        s++;
    }
    if (*s == '\0') {
        return NULL;
    }
    while (*s != '\0' && *s != ',') {
        if (*s != ' ' && *s != '\t') {
            if (n + 1 < outsz) {
                out[n++] = (char)tolower((unsigned char)*s);
            }
        }
        s++;
    }
    out[n] = '\0';
    return s;
}

/* ------------------------------------------------------------------------- */
/* URLs                                                                      */
/* ------------------------------------------------------------------------- */

typedef struct {
    int tls;
    unsigned int port;
    char host[PT_HTTP_HOST_MAX + 1];
    char path[PT_HTTP_MAX_URL];   /* path and query, always starts with '/' */
} pt_url;

static int url_parse(const char *url, pt_url *u)
{
    const char *p;
    const char *hstart;
    size_t hl;
    size_t i;
    unsigned long port = 0;
    size_t plen;

    if (url == NULL || strlen(url) >= PT_HTTP_MAX_URL) {
        return PT_HTTP_E_URL;
    }
    for (i = 0; url[i] != '\0'; i++) {
        unsigned char c = (unsigned char)url[i];
        if (c <= 32 || c >= 127) {
            return PT_HTTP_E_URL;
        }
    }
    if (ci_prefix(url, "https://")) {
        u->tls = 1;
        p = url + 8;
    } else if (ci_prefix(url, "http://")) {
        u->tls = 0;
        p = url + 7;
    } else {
        return PT_HTTP_E_URL;
    }
    hstart = p;
    while (*p != '\0' && *p != '/' && *p != '?' && *p != '#' && *p != ':') {
        p++;
    }
    hl = (size_t)(p - hstart);
    if (hl == 0 || hl > PT_HTTP_HOST_MAX || memchr(hstart, '@', hl) != NULL || memchr(hstart, '[', hl) != NULL) {
        return PT_HTTP_E_URL;   /* no user info, no IPv6 literals */
    }
    for (i = 0; i < hl; i++) {
        u->host[i] = (char)tolower((unsigned char)hstart[i]);
    }
    u->host[hl] = '\0';

    u->port = u->tls ? 443u : 80u;
    if (*p == ':') {
        const char *d = ++p;
        while (*p >= '0' && *p <= '9') {
            port = port * 10 + (unsigned long)(*p - '0');
            if (port > 65535ul) {
                return PT_HTTP_E_URL;
            }
            p++;
        }
        if (p == d || port == 0) {
            return PT_HTTP_E_URL;
        }
        u->port = (unsigned int)port;
    }
    if (*p == '/' || *p == '?') {
        const char *end = p;
        while (*end != '\0' && *end != '#') {
            end++;
        }
        if (*p == '?') {
            u->path[0] = '/';
            plen = 1;
        } else {
            plen = 0;
        }
        if (plen + (size_t)(end - p) >= sizeof u->path) {
            return PT_HTTP_E_URL;
        }
        memcpy(u->path + plen, p, (size_t)(end - p));
        u->path[plen + (size_t)(end - p)] = '\0';
    } else {
        /* end of string, '#', or junk after the port (rejected below) */
        if (*p != '\0' && *p != '#') {
            return PT_HTTP_E_URL;
        }
        strcpy(u->path, "/");
    }
    return PT_HTTP_OK;
}

/* Resolve a Location value against the URL it came from. out gets an absolute URL. */
static int url_resolve(const char *base, const char *loc, char *out, size_t outsz)
{
    size_t n;
    const char *hs;
    const char *he;
    const char *path_end;
    size_t prefix_len;

    if (ci_prefix(loc, "http://") || ci_prefix(loc, "https://")) {
        n = strlen(loc);
        if (n >= outsz) {
            return -1;
        }
        memcpy(out, loc, n + 1);
        return 0;
    }
    hs = strstr(base, "://");
    if (hs == NULL) {
        return -1;
    }
    hs += 3;
    he = hs;
    while (*he != '\0' && *he != '/' && *he != '?' && *he != '#') {
        he++;
    }
    prefix_len = (size_t)(he - base);   /* "scheme://host[:port]" */

    if (loc[0] == '/' && loc[1] == '/') {          /* scheme-relative */
        size_t scheme_len = (size_t)(hs - base) - 3;
        n = strlen(loc);
        if (scheme_len + 1 + n >= outsz) {
            return -1;
        }
        memcpy(out, base, scheme_len);
        out[scheme_len] = ':';
        memcpy(out + scheme_len + 1, loc, n + 1);
        return 0;
    }
    if (loc[0] == '/') {                          /* absolute path */
        n = strlen(loc);
        if (prefix_len + n >= outsz) {
            return -1;
        }
        memcpy(out, base, prefix_len);
        memcpy(out + prefix_len, loc, n + 1);
        return 0;
    }
    /* Relative path: keep the directory of the base path. */
    path_end = he;
    while (*path_end != '\0' && *path_end != '?' && *path_end != '#') {
        path_end++;
    }
    {
        const char *slash = path_end;
        size_t dir_len;
        while (slash > he && slash[-1] != '/') {
            slash--;
        }
        dir_len = (size_t)(slash - he);
        if (dir_len == 0) {
            dir_len = 1;   /* base path is "" or "/..." without a slash before the query */
            n = strlen(loc);
            if (prefix_len + 1 + n >= outsz) {
                return -1;
            }
            memcpy(out, base, prefix_len);
            out[prefix_len] = '/';
            memcpy(out + prefix_len + 1, loc, n + 1);
            return 0;
        }
        n = strlen(loc);
        if (prefix_len + dir_len + n >= outsz) {
            return -1;
        }
        memcpy(out, base, prefix_len + dir_len);
        memcpy(out + prefix_len + dir_len, loc, n + 1);
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Response heads                                                            */
/* ------------------------------------------------------------------------- */

typedef struct {
    size_t noff;
    size_t nlen;
    size_t voff;
    size_t vlen;
} hdr_ref;

typedef struct {
    pt_http_head h;        /* public fields; strings point into store / hdrs */
    pt_buf store;          /* "name\0value\0" pairs */
    pt_http_header *hdrs;
    hdr_ref *refs;
    size_t nrefs;
    size_t refs_cap;
    pt_buf line;           /* scratch line buffer */
    int http10;
    int conn_close;
    int conn_keepalive;
} head_t;

/* What exchange() hands to pt_http_send. */
typedef struct {
    pt_tls_conn *conn;   /* NULL once returned to the pool or closed */
    int reused;
    unsigned char *rbuf;
    size_t rpos;
    size_t rend;
    size_t rtotal;
    int eof;
} exch_t;

/* Owned by pt_http_response.storage. */
typedef struct {
    unsigned char *strs;
    pt_http_header *hdrs;
    char *url;
} head_store;

static void head_init(head_t *h)
{
    memset(h, 0, sizeof *h);
    h->h.content_length = -1;
    h->h.status = 0;
}

static void head_reset_fields(head_t *h)
{
    h->store.len = 0;
    h->nrefs = 0;
    h->h.content_length = -1;
    h->h.chunked = 0;
    h->h.gzip = 0;
    h->h.content_type = NULL;
    h->h.location = NULL;
    h->conn_close = 0;
    h->conn_keepalive = 0;
}

static void head_free(head_t *h)
{
    buf_free(&h->store);
    buf_free(&h->line);
    free(h->hdrs);
    free(h->refs);
    h->hdrs = NULL;
    h->refs = NULL;
    h->nrefs = 0;
    h->refs_cap = 0;
}

/* ------------------------------------------------------------------------- */
/* Reading from the connection                                               */
/* ------------------------------------------------------------------------- */

static int map_tls(int e)
{
    switch (e) {
    case PT_TLS_E_PARAM:     return PT_HTTP_E_PARAM;
    case PT_TLS_E_NOMEM:     return PT_HTTP_E_NOMEM;
    case PT_TLS_E_RESOLVE:   return PT_HTTP_E_RESOLVE;
    case PT_TLS_E_CONNECT:   return PT_HTTP_E_CONNECT;
    case PT_TLS_E_TIMEOUT:   return PT_HTTP_E_TIMEOUT;
    case PT_TLS_E_CLOCK:     return PT_HTTP_E_CLOCK;
    case PT_TLS_E_UNTRUSTED: return PT_HTTP_E_UNTRUSTED;
    case PT_TLS_E_NAME:      return PT_HTTP_E_NAME;
    case PT_TLS_E_CERT:      return PT_HTTP_E_CERT;
    case PT_TLS_E_HANDSHAKE: return PT_HTTP_E_TLS;
    case PT_TLS_E_CLOSED:    return PT_HTTP_E_IO;
    case PT_TLS_E_IO:
    default:                 return PT_HTTP_E_IO;
    }
}

/* Returns 1 (bytes available), 0 (end of stream), or -code (a PT_HTTP_E_* error). */
static int rd_fill(exch_t *ex, pt_tls_conn *conn)
{
    int n;

    if (ex->rpos < ex->rend) {
        return 1;
    }
    if (ex->eof) {
        return 0;
    }
    n = pt_tls_read(conn, ex->rbuf, PT_HTTP_RBUF_SIZE);
    if (n < 0) {
        return -map_tls(pt_tls_error(conn));
    }
    if (n == 0) {
        ex->eof = 1;
        return 0;
    }
    ex->rpos = 0;
    ex->rend = (size_t)n;
    ex->rtotal += (size_t)n;
    return 1;
}

/* Read one line (LF or CRLF terminated) into line, without the terminator. */
static int rd_line(exch_t *ex, pt_tls_conn *conn, pt_buf *line, size_t max)
{
    line->len = 0;
    for (;;) {
        int f = rd_fill(ex, conn);
        const unsigned char *p;
        const unsigned char *nl;
        size_t avail;
        size_t take;

        if (f < 0) {
            return -f;
        }
        if (f == 0) {
            return PT_HTTP_E_TRUNCATED;
        }
        p = ex->rbuf + ex->rpos;
        avail = ex->rend - ex->rpos;
        nl = (const unsigned char *)memchr(p, '\n', avail);
        take = (nl != NULL) ? (size_t)(nl - p) + 1 : avail;
        if (line->len + take > max) {
            return PT_HTTP_E_TOO_LARGE;
        }
        if (buf_put(line, p, take) != 0) {
            return PT_HTTP_E_NOMEM;
        }
        ex->rpos += take;
        if (nl != NULL) {
            if (line->len > 0 && line->p[line->len - 1] == '\n') {
                line->len--;
            }
            if (line->len > 0 && line->p[line->len - 1] == '\r') {
                line->len--;
            }
            return PT_HTTP_OK;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Parsing the response head                                                 */
/* ------------------------------------------------------------------------- */

static int parse_status_line(head_t *h)
{
    const unsigned char *s = h->line.p;
    size_t n = h->line.len;

    if (n < 12 || memcmp(s, "HTTP/1.", 7) != 0 || s[8] != ' ') {
        return PT_HTTP_E_PROTO;
    }
    if (s[7] != '0' && s[7] != '1') {
        return PT_HTTP_E_PROTO;
    }
    h->http10 = (s[7] == '0');
    if (!(s[9] >= '0' && s[9] <= '9' && s[10] >= '0' && s[10] <= '9' && s[11] >= '0' && s[11] <= '9')) {
        return PT_HTTP_E_PROTO;
    }
    h->h.status = (s[9] - '0') * 100 + (s[10] - '0') * 10 + (s[11] - '0');
    if (h->h.status < 100) {
        return PT_HTTP_E_PROTO;
    }
    return PT_HTTP_OK;
}

static int add_header_line(head_t *h)
{
    const unsigned char *line = h->line.p;
    size_t len = h->line.len;
    const unsigned char *colon;
    const unsigned char *name_end;
    const unsigned char *vstart;
    const unsigned char *vend;
    size_t i;
    size_t noff;
    size_t voff;

    if (len > 0 && (line[0] == ' ' || line[0] == '\t')) {
        return PT_HTTP_E_PROTO;   /* obsolete line folding: not supported */
    }
    colon = (const unsigned char *)memchr(line, ':', len);
    if (colon == NULL || colon == line) {
        return PT_HTTP_E_PROTO;
    }
    name_end = colon;
    while (name_end > line && (name_end[-1] == ' ' || name_end[-1] == '\t')) {
        name_end--;
    }
    if (name_end == line) {
        return PT_HTTP_E_PROTO;
    }
    for (i = 0; i < (size_t)(name_end - line); i++) {
        if (!is_tchar(line[i])) {
            return PT_HTTP_E_PROTO;
        }
    }
    vstart = colon + 1;
    while (vstart < line + len && (*vstart == ' ' || *vstart == '\t')) {
        vstart++;
    }
    vend = line + len;
    while (vend > vstart && (vend[-1] == ' ' || vend[-1] == '\t')) {
        vend--;
    }
    for (i = 0; i < (size_t)(vend - vstart); i++) {
        if (vstart[i] == 0 || vstart[i] == 127 || (vstart[i] < 32 && vstart[i] != '\t')) {
            return PT_HTTP_E_PROTO;
        }
    }
    if (h->nrefs >= PT_HTTP_MAX_HEADERS) {
        return PT_HTTP_E_TOO_LARGE;
    }
    if (h->nrefs == h->refs_cap) {
        size_t ncap = h->refs_cap ? h->refs_cap * 2 : 16;
        hdr_ref *nr = (hdr_ref *)realloc(h->refs, ncap * sizeof *nr);
        if (nr == NULL) {
            return PT_HTTP_E_NOMEM;
        }
        h->refs = nr;
        h->refs_cap = ncap;
    }
    noff = h->store.len;
    if (buf_put(&h->store, line, (size_t)(name_end - line)) != 0 || buf_put(&h->store, "", 1) != 0) {
        return PT_HTTP_E_NOMEM;
    }
    voff = h->store.len;
    if (buf_put(&h->store, vstart, (size_t)(vend - vstart)) != 0 || buf_put(&h->store, "", 1) != 0) {
        return PT_HTTP_E_NOMEM;
    }
    h->refs[h->nrefs].noff = noff;
    h->refs[h->nrefs].nlen = (size_t)(name_end - line);
    h->refs[h->nrefs].voff = voff;
    h->refs[h->nrefs].vlen = (size_t)(vend - vstart);
    h->nrefs++;
    return PT_HTTP_OK;
}

/* Interpret the headers we care about once the whole block has been read. */
static int finish_head(head_t *h)
{
    size_t i;
    int saw_cl = 0;
    char tok[32];

    h->hdrs = NULL;
    if (h->nrefs > 0) {
        h->hdrs = (pt_http_header *)malloc(h->nrefs * sizeof *h->hdrs);
        if (h->hdrs == NULL) {
            return PT_HTTP_E_NOMEM;
        }
    }
    for (i = 0; i < h->nrefs; i++) {
        h->hdrs[i].name = (const char *)h->store.p + h->refs[i].noff;
        h->hdrs[i].value = (const char *)h->store.p + h->refs[i].voff;
    }
    h->h.headers = h->hdrs;
    h->h.nheaders = h->nrefs;

    for (i = 0; i < h->nrefs; i++) {
        const char *name = h->hdrs[i].name;
        const char *value = h->hdrs[i].value;

        if (ieq(name, "content-length")) {
            int64_t v = 0;
            const char *p = value;
            if (*p == '\0') {
                return PT_HTTP_E_PROTO;
            }
            for (; *p != '\0'; p++) {
                if (*p < '0' || *p > '9') {
                    return PT_HTTP_E_PROTO;
                }
                if (v > (INT64_MAX - (*p - '0')) / 10) {
                    return PT_HTTP_E_PROTO;
                }
                v = v * 10 + (*p - '0');
            }
            if (saw_cl && h->h.content_length != v) {
                return PT_HTTP_E_PROTO;   /* conflicting lengths */
            }
            h->h.content_length = v;
            saw_cl = 1;
        } else if (ieq(name, "transfer-encoding")) {
            const char *p = value;
            while ((p = next_list_token(p, tok, sizeof tok)) != NULL) {
                if (ieq(tok, "chunked")) {
                    h->h.chunked = 1;
                } else if (!ieq(tok, "identity")) {
                    return PT_HTTP_E_UNSUPPORTED;
                }
            }
        } else if (ieq(name, "content-encoding")) {
            const char *p = value;
            while ((p = next_list_token(p, tok, sizeof tok)) != NULL) {
                if (ieq(tok, "gzip") || ieq(tok, "x-gzip")) {
                    h->h.gzip = 1;
                } else if (!ieq(tok, "identity")) {
                    return PT_HTTP_E_UNSUPPORTED;   /* br, deflate, ... are not requested */
                }
            }
        } else if (ieq(name, "connection")) {
            const char *p = value;
            while ((p = next_list_token(p, tok, sizeof tok)) != NULL) {
                if (ieq(tok, "close")) {
                    h->conn_close = 1;
                } else if (ieq(tok, "keep-alive")) {
                    h->conn_keepalive = 1;
                }
            }
        } else if (ieq(name, "content-type")) {
            if (h->h.content_type == NULL) {
                h->h.content_type = value;
            }
        } else if (ieq(name, "location")) {
            if (h->h.location == NULL) {
                h->h.location = value;
            }
        }
    }
    if (h->h.chunked) {
        h->h.content_length = -1;   /* Content-Length is ignored when chunked */
    }
    return PT_HTTP_OK;
}

/* Read the status line and headers, skipping 100/102/103 interim responses. */
static int read_head(exch_t *ex, pt_tls_conn *conn, head_t *h)
{
    int rc;
    int empties = 0;

    for (;;) {
        head_reset_fields(h);
        do {
            rc = rd_line(ex, conn, &h->line, PT_HTTP_MAX_LINE);
            if (rc != PT_HTTP_OK) {
                return rc;
            }
            if (h->line.len == 0 && ++empties > 4) {
                return PT_HTTP_E_PROTO;
            }
        } while (h->line.len == 0);
        rc = parse_status_line(h);
        if (rc != PT_HTTP_OK) {
            return rc;
        }
        for (;;) {
            rc = rd_line(ex, conn, &h->line, PT_HTTP_MAX_LINE);
            if (rc != PT_HTTP_OK) {
                return rc;
            }
            if (h->line.len == 0) {
                break;
            }
            rc = add_header_line(h);
            if (rc != PT_HTTP_OK) {
                return rc;
            }
        }
        if (h->h.status == 100 || h->h.status == 102 || h->h.status == 103) {
            continue;
        }
        break;
    }
    if (h->h.status == 101) {
        return PT_HTTP_E_UNSUPPORTED;   /* protocol upgrades are not used by this client */
    }
    return finish_head(h);   /* name/value pointers are fixed up here, after the store is final */
}

/* ------------------------------------------------------------------------- */
/* Body decoding: chunked framing, gzip, sink                                */
/* ------------------------------------------------------------------------- */

typedef struct {
    int streaming;
    int discard;
    int (*on_data)(void *ctx, const unsigned char *data, size_t len);
    void *ctx;
    pt_buf out;
    size_t max_body;
    uint64_t emitted;
    int gz;
    size_t gz_fed;          /* compressed bytes fed to inflate */
    int aborted;
#ifdef PT_HAVE_ZLIB
    z_stream zs;
    int zs_ready;
    int zs_done;
#endif
} sink_t;

static int sink_emit(sink_t *s, const unsigned char *p, size_t n)
{
    if (n == 0) {
        return PT_HTTP_OK;
    }
    s->emitted += n;
    if (s->discard) {
        return PT_HTTP_OK;
    }
    if (s->streaming) {
        if (s->on_data(s->ctx, p, n) != 0) {
            s->aborted = 1;
            return PT_HTTP_E_ABORTED;
        }
        return PT_HTTP_OK;
    }
    if (s->emitted > (uint64_t)s->max_body) {
        return PT_HTTP_E_TOO_LARGE;
    }
    if (buf_put(&s->out, p, n) != 0) {
        return PT_HTTP_E_NOMEM;
    }
    return PT_HTTP_OK;
}

static int sink_feed(sink_t *s, const unsigned char *p, size_t n)
{
    if (!s->gz) {
        return sink_emit(s, p, n);
    }
#ifdef PT_HAVE_ZLIB
    {
        unsigned char out[16384];
        int r;

        if (s->zs_done || n == 0) {
            return PT_HTTP_OK;   /* bytes after the end of the gzip stream are ignored */
        }
        s->gz_fed += n;
        s->zs.next_in = (Bytef *)p;
        s->zs.avail_in = (uInt)n;
        for (;;) {
            size_t produced;
            int rc;

            s->zs.next_out = out;
            s->zs.avail_out = (uInt)sizeof out;
            r = inflate(&s->zs, Z_NO_FLUSH);
            produced = sizeof out - (size_t)s->zs.avail_out;
            if (produced > 0) {
                rc = sink_emit(s, out, produced);
                if (rc != PT_HTTP_OK) {
                    return rc;
                }
            }
            if (r == Z_STREAM_END) {
                s->zs_done = 1;
                break;
            }
            if (r == Z_BUF_ERROR) {
                break;   /* no progress possible with the input we have */
            }
            if (r != Z_OK) {
                return PT_HTTP_E_PROTO;
            }
            if (s->zs.avail_in == 0 && s->zs.avail_out != 0) {
                break;
            }
        }
        return PT_HTTP_OK;
    }
#else
    (void)p;
    (void)n;
    return PT_HTTP_E_UNSUPPORTED;
#endif
}

static int sink_finish(sink_t *s)
{
#ifdef PT_HAVE_ZLIB
    if (s->gz && s->gz_fed > 0 && !s->zs_done) {
        return PT_HTTP_E_TRUNCATED;
    }
#else
    (void)s;
#endif
    return PT_HTTP_OK;
}

static void sink_free(sink_t *s)
{
#ifdef PT_HAVE_ZLIB
    if (s->zs_ready) {
        inflateEnd(&s->zs);
        s->zs_ready = 0;
    }
#endif
    buf_free(&s->out);
}

static int body_copy(exch_t *ex, pt_tls_conn *conn, sink_t *s, uint64_t n)
{
    while (n > 0) {
        int f = rd_fill(ex, conn);
        size_t take;
        int rc;

        if (f < 0) {
            return -f;
        }
        if (f == 0) {
            return PT_HTTP_E_TRUNCATED;
        }
        take = ex->rend - ex->rpos;
        if ((uint64_t)take > n) {
            take = (size_t)n;
        }
        rc = sink_feed(s, ex->rbuf + ex->rpos, take);
        if (rc != PT_HTTP_OK) {
            return rc;
        }
        ex->rpos += take;
        n -= take;
    }
    return PT_HTTP_OK;
}

static int body_until_eof(exch_t *ex, pt_tls_conn *conn, sink_t *s)
{
    for (;;) {
        int f = rd_fill(ex, conn);
        int rc;

        if (f < 0) {
            return -f;
        }
        if (f == 0) {
            return PT_HTTP_OK;
        }
        rc = sink_feed(s, ex->rbuf + ex->rpos, ex->rend - ex->rpos);
        if (rc != PT_HTTP_OK) {
            return rc;
        }
        ex->rpos = ex->rend;
    }
}

static int hexval(unsigned char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static int body_chunked(exch_t *ex, pt_tls_conn *conn, sink_t *s, pt_buf *line)
{
    for (;;) {
        uint64_t size = 0;
        size_t i;
        int digits = 0;
        int rc;

        rc = rd_line(ex, conn, line, 1024);
        if (rc != PT_HTTP_OK) {
            return rc;
        }
        for (i = 0; i < line->len; i++) {
            int hv;
            unsigned char c = line->p[i];
            if (c == ';' || c == ' ' || c == '\t') {
                break;
            }
            hv = hexval(c);
            if (hv < 0 || size > (UINT64_MAX >> 5)) {
                return PT_HTTP_E_PROTO;
            }
            size = size * 16 + (uint64_t)hv;
            digits++;
        }
        if (digits == 0) {
            return PT_HTTP_E_PROTO;
        }
        if (size == 0) {
            break;
        }
        rc = body_copy(ex, conn, s, size);
        if (rc != PT_HTTP_OK) {
            return rc;
        }
        rc = rd_line(ex, conn, line, 16);   /* CRLF after the chunk data */
        if (rc != PT_HTTP_OK) {
            return rc;
        }
        if (line->len != 0) {
            return PT_HTTP_E_PROTO;
        }
    }
    /* Trailer section: header-like lines until an empty line. */
    for (;;) {
        int rc = rd_line(ex, conn, line, PT_HTTP_MAX_LINE);
        if (rc != PT_HTTP_OK) {
            return rc;
        }
        if (line->len == 0) {
            return PT_HTTP_OK;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Connections and the pool                                                  */
/* ------------------------------------------------------------------------- */

typedef struct {
    pt_tls_conn *conn;
    char host[PT_HTTP_HOST_MAX + 1];
    unsigned int port;
    int tls;
    uint32_t since;
} pool_entry;

struct pt_http_client {
    pool_entry pool[PT_HTTP_MAX_POOL];   /* pool[0] is the oldest */
    int npool;
    pt_tls_sessions *sessions;
    pt_http_stats stats;
};

static void pool_remove(pt_http_client *c, int i)
{
    int j;
    for (j = i; j + 1 < c->npool; j++) {
        c->pool[j] = c->pool[j + 1];
    }
    c->npool--;
}

static pt_tls_conn *pool_take(pt_http_client *c, const pt_url *u)
{
    uint32_t now = pt_now_ms();
    pt_tls_conn *found = NULL;
    int i = 0;

    while (i < c->npool) {
        pool_entry *e = &c->pool[i];
        int expired = (uint32_t)(now - e->since) > PT_HTTP_POOL_IDLE_MS;
        if (expired) {
            pt_tls_close(e->conn);
            pool_remove(c, i);
            continue;
        }
        if (found == NULL && e->tls == u->tls && e->port == u->port && strcmp(e->host, u->host) == 0) {
            pt_tls_conn *conn = e->conn;
            pool_remove(c, i);
            if (pt_tls_is_idle_ok(conn)) {
                found = conn;
            } else {
                pt_tls_close(conn);
            }
            continue;
        }
        i++;
    }
    return found;
}

static void pool_put(pt_http_client *c, pt_tls_conn *conn, const pt_url *u)
{
    pool_entry *e;

    if (c->npool == PT_HTTP_MAX_POOL) {
        pt_tls_close(c->pool[0].conn);
        pool_remove(c, 0);
    }
    e = &c->pool[c->npool++];
    e->conn = conn;
    e->tls = u->tls;
    e->port = u->port;
    memcpy(e->host, u->host, strlen(u->host) + 1);
    e->since = pt_now_ms();
}

static void finish_conn(pt_http_client *c, exch_t *ex, const pt_url *u, int keep)
{
    if (ex->conn != NULL) {
        if (keep) {
            pool_put(c, ex->conn, u);
        } else {
            pt_tls_close(ex->conn);
        }
        ex->conn = NULL;
    }
}

static int connect_new(pt_http_client *c, const pt_url *u, int timeout_ms, pt_tls_conn **out)
{
    int err = PT_TLS_OK;
    pt_tls_conn *conn = pt_tls_connect(u->host, u->port, u->tls, timeout_ms, c->sessions, &err);

    if (conn == NULL) {
        return map_tls(err);
    }
    c->stats.connects++;
    if (u->tls) {
        c->stats.handshakes++;
        if (pt_tls_resumed(conn)) {
            c->stats.resumed++;
        }
    }
    *out = conn;
    return PT_HTTP_OK;
}

/* ------------------------------------------------------------------------- */
/* Requests                                                                  */
/* ------------------------------------------------------------------------- */

static int is_body_method(const char *m)
{
    return strcmp(m, "POST") == 0 || strcmp(m, "PUT") == 0 || strcmp(m, "PATCH") == 0;
}

static int build_request(pt_buf *b, const pt_url *u, const char *method,
                         const pt_http_request *req, size_t body_len)
{
    size_t i;
    int has_ua = 0;
    int has_accept = 0;
    int has_ae = 0;
    char num[48];

    for (i = 0; i < req->nheaders; i++) {
        const pt_http_header *hd = &req->headers[i];
        if (hd->name == NULL || hd->value == NULL || !token_ok(hd->name) || !header_value_ok(hd->value)) {
            return PT_HTTP_E_PARAM;
        }
        if (ieq(hd->name, "host") || ieq(hd->name, "content-length")
            || ieq(hd->name, "transfer-encoding") || ieq(hd->name, "connection")) {
            return PT_HTTP_E_PARAM;   /* managed by the client */
        }
        if (ieq(hd->name, "user-agent")) {
            has_ua = 1;
        } else if (ieq(hd->name, "accept")) {
            has_accept = 1;
        } else if (ieq(hd->name, "accept-encoding")) {
            has_ae = 1;
        }
    }

    PUTS_OR_NOMEM(b, method);
    PUTS_OR_NOMEM(b, " ");
    PUTS_OR_NOMEM(b, u->path);
    PUTS_OR_NOMEM(b, " HTTP/1.1\r\nHost: ");
    PUTS_OR_NOMEM(b, u->host);
    if (u->port != (u->tls ? 443u : 80u)) {
        snprintf(num, sizeof num, ":%u", u->port);
        PUTS_OR_NOMEM(b, num);
    }
    PUTS_OR_NOMEM(b, "\r\nConnection: keep-alive\r\n");
    if (!has_ua) {
        PUTS_OR_NOMEM(b, "User-Agent: " PT_HTTP_USER_AGENT "\r\n");
    }
    if (!has_accept) {
        PUTS_OR_NOMEM(b, "Accept: */*\r\n");
    }
#ifdef PT_HAVE_ZLIB
    if (!has_ae) {
        PUTS_OR_NOMEM(b, "Accept-Encoding: gzip\r\n");
    }
#else
    (void)has_ae;
#endif
    for (i = 0; i < req->nheaders; i++) {
        PUTS_OR_NOMEM(b, req->headers[i].name);
        PUTS_OR_NOMEM(b, ": ");
        PUTS_OR_NOMEM(b, req->headers[i].value);
        PUTS_OR_NOMEM(b, "\r\n");
    }
    if (body_len > 0 || is_body_method(method)) {
        snprintf(num, sizeof num, "%lu", (unsigned long)body_len);
        PUTS_OR_NOMEM(b, "Content-Length: ");
        PUTS_OR_NOMEM(b, num);
        PUTS_OR_NOMEM(b, "\r\n");
    }
    PUTS_OR_NOMEM(b, "\r\n");
    return PT_HTTP_OK;
}

static int send_all(pt_tls_conn *conn, const void *p, size_t n)
{
    if (n == 0) {
        return PT_HTTP_OK;
    }
    if (pt_tls_write_all(conn, p, n) != 0) {
        return map_tls(pt_tls_error(conn));
    }
    return PT_HTTP_OK;
}

/*
 * Send one request on a pooled connection if one is available, otherwise on a new one,
 * and read the response head. A reused connection that fails before any response byte
 * arrived is probably stale (the server closed it): retry once on a new connection.
 */
static int exchange(pt_http_client *c, const pt_url *u, const pt_http_request *req,
                    const char *method, const void *body, size_t body_len,
                    unsigned char *rbuf, exch_t *ex, head_t *h)
{
    int attempt;
    int rc;
    pt_buf reqbuf;

    /* Validate and serialise the request before any connection is made. */
    memset(&reqbuf, 0, sizeof reqbuf);
    rc = build_request(&reqbuf, u, method, req, body_len);
    if (rc != PT_HTTP_OK) {
        buf_free(&reqbuf);
        return rc;
    }
    head_init(h);   /* head_free() below must only ever see a valid head */
    rc = PT_HTTP_E_IO;
    for (attempt = 0; attempt < 2; attempt++) {
        pt_tls_conn *conn = NULL;
        int reused = 0;

        memset(ex, 0, sizeof *ex);
        ex->rbuf = rbuf;
        conn = pool_take(c, u);
        if (conn != NULL) {
            reused = 1;
            c->stats.reused++;
        } else {
            rc = connect_new(c, u, req->timeout_ms, &conn);
            if (rc != PT_HTTP_OK) {
                break;
            }
        }
        c->stats.requests++;
        ex->conn = conn;
        ex->reused = reused;

        rc = send_all(conn, reqbuf.p, reqbuf.len);
        if (rc == PT_HTTP_OK) {
            rc = send_all(conn, body, body_len);
        }
        if (rc == PT_HTTP_OK) {
            rc = read_head(ex, conn, h);
        }
        if (rc == PT_HTTP_OK) {
            break;
        }
        head_free(h);   /* leaves h empty, ready for the next attempt */
        pt_tls_close(conn);
        ex->conn = NULL;
        if (!(reused && ex->rtotal == 0 && (rc == PT_HTTP_E_IO || rc == PT_HTTP_E_TRUNCATED))) {
            break;      /* only a stale pooled connection is retried */
        }
    }
    buf_free(&reqbuf);
    return rc;
}

/* Move the parsed head into the response (the response owns the strings from now on). */
static int head_commit(pt_http_response *resp, head_t *h, const char *url)
{
    head_store *hs = (head_store *)calloc(1, sizeof *hs);

    if (hs == NULL) {
        return PT_HTTP_E_NOMEM;
    }
    hs->url = (char *)malloc(strlen(url) + 1);
    if (hs->url == NULL) {
        free(hs);
        return PT_HTTP_E_NOMEM;
    }
    memcpy(hs->url, url, strlen(url) + 1);
    hs->strs = h->store.p;
    hs->hdrs = h->hdrs;
    h->store.p = NULL;
    h->store.len = 0;
    h->store.cap = 0;
    h->hdrs = NULL;

    resp->storage = hs;
    resp->head = h->h;
    resp->head.headers = hs->hdrs;
    resp->head.final_url = hs->url;
    return PT_HTTP_OK;
}

static int is_redirect(int status)
{
    return status == 301 || status == 302 || status == 303 || status == 307 || status == 308;
}

static int body_is_absent(const pt_http_head *hd, const char *method)
{
    return strcmp(method, "HEAD") == 0 || hd->status == 204 || hd->status == 304
        || (hd->status >= 100 && hd->status < 200);
}

static int read_body(exch_t *ex, pt_tls_conn *conn, const pt_http_head *hd, int no_body, sink_t *s, pt_buf *line)
{
    if (no_body) {
        return PT_HTTP_OK;
    }
    if (hd->chunked) {
        return body_chunked(ex, conn, s, line);
    }
    if (hd->content_length >= 0) {
        return body_copy(ex, conn, s, (uint64_t)hd->content_length);
    }
    return body_until_eof(ex, conn, s);
}

/* May the connection carry another request? Only if the server did not ask to close,
 * the body was framed (so we know where it ended), and nothing is left unread. */
static int conn_reusable(const head_t *h, const exch_t *ex, int no_body)
{
    if (h->conn_close || (h->http10 && !h->conn_keepalive)) {
        return 0;
    }
    if (!(no_body || h->h.chunked || h->h.content_length >= 0)) {
        return 0;   /* close-delimited body */
    }
    return !ex->eof && ex->rpos == ex->rend;
}

/* Read and deliver the body of the final response, then keep or drop the connection. */
static int deliver(pt_http_client *c, const pt_http_request *req, exch_t *ex, const pt_url *u,
                   head_t *h, const char *method, const char *url, pt_http_response *resp)
{
    sink_t sink;
    int no_body;
    int keep = 0;
    int rc;

    memset(&sink, 0, sizeof sink);
    rc = head_commit(resp, h, url);
    if (rc != PT_HTTP_OK) {
        finish_conn(c, ex, u, 0);
        return rc;
    }
    no_body = body_is_absent(&resp->head, method);
#ifndef PT_HAVE_ZLIB
    if (resp->head.gzip && !no_body) {
        finish_conn(c, ex, u, 0);
        return PT_HTTP_E_UNSUPPORTED;
    }
#endif
    if (req->on_headers != NULL && req->on_headers(req->ctx, &resp->head) != 0) {
        finish_conn(c, ex, u, 0);
        return PT_HTTP_E_ABORTED;
    }

    sink.streaming = (req->on_data != NULL);
    sink.on_data = req->on_data;
    sink.ctx = req->ctx;
    sink.max_body = req->max_body ? req->max_body : PT_HTTP_DEFAULT_MAX_BODY;
    sink.gz = (resp->head.gzip && !no_body) ? 1 : 0;
#ifdef PT_HAVE_ZLIB
    if (sink.gz) {
        memset(&sink.zs, 0, sizeof sink.zs);
        if (inflateInit2(&sink.zs, 16 + MAX_WBITS) != Z_OK) {
            finish_conn(c, ex, u, 0);
            return PT_HTTP_E_NOMEM;
        }
        sink.zs_ready = 1;
    }
#endif

    rc = read_body(ex, ex->conn, &resp->head, no_body, &sink, &h->line);
    if (rc == PT_HTTP_OK) {
        rc = sink_finish(&sink);
    }
    if (rc == PT_HTTP_OK && !sink.streaming) {
        if (buf_reserve(&sink.out, 1) != 0) {
            rc = PT_HTTP_E_NOMEM;
        } else {
            sink.out.p[sink.out.len] = '\0';
            resp->body = sink.out.p;
            resp->body_len = sink.out.len;
            sink.out.p = NULL;
            sink.out.len = 0;
            sink.out.cap = 0;
        }
    }
    keep = (rc == PT_HTTP_OK) && !sink.aborted && conn_reusable(h, ex, no_body);
    finish_conn(c, ex, u, keep);
    sink_free(&sink);
    return rc;
}

/* Read and throw away a redirect body so the connection can be reused. */
static int drain_body(exch_t *ex, head_t *h, const char *method)
{
    sink_t sink;
    int rc;
    int no_body = body_is_absent(&h->h, method);

    memset(&sink, 0, sizeof sink);
    sink.discard = 1;
    rc = read_body(ex, ex->conn, &h->h, no_body, &sink, &h->line);
    sink_free(&sink);
    return rc;
}

int pt_http_send(pt_http_client *c, const pt_http_request *req, pt_http_response *resp)
{
    char url[PT_HTTP_MAX_URL];
    char next[PT_HTTP_MAX_URL];
    const char *method;
    const void *body;
    size_t body_len;
    int max_redirects;
    int hops = 0;
    int rc = PT_HTTP_OK;
    unsigned char *rbuf;

    if (c == NULL || req == NULL || resp == NULL || req->url == NULL) {
        return PT_HTTP_E_PARAM;
    }
    memset(resp, 0, sizeof *resp);
    if (strlen(req->url) >= sizeof url) {
        return PT_HTTP_E_URL;
    }
    strcpy(url, req->url);
    method = req->method ? req->method : "GET";
    if (!token_ok(method)) {
        return PT_HTTP_E_PARAM;
    }
    if (req->body == NULL && req->body_len > 0) {
        return PT_HTTP_E_PARAM;
    }
    if (req->headers == NULL && req->nheaders > 0) {
        return PT_HTTP_E_PARAM;
    }
    body = req->body;
    body_len = req->body_len;
    max_redirects = req->max_redirects < 0 ? 0 : req->max_redirects;
    if (max_redirects > PT_HTTP_MAX_REDIRECTS) {
        max_redirects = PT_HTTP_MAX_REDIRECTS;
    }

    rbuf = (unsigned char *)malloc(PT_HTTP_RBUF_SIZE);
    if (rbuf == NULL) {
        return PT_HTTP_E_NOMEM;
    }

    for (;;) {
        pt_url u;
        exch_t ex;
        head_t h;

        rc = url_parse(url, &u);
        if (rc != PT_HTTP_OK) {
            break;
        }
        {
            pt_http_request hop = *req;
            hop.timeout_ms = req->timeout_ms > 0 ? req->timeout_ms : PT_HTTP_DEFAULT_TIMEOUT_MS;
            rc = exchange(c, &u, &hop, method, body, body_len, rbuf, &ex, &h);
        }
        if (rc != PT_HTTP_OK) {
            break;
        }

        if (is_redirect(h.h.status) && h.h.location != NULL && max_redirects > 0) {
            if (hops >= max_redirects) {
                finish_conn(c, &ex, &u, 0);
                head_free(&h);
                rc = PT_HTTP_E_REDIRECTS;
                break;
            }
            rc = drain_body(&ex, &h, method);
            if (rc == PT_HTTP_OK && url_resolve(url, h.h.location, next, sizeof next) != 0) {
                rc = PT_HTTP_E_URL;
            }
            finish_conn(c, &ex, &u, rc == PT_HTTP_OK && conn_reusable(&h, &ex, body_is_absent(&h.h, method)));
            head_free(&h);
            if (rc != PT_HTTP_OK) {
                break;
            }
            if (h.h.status == 303 || ((h.h.status == 301 || h.h.status == 302) && strcmp(method, "POST") == 0)) {
                method = "GET";
                body = NULL;
                body_len = 0;
            }
            strcpy(url, next);
            hops++;
            continue;
        }

        rc = deliver(c, req, &ex, &u, &h, method, url, resp);
        head_free(&h);
        break;
    }
    free(rbuf);
    return rc;
}

void pt_http_response_free(pt_http_response *resp)
{
    head_store *hs;

    if (resp == NULL) {
        return;
    }
    hs = (head_store *)resp->storage;
    if (hs != NULL) {
        free(hs->strs);
        free(hs->hdrs);
        free(hs->url);
        free(hs);
    }
    free(resp->body);
    memset(resp, 0, sizeof *resp);
}

/* ------------------------------------------------------------------------- */
/* Client lifetime and stats                                                 */
/* ------------------------------------------------------------------------- */

pt_http_client *pt_http_client_new(void)
{
    pt_http_client *c = (pt_http_client *)calloc(1, sizeof *c);

    if (c == NULL) {
        return NULL;
    }
    c->sessions = pt_tls_sessions_new();
    if (c->sessions == NULL) {
        free(c);
        return NULL;
    }
    return c;
}

void pt_http_close_idle(pt_http_client *c)
{
    int i;

    if (c == NULL) {
        return;
    }
    for (i = 0; i < c->npool; i++) {
        pt_tls_close(c->pool[i].conn);
        c->pool[i].conn = NULL;
    }
    c->npool = 0;
}

void pt_http_client_free(pt_http_client *c)
{
    if (c == NULL) {
        return;
    }
    pt_http_close_idle(c);
    pt_tls_sessions_free(c->sessions);
    free(c);
}

void pt_http_get_stats(const pt_http_client *c, pt_http_stats *out)
{
    if (out == NULL) {
        return;
    }
    if (c == NULL) {
        memset(out, 0, sizeof *out);
        return;
    }
    *out = c->stats;
}

const char *pt_http_strerror(int err)
{
    switch (err) {
    case PT_HTTP_OK:           return "no error";
    case PT_HTTP_E_PARAM:      return "invalid request";
    case PT_HTTP_E_URL:        return "unsupported or malformed URL (use http:// or https://)";
    case PT_HTTP_E_NOMEM:      return "out of memory";
    case PT_HTTP_E_RESOLVE:    return "cannot resolve the server name (no network, or DNS failure)";
    case PT_HTTP_E_CONNECT:    return "cannot connect to the server";
    case PT_HTTP_E_TIMEOUT:    return "the server did not respond in time";
    case PT_HTTP_E_IO:         return "network error (the connection was lost)";
    case PT_HTTP_E_TRUNCATED:  return "the response ended early";
    case PT_HTTP_E_CLOCK:      return "the server certificate is not valid at this date; the device clock is probably wrong";
    case PT_HTTP_E_UNTRUSTED:  return "the server certificate is not issued by a trusted authority";
    case PT_HTTP_E_NAME:       return "the server certificate does not match this host name";
    case PT_HTTP_E_CERT:       return "the server certificate could not be verified";
    case PT_HTTP_E_TLS:        return "secure connection failed (TLS 1.2 handshake)";
    case PT_HTTP_E_PROTO:      return "the server sent a malformed HTTP response";
    case PT_HTTP_E_TOO_LARGE:  return "the response is too large";
    case PT_HTTP_E_UNSUPPORTED:return "the response uses an encoding this app cannot read";
    case PT_HTTP_E_REDIRECTS:  return "too many redirects";
    case PT_HTTP_E_ABORTED:    return "the transfer was cancelled";
    default:                   return "unknown HTTP error";
    }
}
