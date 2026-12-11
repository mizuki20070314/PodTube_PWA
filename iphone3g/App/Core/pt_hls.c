/*
 * pt_hls.c -- HLS playlist parsing and packed-audio helpers. See pt_hls.h.
 *
 * Input is treated as untrusted: every read is bounds-checked, lines are split on LF with
 * an optional CR, attribute values may be quoted, and unknown tags are ignored.
 */
#include "pt_hls.h"

#include <stdlib.h>
#include <string.h>

/* Grows an array so that it can hold `need` elements. On failure jumps to `oom`. */
#define PT_GROW(ptr, cap, need)                                  \
    do {                                                         \
        if ((need) > (cap)) {                                    \
            size_t nc_ = (cap) ? (cap) * 2 : 8;                  \
            void *np_;                                           \
            while (nc_ < (need)) nc_ *= 2;                       \
            np_ = realloc((ptr), nc_ * sizeof *(ptr));           \
            if (np_ == NULL) goto oom;                           \
            (ptr) = np_;                                         \
            (cap) = nc_;                                         \
        }                                                        \
    } while (0)

/* ------------------------------------------------------------------------- */
/* string views                                                              */
/* ------------------------------------------------------------------------- */

static pt_str str_make(const char *p, size_t n)
{
    pt_str s;
    s.p = p;
    s.n = n;
    return s;
}

static int is_blank(char c)
{
    return c == ' ' || c == '\t' || c == '\r';
}

static void str_trim(pt_str *s)
{
    while (s->n > 0 && is_blank(s->p[0])) {
        s->p++;
        s->n--;
    }
    while (s->n > 0 && is_blank(s->p[s->n - 1])) {
        s->n--;
    }
}

static int str_eq(pt_str s, const char *lit)
{
    size_t n = strlen(lit);
    return s.n == n && memcmp(s.p, lit, n) == 0;
}

static int str_same(pt_str a, pt_str b)
{
    return a.n == b.n && (a.n == 0 || memcmp(a.p, b.p, a.n) == 0);
}

static int str_starts(pt_str s, const char *lit)
{
    size_t n = strlen(lit);
    return s.n >= n && memcmp(s.p, lit, n) == 0;
}

static pt_str after_prefix(pt_str s, const char *prefix)
{
    size_t n = strlen(prefix);
    return str_make(s.p + n, s.n - n);
}

static int str_contains(pt_str hay, const char *needle)
{
    size_t n = strlen(needle);
    size_t i;

    if (hay.n < n) {
        return 0;
    }
    for (i = 0; i + n <= hay.n; i++) {
        if (memcmp(hay.p + i, needle, n) == 0) {
            return 1;
        }
    }
    return 0;
}

/* ASCII case-insensitive prefix test. */
static int ci_prefix(const char *s, size_t n, const char *lit)
{
    size_t i, m = strlen(lit);

    if (n < m) {
        return 0;
    }
    for (i = 0; i < m; i++) {
        char a = s[i];
        if (a >= 'A' && a <= 'Z') {
            a = (char)(a + 32);
        }
        if (a != lit[i]) {
            return 0;
        }
    }
    return 1;
}

/* ------------------------------------------------------------------------- */
/* numbers                                                                   */
/* ------------------------------------------------------------------------- */

/* Decimal number "[-+]digits[.digits]" (no exponent). Returns 1 if the whole view parsed. */
static int parse_decimal(pt_str s, double *out)
{
    size_t i = 0;
    double v = 0.0, scale = 0.1;
    int neg = 0, digits = 0;

    str_trim(&s);
    if (i < s.n && (s.p[i] == '-' || s.p[i] == '+')) {
        neg = s.p[i] == '-';
        i++;
    }
    while (i < s.n && s.p[i] >= '0' && s.p[i] <= '9') {
        v = v * 10.0 + (double)(s.p[i] - '0');
        i++;
        digits++;
    }
    if (i < s.n && s.p[i] == '.') {
        i++;
        while (i < s.n && s.p[i] >= '0' && s.p[i] <= '9') {
            v += (double)(s.p[i] - '0') * scale;
            scale *= 0.1;
            i++;
            digits++;
        }
    }
    if (digits == 0 || i != s.n) {
        return 0;
    }
    *out = neg ? -v : v;
    return 1;
}

/* Non-negative integer. `long` is 32 bits on the target, so the value is capped at 1e8
 * (digits beyond that are ignored: BANDWIDTH and sequence numbers never get there). */
static long parse_long(pt_str s)
{
    long v = 0;
    size_t i;

    str_trim(&s);
    for (i = 0; i < s.n && s.p[i] >= '0' && s.p[i] <= '9'; i++) {
        if (v < 100000000L) {
            v = v * 10 + (long)(s.p[i] - '0');
        }
    }
    return v;
}

/* RESOLUTION=WIDTHxHEIGHT -> min(width, height), or 0. */
static int parse_height(pt_str s)
{
    size_t i = 0;
    long w = 0, h = 0;

    while (i < s.n && s.p[i] >= '0' && s.p[i] <= '9') {
        if (w < 100000) {
            w = w * 10 + (long)(s.p[i] - '0');
        }
        i++;
    }
    if (i >= s.n || (s.p[i] != 'x' && s.p[i] != 'X')) {
        return 0;
    }
    i++;
    while (i < s.n && s.p[i] >= '0' && s.p[i] <= '9') {
        if (h < 100000) {
            h = h * 10 + (long)(s.p[i] - '0');
        }
        i++;
    }
    if (w <= 0 || h <= 0) {
        return 0;
    }
    return (int)(w < h ? w : h);
}

/* ------------------------------------------------------------------------- */
/* lines and attribute lists                                                 */
/* ------------------------------------------------------------------------- */

/* Next line of text[*pos..len), without its CR/LF. Returns 0 at the end of the text. */
static int next_line(const char *text, size_t len, size_t *pos, pt_str *line)
{
    size_t s = *pos, e = s;

    if (s >= len) {
        return 0;
    }
    while (e < len && text[e] != '\n') {
        e++;
    }
    *pos = (e < len) ? e + 1 : len;
    *line = str_make(text + s, e - s);
    while (line->n > 0 && is_blank(line->p[line->n - 1])) {
        line->n--;
    }
    return 1;
}

/*
 * Next KEY=VALUE pair of an attribute list (the text after the tag's colon). VALUE is the
 * quoted string without quotes, or the bare word up to the next comma. Returns 0 at the end.
 */
static int attr_next(const char **cur, const char *end, pt_str *key, pt_str *val)
{
    const char *p = *cur;
    const char *ks, *ke, *vs, *ve;

    while (p < end && (*p == ',' || *p == ' ' || *p == '\t')) {
        p++;
    }
    if (p >= end) {
        *cur = p;
        return 0;
    }
    ks = p;
    while (p < end && *p != '=' && *p != ',') {
        p++;
    }
    ke = p;
    key->p = ks;
    key->n = (size_t)(ke - ks);
    if (p >= end || *p != '=') {
        /* a bare word without a value */
        val->p = ks;
        val->n = 0;
        *cur = p;
        return 1;
    }
    p++;
    if (p < end && *p == '"') {
        p++;
        vs = p;
        while (p < end && *p != '"') {
            p++;
        }
        ve = p;
        if (p < end) {
            p++;
        }
    } else {
        vs = p;
        while (p < end && *p != ',') {
            p++;
        }
        ve = p;
    }
    val->p = vs;
    val->n = (size_t)(ve - vs);
    *cur = p;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* master playlist                                                           */
/* ------------------------------------------------------------------------- */

int pt_hls_parse_master(const char *text, size_t len, pt_hls_master *out)
{
    size_t pos = 0, nv = 0, cv = 0, nm = 0, cm = 0;
    pt_str line;
    int first = 1, pending = 0;
    pt_hls_variant cur;

    if (out == NULL) {
        return -1;
    }
    memset(out, 0, sizeof *out);
    if (text == NULL) {
        return -1;
    }
    memset(&cur, 0, sizeof cur);

    while (next_line(text, len, &pos, &line)) {
        if (line.n == 0) {
            continue;
        }
        if (first) {
            first = 0;
            if (!str_eq(line, "#EXTM3U")) {
                goto bad;
            }
            continue;
        }
        if (str_starts(line, "#EXT-X-MEDIA:")) {
            pt_str a = after_prefix(line, "#EXT-X-MEDIA:");
            const char *c = a.p, *e = a.p + a.n;
            pt_str k, v;
            pt_hls_media md;

            memset(&md, 0, sizeof md);
            while (attr_next(&c, e, &k, &v)) {
                if (str_eq(k, "TYPE")) {
                    md.type = v;
                } else if (str_eq(k, "GROUP-ID")) {
                    md.group = v;
                } else if (str_eq(k, "NAME")) {
                    md.name = v;
                } else if (str_eq(k, "LANGUAGE")) {
                    md.language = v;
                } else if (str_eq(k, "URI")) {
                    md.uri = v;
                } else if (str_eq(k, "DEFAULT")) {
                    md.is_default = str_eq(v, "YES");
                }
            }
            PT_GROW(out->media, cm, nm + 1);
            out->media[nm++] = md;
            out->n_media = nm;
            continue;
        }
        if (str_starts(line, "#EXT-X-STREAM-INF:")) {
            pt_str a = after_prefix(line, "#EXT-X-STREAM-INF:");
            const char *c = a.p, *e = a.p + a.n;
            pt_str k, v;

            memset(&cur, 0, sizeof cur);
            while (attr_next(&c, e, &k, &v)) {
                if (str_eq(k, "BANDWIDTH")) {
                    cur.bandwidth = parse_long(v);
                } else if (str_eq(k, "RESOLUTION")) {
                    cur.height = parse_height(v);
                } else if (str_eq(k, "CODECS")) {
                    cur.codecs = v;
                } else if (str_eq(k, "AUDIO")) {
                    cur.audio = v;
                }
            }
            pending = 1;
            continue;
        }
        if (line.p[0] == '#') {
            continue;                       /* other tags */
        }
        if (pending) {                      /* the URI of the variant just described */
            cur.uri = line;
            PT_GROW(out->variants, cv, nv + 1);
            out->variants[nv++] = cur;
            out->n_variants = nv;
            pending = 0;
        }
    }
    if (first) {
        goto bad;                           /* empty input */
    }
    return 0;

oom:
bad:
    pt_hls_master_free(out);
    return -1;
}

void pt_hls_master_free(pt_hls_master *m)
{
    if (m == NULL) {
        return;
    }
    free(m->variants);
    free(m->media);
    memset(m, 0, sizeof *m);
}

long pt_hls_pick_audio(const pt_hls_master *m)
{
    pt_str group;
    size_t i, j;
    int have_group = 0;
    long first = -1;

    if (m == NULL) {
        return -1;
    }
    memset(&group, 0, sizeof group);
    for (i = 0; i < m->n_variants && !have_group; i++) {
        const pt_hls_variant *v = &m->variants[i];
        if (v->audio.n > 0 && str_contains(v->codecs, "mp4a.40.2")) {
            group = v->audio;
            have_group = 1;
        }
    }
    for (i = 0; i < m->n_variants && !have_group; i++) {
        if (m->variants[i].audio.n > 0) {
            group = m->variants[i].audio;
            have_group = 1;
        }
    }
    if (!have_group) {
        for (j = 0; j < m->n_media; j++) {
            if (str_eq(m->media[j].type, "AUDIO")) {
                return (long)j;
            }
        }
        return -1;
    }
    for (j = 0; j < m->n_media; j++) {
        const pt_hls_media *md = &m->media[j];
        if (!str_eq(md->type, "AUDIO") || !str_same(md->group, group)) {
            continue;
        }
        if (md->is_default) {
            return (long)j;
        }
        if (first < 0) {
            first = (long)j;
        }
    }
    return first;
}

/* ------------------------------------------------------------------------- */
/* media playlist                                                            */
/* ------------------------------------------------------------------------- */

int pt_hls_parse_media(const char *text, size_t len, pt_hls_playlist *out)
{
    size_t pos = 0, n = 0, cap = 0;
    pt_str line;
    int first = 1, have_dur = 0;
    double pending = 0.0;

    if (out == NULL) {
        return -1;
    }
    memset(out, 0, sizeof *out);
    if (text == NULL) {
        return -1;
    }

    while (next_line(text, len, &pos, &line)) {
        if (line.n == 0) {
            continue;
        }
        if (first) {
            first = 0;
            if (!str_eq(line, "#EXTM3U")) {
                goto bad;
            }
            continue;
        }
        if (line.p[0] == '#') {
            if (str_starts(line, "#EXTINF:")) {
                pt_str v = after_prefix(line, "#EXTINF:");
                size_t k = 0;

                while (k < v.n && v.p[k] != ',') {
                    k++;
                }
                v.n = k;
                if (!parse_decimal(v, &pending)) {
                    pending = 0.0;
                }
                have_dur = 1;
            } else if (str_starts(line, "#EXT-X-TARGETDURATION:")) {
                pt_str v = after_prefix(line, "#EXT-X-TARGETDURATION:");
                double d = 0.0;
                if (parse_decimal(v, &d)) {
                    out->target_duration = d;
                }
            } else if (str_starts(line, "#EXT-X-MEDIA-SEQUENCE:")) {
                out->media_sequence = parse_long(after_prefix(line, "#EXT-X-MEDIA-SEQUENCE:"));
            } else if (str_starts(line, "#EXT-X-MAP:")) {
                out->has_map = 1;
            } else if (str_starts(line, "#EXT-X-KEY:")) {
                pt_str a = after_prefix(line, "#EXT-X-KEY:");
                const char *c = a.p, *e = a.p + a.n;
                pt_str k, v;
                while (attr_next(&c, e, &k, &v)) {
                    if (str_eq(k, "METHOD") && !str_eq(v, "NONE")) {
                        out->encrypted = 1;
                    }
                }
            } else if (str_eq(line, "#EXT-X-ENDLIST")) {
                out->ended = 1;
            }
            continue;
        }
        /* a segment URI */
        PT_GROW(out->segments, cap, n + 1);
        out->segments[n].uri = line;
        out->segments[n].duration = have_dur ? pending : 0.0;
        n++;
        out->n_segments = n;
        have_dur = 0;
        pending = 0.0;
    }
    if (first) {
        goto bad;
    }
    return 0;

oom:
bad:
    pt_hls_playlist_free(out);
    return -1;
}

void pt_hls_playlist_free(pt_hls_playlist *p)
{
    if (p == NULL) {
        return;
    }
    free(p->segments);
    memset(p, 0, sizeof *p);
}

double pt_hls_total_duration(const pt_hls_playlist *p)
{
    double total = 0.0;
    size_t i;

    if (p == NULL) {
        return 0.0;
    }
    for (i = 0; i < p->n_segments; i++) {
        total += p->segments[i].duration;
    }
    return total;
}

/* ------------------------------------------------------------------------- */
/* packed audio: ID3v2 and ADTS                                              */
/* ------------------------------------------------------------------------- */

size_t pt_id3_tag_size(const unsigned char *p, size_t len)
{
    size_t size;

    if (p == NULL || len < 10) {
        return 0;
    }
    if (p[0] != 'I' || p[1] != 'D' || p[2] != '3') {
        return 0;
    }
    if (p[3] == 0xFF || p[4] == 0xFF) {
        return 0;
    }
    if ((p[6] | p[7] | p[8] | p[9]) & 0x80) {          /* syncsafe: no high bits */
        return 0;
    }
    size = ((size_t)p[6] << 21) | ((size_t)p[7] << 14) | ((size_t)p[8] << 7) | (size_t)p[9];
    size += 10;
    if (p[5] & 0x10) {                                  /* footer present (v2.4) */
        size += 10;
    }
    return size;
}

int pt_adts_frame_length(const unsigned char *p, size_t len)
{
    unsigned flen;

    if (p == NULL || len < 7) {
        return 0;
    }
    /* syncword 0xFFF, layer 00 (bits 2..1 of byte 1); ID and protection bits are free */
    if (p[0] != 0xFF || (p[1] & 0xF6) != 0xF0) {
        return 0;
    }
    if (((p[2] >> 2) & 0x0F) > 12) {                    /* 13..15 are reserved */
        return 0;
    }
    flen = ((unsigned)(p[3] & 0x03) << 11) | ((unsigned)p[4] << 3) | ((unsigned)(p[5] >> 5) & 0x07);
    if (flen < 7) {
        return 0;
    }
    return (int)flen;
}

size_t pt_adts_find_sync(const unsigned char *p, size_t len, size_t start)
{
    size_t i;

    if (p == NULL) {
        return len;
    }
    for (i = start; i + 7 <= len; i++) {
        if (pt_adts_frame_length(p + i, len - i) > 0) {
            return i;
        }
    }
    return len;
}

/* ------------------------------------------------------------------------- */
/* URI resolution                                                            */
/* ------------------------------------------------------------------------- */

static int put(char *out, size_t out_size, size_t *used, const char *s, size_t n)
{
    if (n > out_size - 1 - *used) {
        return -1;
    }
    memcpy(out + *used, s, n);
    *used += n;
    return 0;
}

int pt_url_resolve(const char *base, size_t base_len, const char *ref, size_t ref_len,
                   char *out, size_t out_size)
{
    size_t scheme_len, auth_end, path_end, dir_end, used = 0;
    size_t i;

    if (base == NULL || ref == NULL || out == NULL || out_size == 0) {
        return -1;
    }
    if (ci_prefix(ref, ref_len, "https://") || ci_prefix(ref, ref_len, "http://")) {
        if (put(out, out_size, &used, ref, ref_len) != 0) {
            return -1;
        }
        out[used] = '\0';
        return 0;
    }
    if (ci_prefix(base, base_len, "https://")) {
        scheme_len = 8;
    } else if (ci_prefix(base, base_len, "http://")) {
        scheme_len = 7;
    } else {
        return -1;
    }
    /* the authority ends at the first '/', '?' or '#' after "scheme://" */
    auth_end = scheme_len;
    while (auth_end < base_len && base[auth_end] != '/' && base[auth_end] != '?' && base[auth_end] != '#') {
        auth_end++;
    }
    /* the path (and so the directory) ends at the query or fragment */
    path_end = base_len;
    for (i = auth_end; i < base_len; i++) {
        if (base[i] == '?' || base[i] == '#') {
            path_end = i;
            break;
        }
    }

    if (ref_len >= 2 && ref[0] == '/' && ref[1] == '/') {
        if (put(out, out_size, &used, base, scheme_len - 2) != 0) {   /* "https:" */
            return -1;
        }
        if (put(out, out_size, &used, ref, ref_len) != 0) {
            return -1;
        }
    } else if (ref_len >= 1 && ref[0] == '/') {
        if (put(out, out_size, &used, base, auth_end) != 0) {
            return -1;
        }
        if (put(out, out_size, &used, ref, ref_len) != 0) {
            return -1;
        }
    } else {
        /* relative path: keep the directory of the base path */
        dir_end = auth_end;
        for (i = auth_end; i < path_end; i++) {
            if (base[i] == '/') {
                dir_end = i + 1;
            }
        }
        if (put(out, out_size, &used, base, dir_end) != 0) {
            return -1;
        }
        if (dir_end == auth_end) {
            if (put(out, out_size, &used, "/", 1) != 0) {
                return -1;
            }
        }
        if (put(out, out_size, &used, ref, ref_len) != 0) {
            return -1;
        }
    }
    out[used] = '\0';
    return 0;
}
