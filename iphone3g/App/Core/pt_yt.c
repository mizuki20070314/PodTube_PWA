/*
 * pt_yt.c -- see pt_yt.h. Portable C99; no Objective-C.
 *
 * The request shapes follow the original app's InnerTube.swift: a POST to
 * https://www.youtube.com/youtubei/v1/<endpoint>?prettyPrint=false with a JSON body whose
 * context.client carries the identity, and the headers X-YouTube-Client-Name / -Version,
 * Origin, Accept-Language and X-Goog-Visitor-Id.
 */
#include "pt_yt.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pt_json.h"
#include "pt_thread.h"

#define PT_YT_ENDPOINT_BASE "https://www.youtube.com/youtubei/v1/"
#define PT_YT_ORIGIN "https://www.youtube.com"
#define PT_YT_DEFAULT_VR "1.65.10"
#define PT_YT_DEFAULT_HL "ja"
#define PT_YT_DEFAULT_GL "JP"
#define PT_YT_DEFAULT_TIMEOUT_MS 20000
#define PT_YT_MAX_BODY (2u * 1024u * 1024u)
#define PT_YT_MAX_VERSION 24
#define PT_YT_MAX_LANG 16
#define PT_YT_UA_MAX 256
#define PT_YT_VIDEO_ID_LEN 11

/* ------------------------------------------------------------------------- */
/* growable text buffer (always NUL-terminated once it holds something)      */
/* ------------------------------------------------------------------------- */

typedef struct yt_buf {
    char *p;
    size_t len;
    size_t cap;
    int oom;
} yt_buf;

static void buf_put(yt_buf *b, const char *s, size_t n)
{
    size_t need;
    char *np;
    size_t cap;

    if (b->oom) {
        return;
    }
    need = b->len + n + 1;
    if (need > b->cap) {
        cap = (b->cap != 0) ? b->cap : 256;
        while (cap < need) {
            cap *= 2;
        }
        np = (char *)realloc(b->p, cap);
        if (np == NULL) {
            b->oom = 1;
            return;
        }
        b->p = np;
        b->cap = cap;
    }
    memcpy(b->p + b->len, s, n);
    b->len += n;
    b->p[b->len] = '\0';
}

static void buf_puts(yt_buf *b, const char *s)
{
    buf_put(b, s, strlen(s));
}

/* A JSON string literal with the escapes JSON needs. */
static void buf_json_string(yt_buf *b, const char *s)
{
    static const char hex[] = "0123456789abcdef";
    size_t i;

    buf_put(b, "\"", 1);
    for (i = 0; s[i] != '\0'; i++) {
        unsigned char c = (unsigned char)s[i];

        if (c == '"' || c == '\\') {
            char e[2];
            e[0] = '\\';
            e[1] = (char)c;
            buf_put(b, e, 2);
        } else if (c < 0x20) {
            char e[6];
            e[0] = '\\';
            e[1] = 'u';
            e[2] = '0';
            e[3] = '0';
            e[4] = hex[c >> 4];
            e[5] = hex[c & 15];
            buf_put(b, e, 6);
        } else {
            buf_put(b, (const char *)&c, 1);
        }
    }
    buf_put(b, "\"", 1);
}

static void buf_key(yt_buf *b, const char *key)
{
    buf_put(b, ",\"", 2);
    buf_puts(b, key);
    buf_put(b, "\":", 2);
}

static void buf_free(yt_buf *b)
{
    free(b->p);
    b->p = NULL;
    b->len = 0;
    b->cap = 0;
    b->oom = 0;
}

/* ------------------------------------------------------------------------- */
/* small helpers                                                             */
/* ------------------------------------------------------------------------- */

static char *yt_strndup(const char *s, size_t n)
{
    char *d = (char *)malloc(n + 1);

    if (d == NULL) {
        return NULL;
    }
    memcpy(d, s, n);
    d[n] = '\0';
    return d;
}

static char *yt_strdup(const char *s)
{
    return yt_strndup(s, strlen(s));
}

/* Digits and dots only, or letters, digits and '-': a value that is safe in a header and a URL. */
static int token_ok(const char *s, int dots, size_t max)
{
    size_t i, n = strlen(s);

    if (n == 0 || n > max) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        char c = s[i];
        int ok = (c >= '0' && c <= '9') || (dots && c == '.') || (!dots && ((c >= 'a' && c <= 'z')
                 || (c >= 'A' && c <= 'Z') || c == '-'));
        if (!ok) {
            return 0;
        }
    }
    return 1;
}

static int valid_video_id(const char *id)
{
    size_t i;

    if (id == NULL || strlen(id) != PT_YT_VIDEO_ID_LEN) {
        return 0;
    }
    for (i = 0; i < PT_YT_VIDEO_ID_LEN; i++) {
        char c = id[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
              || c == '_' || c == '-')) {
            return 0;
        }
    }
    return 1;
}

/* A JSON value's text, copied, or NULL when v is not a string. */
static char *str_of(const pt_json *v)
{
    const char *s = NULL;
    size_t n = 0;

    if (v == NULL || !pt_json_get_string(v, &s, &n)) {
        return NULL;
    }
    return yt_strndup(s, n);
}

/* pt_json_get that accepts a NULL object. */
static const pt_json *jget(const pt_json *o, const char *key)
{
    if (o == NULL || o->type != PT_JSON_OBJECT) {
        return NULL;
    }
    return pt_json_get(o, key);
}

static size_t jcount(const pt_json *a)
{
    if (a == NULL || a->type != PT_JSON_ARRAY) {
        return 0;
    }
    return pt_json_count(a);
}

/* A decimal integer string (contentLength is sent as a string). Anything else gives 0. */
static int64_t parse_i64(const char *s, size_t n)
{
    int64_t v = 0;
    size_t i;

    if (n == 0 || n > 18) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        if (s[i] < '0' || s[i] > '9') {
            return 0;
        }
        v = v * 10 + (s[i] - '0');
    }
    return v;
}

static void free_formats(pt_yt_format *f, size_t n)
{
    size_t i;

    if (f == NULL) {
        return;
    }
    for (i = 0; i < n; i++) {
        free(f[i].mime);
        free(f[i].url);
        free(f[i].cipher);
        free(f[i].quality);
    }
    free(f);
}

/* Frees the answer, keeping the visitor id. */
static void clear_answer(pt_yt_info *info)
{
    free(info->status);
    free(info->reason);
    free(info->title);
    free(info->author);
    free_formats(info->formats, info->n_formats);
    info->status = NULL;
    info->reason = NULL;
    info->title = NULL;
    info->author = NULL;
    info->formats = NULL;
    info->n_formats = 0;
    info->length_seconds = 0;
    info->is_live = 0;
}

/* ------------------------------------------------------------------------- */
/* identities and options                                                    */
/* ------------------------------------------------------------------------- */

typedef struct yt_identity {
    const char *name;          /* clientName */
    const char *version;       /* clientVersion (also X-YouTube-Client-Version) */
    int numeric_id;            /* X-YouTube-Client-Name */
    const char *user_agent;
    const char *device_make;   /* NULL = not sent */
    const char *device_model;
    int android_sdk;          /* androidSdkVersion; 0 = not sent */
    const char *os_name;
    const char *os_version;
} yt_identity;

typedef struct yt_opts {
    char version[PT_YT_MAX_VERSION + 1];
    char hl[PT_YT_MAX_LANG + 1];
    char gl[PT_YT_MAX_LANG + 1];
    int timeout_ms;
} yt_opts;

static void yt_opts_init(const pt_yt_options *in, yt_opts *o)
{
    const char *v = (in != NULL) ? in->android_vr_version : NULL;
    const char *hl = (in != NULL) ? in->language : NULL;
    const char *gl = (in != NULL) ? in->region : NULL;

    if (v == NULL || !token_ok(v, 1, PT_YT_MAX_VERSION)) {
        v = PT_YT_DEFAULT_VR;
    }
    if (hl == NULL || !token_ok(hl, 0, PT_YT_MAX_LANG)) {
        hl = PT_YT_DEFAULT_HL;
    }
    if (gl == NULL || !token_ok(gl, 0, PT_YT_MAX_LANG)) {
        gl = PT_YT_DEFAULT_GL;
    }
    strcpy(o->version, v);
    strcpy(o->hl, hl);
    strcpy(o->gl, gl);
    o->timeout_ms = (in != NULL && in->timeout_ms > 0) ? in->timeout_ms : PT_YT_DEFAULT_TIMEOUT_MS;
}

static void visionos_identity(yt_identity *id)
{
    id->name = "VISIONOS";
    id->version = "1.02";
    id->numeric_id = 101;
    id->user_agent = "Mozilla/5.0 (Macintosh; Intel Mac OS X 15_7_3) AppleWebKit/605.1.15 "
                     "(KHTML, like Gecko) Version/26.0 Safari/605.1.15";
    id->device_make = "Apple";
    id->device_model = "RealityDevice17,1";
    id->android_sdk = 0;
    id->os_name = "visionOS";
    id->os_version = "26.5.23O471";
}

static void androidvr_identity(yt_identity *id, const char *version, char *ua, size_t uasz)
{
    snprintf(ua, uasz, "com.google.android.apps.youtube.vr.oculus/%s (Linux; U; Android 12L; "
             "eureka-user Build/SQ3A.220605.009.A1) gzip", version);
    id->name = "ANDROID_VR";
    id->version = version;
    id->numeric_id = 28;
    id->user_agent = ua;
    id->device_make = "Oculus";
    id->device_model = "Quest 3";
    id->android_sdk = 32;
    id->os_name = "Android";
    id->os_version = "12L";
}

/* Writes {"context":{"client":{...}} with the root object left open. */
static void build_client(yt_buf *b, const yt_identity *id, const yt_opts *o, const char *visitor)
{
    char num[24];

    buf_puts(b, "{\"context\":{\"client\":{\"clientName\":");
    buf_json_string(b, id->name);
    buf_key(b, "clientVersion");
    buf_json_string(b, id->version);
    buf_key(b, "userAgent");
    buf_json_string(b, id->user_agent);
    buf_key(b, "hl");
    buf_json_string(b, o->hl);
    buf_key(b, "gl");
    buf_json_string(b, o->gl);
    if (id->device_make != NULL) {
        buf_key(b, "deviceMake");
        buf_json_string(b, id->device_make);
    }
    if (id->device_model != NULL) {
        buf_key(b, "deviceModel");
        buf_json_string(b, id->device_model);
    }
    if (id->android_sdk > 0) {
        snprintf(num, sizeof num, "%d", id->android_sdk);
        buf_key(b, "androidSdkVersion");
        buf_puts(b, num);
    }
    if (id->os_name != NULL) {
        buf_key(b, "osName");
        buf_json_string(b, id->os_name);
    }
    if (id->os_version != NULL) {
        buf_key(b, "osVersion");
        buf_json_string(b, id->os_version);
    }
    if (visitor != NULL && visitor[0] != '\0') {
        buf_key(b, "visitorData");
        buf_json_string(b, visitor);
    }
    buf_puts(b, "}}");
}

/* ------------------------------------------------------------------------- */
/* transport                                                                 */
/* ------------------------------------------------------------------------- */

typedef struct yt_net {
    int http_status;   /* 0 when no answer came */
    int http_err;      /* pt_http_err when the transport failed */
} yt_net;

/* POST one InnerTube request. The caller always frees *resp with pt_http_response_free(). */
static int yt_post(pt_http_client *c, const char *endpoint, const yt_identity *id, const yt_opts *o,
                   const char *visitor, const char *body, size_t body_len,
                   yt_net *net, pt_http_response *resp)
{
    char url[160];
    char client_name[16];
    pt_http_header hdr[7];
    size_t nh = 0;
    pt_http_request req;
    int rc;

    memset(net, 0, sizeof *net);
    memset(resp, 0, sizeof *resp);
    snprintf(url, sizeof url, "%s%s?prettyPrint=false", PT_YT_ENDPOINT_BASE, endpoint);
    snprintf(client_name, sizeof client_name, "%d", id->numeric_id);

    hdr[nh].name = "Content-Type";
    hdr[nh++].value = "application/json";
    hdr[nh].name = "User-Agent";
    hdr[nh++].value = id->user_agent;
    hdr[nh].name = "X-YouTube-Client-Name";
    hdr[nh++].value = client_name;
    hdr[nh].name = "X-YouTube-Client-Version";
    hdr[nh++].value = id->version;
    hdr[nh].name = "Origin";
    hdr[nh++].value = PT_YT_ORIGIN;
    hdr[nh].name = "Accept-Language";
    hdr[nh++].value = o->hl;
    if (visitor != NULL && visitor[0] != '\0') {
        hdr[nh].name = "X-Goog-Visitor-Id";
        hdr[nh++].value = visitor;
    }

    memset(&req, 0, sizeof req);
    req.method = "POST";
    req.url = url;
    req.headers = hdr;
    req.nheaders = nh;
    req.body = body;
    req.body_len = body_len;
    req.timeout_ms = o->timeout_ms;
    req.max_redirects = 0;
    req.max_body = PT_YT_MAX_BODY;

    rc = pt_http_send(c, &req, resp);
    if (rc != PT_HTTP_OK) {
        net->http_err = rc;
        return PT_YT_E_NETWORK;
    }
    net->http_status = resp->head.status;
    return PT_YT_OK;
}

/* ------------------------------------------------------------------------- */
/* visitor                                                                   */
/* ------------------------------------------------------------------------- */

int pt_yt_fetch_visitor(pt_http_client *c, const pt_yt_options *opt, char **out)
{
    yt_identity id;
    yt_opts o;
    yt_buf b;
    yt_net net;
    pt_http_response resp;
    pt_json_error je;
    pt_json_doc *doc;
    const pt_json *vd;
    const pt_json *root;
    int rc;

    if (c == NULL || out == NULL) {
        return PT_YT_E_PARAM;
    }
    *out = NULL;
    yt_opts_init(opt, &o);
    visionos_identity(&id);
    memset(&b, 0, sizeof b);
    build_client(&b, &id, &o, NULL);
    buf_puts(&b, "}");
    if (b.oom) {
        buf_free(&b);
        return PT_YT_E_NOMEM;
    }
    rc = yt_post(c, "visitor_id", &id, &o, NULL, b.p, b.len, &net, &resp);
    buf_free(&b);
    if (rc != PT_YT_OK) {
        pt_http_response_free(&resp);
        return rc;
    }
    if (net.http_status != 200) {
        pt_http_response_free(&resp);
        return PT_YT_E_HTTP;
    }
    doc = pt_json_parse(resp.body, resp.body_len, &je);
    if (doc == NULL) {
        pt_http_response_free(&resp);
        return PT_YT_E_PROTO;
    }
    root = pt_json_root(doc);
    vd = jget(jget(root, "responseContext"), "visitorData");
    *out = str_of(vd);
    pt_json_free(doc);
    pt_http_response_free(&resp);
    if (*out == NULL || (*out)[0] == '\0') {
        free(*out);
        *out = NULL;
        return PT_YT_E_PROTO;
    }
    return PT_YT_OK;
}

/* ------------------------------------------------------------------------- */
/* player                                                                    */
/* ------------------------------------------------------------------------- */

static void read_format(const pt_json *f, pt_yt_format *out)
{
    const pt_json *v;
    int64_t i = 0;
    const char *s = NULL;
    size_t n = 0;

    memset(out, 0, sizeof *out);
    v = jget(f, "itag");
    if (v != NULL && pt_json_get_int(v, &i) && i > 0 && i < 100000) {
        out->itag = (int)i;
    }
    v = jget(f, "width");
    if (v != NULL && pt_json_get_int(v, &i) && i > 0 && i < 100000) {
        out->width = (int)i;
    }
    v = jget(f, "height");
    if (v != NULL && pt_json_get_int(v, &i) && i > 0 && i < 100000) {
        out->height = (int)i;
    }
    v = jget(f, "bitrate");
    if (v != NULL && pt_json_get_int(v, &i) && i > 0 && i < 1000000000) {
        out->bitrate = (long)i;
    }
    v = jget(f, "contentLength");
    if (v != NULL) {
        if (pt_json_get_string(v, &s, &n)) {
            out->content_length = parse_i64(s, n);
        } else if (pt_json_get_int(v, &i) && i > 0) {
            out->content_length = i;
        }
    }
    out->mime = str_of(jget(f, "mimeType"));
    out->url = str_of(jget(f, "url"));
    out->cipher = str_of(jget(f, "signatureCipher"));
    if (out->cipher == NULL) {
        out->cipher = str_of(jget(f, "cipher"));
    }
    out->quality = str_of(jget(f, "qualityLabel"));
}

/* Fills the answer fields of info from the player response. */
static int parse_player(const pt_json *root, pt_yt_info *info)
{
    const pt_json *ps;
    const pt_json *vd;
    const pt_json *sd;
    const pt_json *v;
    const pt_json *arrays[2];
    size_t total, k = 0, a, j, n;
    const char *s = NULL;
    size_t sn = 0;
    double d = 0;
    int bflag = 0;

    if (root == NULL || root->type != PT_JSON_OBJECT) {
        return PT_YT_E_PROTO;
    }
    ps = jget(root, "playabilityStatus");
    if (ps == NULL || ps->type != PT_JSON_OBJECT) {
        return PT_YT_E_PROTO;
    }
    info->status = str_of(jget(ps, "status"));
    info->reason = str_of(jget(ps, "reason"));
    if (info->status == NULL) {
        info->status = yt_strdup("UNKNOWN");
        if (info->status == NULL) {
            return PT_YT_E_NOMEM;
        }
    }

    vd = jget(root, "videoDetails");
    if (vd != NULL && vd->type == PT_JSON_OBJECT) {
        info->title = str_of(jget(vd, "title"));
        info->author = str_of(jget(vd, "author"));
        v = jget(vd, "lengthSeconds");
        if (v != NULL && pt_json_get_string(v, &s, &sn) && sn > 0 && sn < 32) {
            info->length_seconds = strtod(s, NULL);
        } else if (v != NULL && pt_json_get_number(v, &d)) {
            info->length_seconds = d;
        }
        v = jget(vd, "isLive");
        if (v != NULL && pt_json_get_bool(v, &bflag) && bflag) {
            info->is_live = 1;
        }
    }

    sd = jget(root, "streamingData");
    arrays[0] = NULL;
    arrays[1] = NULL;
    total = 0;
    if (sd != NULL && sd->type == PT_JSON_OBJECT) {
        arrays[0] = jget(sd, "formats");
        arrays[1] = jget(sd, "adaptiveFormats");
        total = jcount(arrays[0]) + jcount(arrays[1]);
    }
    if (total > 0) {
        info->formats = (pt_yt_format *)calloc(total, sizeof(pt_yt_format));
        if (info->formats == NULL) {
            return PT_YT_E_NOMEM;
        }
        for (a = 0; a < 2; a++) {
            n = jcount(arrays[a]);
            for (j = 0; j < n && k < total; j++) {
                const pt_json *f = pt_json_at(arrays[a], j);
                if (f != NULL && f->type == PT_JSON_OBJECT) {
                    read_format(f, &info->formats[k]);
                    k++;
                }
            }
        }
        info->n_formats = k;
    }
    return PT_YT_OK;
}

/* One player request. Fills the answer into info (which holds the visitor id already). */
static int player_once(pt_http_client *c, const char *video_id, const yt_opts *o, pt_yt_info *info)
{
    yt_identity id;
    char ua[PT_YT_UA_MAX];
    yt_buf b;
    yt_net net;
    pt_http_response resp;
    pt_json_error je;
    pt_json_doc *doc;
    int rc;

    androidvr_identity(&id, o->version, ua, sizeof ua);
    memset(&b, 0, sizeof b);
    build_client(&b, &id, o, info->visitor);
    buf_puts(&b, ",\"videoId\":");
    buf_json_string(&b, video_id);
    buf_puts(&b, ",\"contentCheckOk\":true,\"racyCheckOk\":true}");
    if (b.oom) {
        buf_free(&b);
        return PT_YT_E_NOMEM;
    }
    rc = yt_post(c, "player", &id, o, info->visitor, b.p, b.len, &net, &resp);
    buf_free(&b);
    info->http_status = net.http_status;
    info->http_err = net.http_err;
    if (rc != PT_YT_OK) {
        pt_http_response_free(&resp);
        return rc;
    }
    if (net.http_status != 200) {
        pt_http_response_free(&resp);
        return PT_YT_E_HTTP;
    }
    doc = pt_json_parse(resp.body, resp.body_len, &je);
    if (doc == NULL) {
        pt_http_response_free(&resp);
        return PT_YT_E_PROTO;
    }
    rc = parse_player(pt_json_root(doc), info);
    pt_json_free(doc);
    pt_http_response_free(&resp);
    return rc;
}

int pt_yt_player(pt_http_client *c, const char *video_id, const char *visitor,
                 const pt_yt_options *opt, pt_yt_info *info)
{
    yt_opts o;
    int rc = PT_YT_OK;
    int attempt;

    if (info == NULL) {
        return PT_YT_E_PARAM;
    }
    memset(info, 0, sizeof *info);
    if (c == NULL || !valid_video_id(video_id)) {
        return PT_YT_E_PARAM;
    }
    yt_opts_init(opt, &o);

    if (visitor != NULL && visitor[0] != '\0') {
        info->visitor = yt_strdup(visitor);
        if (info->visitor == NULL) {
            return PT_YT_E_NOMEM;
        }
    } else {
        rc = pt_yt_fetch_visitor(c, opt, &info->visitor);
        if (rc != PT_YT_OK) {
            return rc;
        }
    }

    for (attempt = 0;; attempt++) {
        rc = player_once(c, video_id, &o, info);
        if (rc != PT_YT_OK) {
            break;
        }
        if (attempt == 0 && strcmp(info->status, "LOGIN_REQUIRED") == 0) {
            /* a bot check: a fresh visitor id is the cheap way out (the original app does the same) */
            char *fresh = NULL;

            clear_answer(info);
            rc = pt_yt_fetch_visitor(c, opt, &fresh);
            if (rc != PT_YT_OK) {
                break;
            }
            free(info->visitor);
            info->visitor = fresh;
            continue;
        }
        break;
    }
    return rc;
}

void pt_yt_info_free(pt_yt_info *info)
{
    if (info == NULL) {
        return;
    }
    free(info->visitor);
    clear_answer(info);
    memset(info, 0, sizeof *info);
}

const pt_yt_format *pt_yt_find_itag(const pt_yt_info *info, int itag)
{
    size_t i;

    if (info == NULL || info->formats == NULL) {
        return NULL;
    }
    for (i = 0; i < info->n_formats; i++) {
        const pt_yt_format *f = &info->formats[i];
        if (f->itag == itag && f->url != NULL) {
            return f;
        }
    }
    return NULL;
}

#define PT_YT_WARMUP_MS 2000
#define PT_YT_PROBE_MS 1000

int pt_yt_stream_ready(pt_http_client *c, const char *url, int max_ms, int *last_status)
{
    int waited = PT_YT_WARMUP_MS;
    int status = 0;

    if (last_status != NULL) {
        *last_status = 0;
    }
    if (c == NULL || url == NULL || max_ms < PT_YT_WARMUP_MS) {
        return PT_YT_E_PARAM;
    }
    pt_sleep_ms(PT_YT_WARMUP_MS);
    for (;;) {
        pt_http_header hdr[1];
        pt_http_request req;
        pt_http_response resp;
        int rc;

        hdr[0].name = "Range";
        hdr[0].value = "bytes=0-1023";
        memset(&req, 0, sizeof req);
        memset(&resp, 0, sizeof resp);
        req.method = "GET";
        req.url = url;
        req.headers = hdr;
        req.nheaders = 1;
        req.timeout_ms = PT_YT_DEFAULT_TIMEOUT_MS;
        req.max_redirects = 0;
        rc = pt_http_send(c, &req, &resp);
        status = (rc == PT_HTTP_OK) ? resp.head.status : 0;
        pt_http_response_free(&resp);
        if (last_status != NULL) {
            *last_status = status;
        }
        if (status == 206) {
            return PT_YT_OK;
        }
        if (waited + PT_YT_PROBE_MS > max_ms) {
            return PT_YT_E_HTTP;
        }
        pt_sleep_ms(PT_YT_PROBE_MS);
        waited += PT_YT_PROBE_MS;
    }
}

const pt_yt_format *pt_yt_find_itag_any(const pt_yt_info *info, int itag)
{
    size_t i;

    if (info == NULL || info->formats == NULL) {
        return NULL;
    }
    for (i = 0; i < info->n_formats; i++) {
        const pt_yt_format *f = &info->formats[i];
        if (f->itag == itag && (f->url != NULL || f->cipher != NULL)) {
            return f;
        }
    }
    return NULL;
}

int pt_yt_parse_player(const void *data, size_t len, pt_yt_info *info)
{
    pt_json_error je;
    pt_json_doc *doc;
    int rc;

    if (info == NULL || data == NULL) {
        return PT_YT_E_PARAM;
    }
    doc = pt_json_parse(data, len, &je);
    if (doc == NULL) {
        return PT_YT_E_PROTO;
    }
    rc = parse_player(pt_json_root(doc), info);
    pt_json_free(doc);
    return rc;
}

/* ------------------------------------------------------------------------- */
/* WEB_EMBEDDED_PLAYER (the embedded web player)                             */
/* ------------------------------------------------------------------------- */

#define PT_YT_MAX_CONTEXT (64u * 1024u)
#define PT_YT_WEB_LANG "en-us,en;q=0.5"

/* A value that is safe to put in a header and in a JSON string as it is: printable ASCII, no quote or backslash. */
static int plain_text(const char *s, size_t max)
{
    size_t i, n;

    if (s == NULL) {
        return 0;
    }
    n = strlen(s);
    if (n == 0 || n > max) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x20 || c > 0x7e || c == '"' || c == '\\') {
            return 0;
        }
    }
    return 1;
}

/* The characters a visitor id or the encrypted host flags use (base64 and URL-safe forms): A-Z a-z 0-9 _ - = % + / . */
static int id_text(const char *s, size_t max)
{
    size_t i, n;

    if (s == NULL) {
        return 0;
    }
    n = strlen(s);
    if (n == 0 || n > max) {
        return 0;
    }
    for (i = 0; i < n; i++) {
        char c = s[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
              || c == '_' || c == '-' || c == '=' || c == '%' || c == '+' || c == '/' || c == '.')) {
            return 0;
        }
    }
    return 1;
}

static int web_context_ok(const pt_yt_web_context *wc)
{
    pt_json_error je;
    pt_json_doc *doc;
    int is_object;
    size_t n;

    if (wc->context == NULL || wc->context[0] != '{') {
        return 0;
    }
    n = strlen(wc->context);
    if (n > PT_YT_MAX_CONTEXT) {
        return 0;
    }
    doc = pt_json_parse(wc->context, n, &je);
    if (doc == NULL) {
        return 0;
    }
    is_object = (pt_json_root(doc) != NULL && pt_json_root(doc)->type == PT_JSON_OBJECT);
    pt_json_free(doc);
    if (!is_object) {
        return 0;
    }
    if (!id_text(wc->visitor, 1500) || strlen(wc->visitor) < 10) {
        return 0;
    }
    if (!token_ok(wc->client_version, 1, PT_YT_MAX_VERSION)) {
        return 0;
    }
    if (!plain_text(wc->user_agent, 400)) {
        return 0;
    }
    if (wc->flags != NULL && wc->flags[0] != '\0' && !id_text(wc->flags, 2000)) {
        return 0;
    }
    return wc->signature_timestamp >= 10000 && wc->signature_timestamp < 100000000L;
}

/* POST of the WEB_EMBEDDED_PLAYER client: its headers, the body the caller built. */
static int post_web(pt_http_client *c, const pt_yt_web_context *wc, const yt_opts *o,
                    const char *body, size_t body_len, yt_net *net, pt_http_response *resp)
{
    char url[160];
    pt_http_header hdr[7];
    size_t nh = 0;
    pt_http_request req;
    int rc;

    memset(net, 0, sizeof *net);
    memset(resp, 0, sizeof *resp);
    snprintf(url, sizeof url, "%s%s?prettyPrint=false", PT_YT_ENDPOINT_BASE, "player");
    hdr[nh].name = "Content-Type";
    hdr[nh++].value = "application/json";
    hdr[nh].name = "User-Agent";
    hdr[nh++].value = wc->user_agent;
    hdr[nh].name = "X-YouTube-Client-Name";
    hdr[nh++].value = "56";
    hdr[nh].name = "X-YouTube-Client-Version";
    hdr[nh++].value = wc->client_version;
    hdr[nh].name = "Origin";
    hdr[nh++].value = PT_YT_ORIGIN;
    hdr[nh].name = "Accept-Language";
    hdr[nh++].value = PT_YT_WEB_LANG;
    hdr[nh].name = "X-Goog-Visitor-Id";
    hdr[nh++].value = wc->visitor;

    memset(&req, 0, sizeof req);
    req.method = "POST";
    req.url = url;
    req.headers = hdr;
    req.nheaders = nh;
    req.body = body;
    req.body_len = body_len;
    req.timeout_ms = o->timeout_ms;
    req.max_redirects = 0;
    req.max_body = PT_YT_MAX_BODY;
    rc = pt_http_send(c, &req, resp);
    if (rc != PT_HTTP_OK) {
        net->http_err = rc;
        return PT_YT_E_NETWORK;
    }
    net->http_status = resp->head.status;
    return PT_YT_OK;
}

int pt_yt_web_player(pt_http_client *c, const char *video_id, const pt_yt_web_context *wc,
                     const pt_yt_options *opt, pt_yt_info *info)
{
    yt_opts o;
    yt_buf b;
    yt_net net;
    pt_http_response resp;
    pt_json_error je;
    pt_json_doc *doc;
    char num[24];
    int rc;

    if (info == NULL) {
        return PT_YT_E_PARAM;
    }
    memset(info, 0, sizeof *info);
    if (c == NULL || wc == NULL || !valid_video_id(video_id) || !web_context_ok(wc)) {
        return PT_YT_E_PARAM;
    }
    yt_opts_init(opt, &o);
    info->visitor = yt_strdup(wc->visitor);
    if (info->visitor == NULL) {
        return PT_YT_E_NOMEM;
    }
    memset(&b, 0, sizeof b);
    buf_puts(&b, "{\"context\":");
    buf_put(&b, wc->context, strlen(wc->context));
    buf_puts(&b, ",\"videoId\":");
    buf_json_string(&b, video_id);
    buf_puts(&b, ",\"contentCheckOk\":true,\"racyCheckOk\":true,\"playbackContext\":"
                 "{\"contentPlaybackContext\":{\"html5Preference\":\"HTML5_PREF_WANTS\",\"signatureTimestamp\":");
    snprintf(num, sizeof num, "%ld", wc->signature_timestamp);
    buf_puts(&b, num);
    if (wc->flags != NULL && wc->flags[0] != '\0') {
        buf_puts(&b, ",\"encryptedHostFlags\":");
        buf_json_string(&b, wc->flags);
    }
    buf_puts(&b, "}}}");
    if (b.oom) {
        buf_free(&b);
        return PT_YT_E_NOMEM;
    }
    rc = post_web(c, wc, &o, b.p, b.len, &net, &resp);
    buf_free(&b);
    info->http_status = net.http_status;
    info->http_err = net.http_err;
    if (rc != PT_YT_OK) {
        pt_http_response_free(&resp);
        return rc;
    }
    if (net.http_status != 200) {
        pt_http_response_free(&resp);
        return PT_YT_E_HTTP;
    }
    doc = pt_json_parse(resp.body, resp.body_len, &je);
    if (doc == NULL) {
        pt_http_response_free(&resp);
        return PT_YT_E_PROTO;
    }
    rc = parse_player(pt_json_root(doc), info);
    pt_json_free(doc);
    pt_http_response_free(&resp);
    return rc;
}

const char *pt_yt_strerror(int err)
{
    switch (err) {
        case PT_YT_OK: return "ok";
        case PT_YT_E_PARAM: return "bad argument";
        case PT_YT_E_NOMEM: return "out of memory";
        case PT_YT_E_NETWORK: return "network error talking to YouTube";
        case PT_YT_E_HTTP: return "YouTube answered with an error status";
        case PT_YT_E_PROTO: return "unexpected answer from YouTube";
        default: return "unknown YouTube error";
    }
}
