/*
 * pt_sig.c -- see pt_sig.h. Portable C99; string handling only.
 *
 * Query-style texts are read the way the URL parser of the original app reads them: a key ends at '=' and
 * a value at '&'; in a cipher, '+' is a space (the decoding of parse_qs). The URL's own text is not
 * changed except for the replaced or added parameters.
 */
#include "pt_sig.h"

#include <stdlib.h>
#include <string.h>

static int hexval(char c)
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

/* [in, in+n) percent-decoded; '+' is a space when plus_space. NULL when out of memory. */
static char *decode(const char *in, size_t n, int plus_space)
{
    char *out = (char *)malloc(n + 1);
    size_t i, k = 0;

    if (out == NULL) {
        return NULL;
    }
    for (i = 0; i < n; i++) {
        char c = in[i];
        int h, l;

        if (c == '%' && i + 2 < n && (h = hexval(in[i + 1])) >= 0 && (l = hexval(in[i + 2])) >= 0) {
            out[k++] = (char)(h * 16 + l);
            i += 2;
        } else if (c == '+' && plus_space) {
            out[k++] = ' ';
        } else {
            out[k++] = c;
        }
    }
    out[k] = '\0';
    return out;
}

/* [in, in+n) with every byte outside A-Z a-z 0-9 - . _ ~ percent-encoded. NULL when out of memory. */
static char *encode(const char *in, size_t n)
{
    static const char hex[] = "0123456789ABCDEF";
    char *out = (char *)malloc(3 * n + 1);
    size_t i, k = 0;

    if (out == NULL) {
        return NULL;
    }
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)in[i];

        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')
            || c == '-' || c == '.' || c == '_' || c == '~') {
            out[k++] = (char)c;
        } else {
            out[k++] = '%';
            out[k++] = hex[c >> 4];
            out[k++] = hex[c & 15];
        }
    }
    out[k] = '\0';
    return out;
}

/*
 * Finds the first parameter `name` in a query text (keys separated by '&', the text starts at a key).
 * On success *ks is the start of its key (in the text) and *vs..*ve is its value.
 */
static int find_kv(const char *query, const char *name, const char **ks, const char **vs, const char **ve)
{
    size_t nl = strlen(name);
    const char *p = query;

    while (p != NULL && *p != '\0') {
        const char *amp = strchr(p, '&');
        const char *end = (amp != NULL) ? amp : p + strlen(p);

        if ((size_t)(end - p) > nl && strncmp(p, name, nl) == 0 && p[nl] == '=') {
            *ks = p;
            *vs = p + nl + 1;
            *ve = end;
            return 1;
        }
        p = (amp != NULL) ? amp + 1 : NULL;
    }
    return 0;
}

/* The query text of a URL (after the first '?'), or NULL. */
static const char *url_query(const char *url)
{
    const char *q = strchr(url, '?');

    return (q != NULL) ? q + 1 : NULL;
}

/* a + b (lengths given), malloc'd. NULL when out of memory. */
static char *concat(const char *a, size_t al, const char *b, size_t bl)
{
    char *out = (char *)malloc(al + bl + 1);

    if (out == NULL) {
        return NULL;
    }
    memcpy(out, a, al);
    memcpy(out + al, b, bl);
    out[al + bl] = '\0';
    return out;
}

/* a + b + c (NUL-terminated strings), malloc'd. NULL when out of memory. */
static char *join3(const char *a, const char *b, const char *c)
{
    size_t al = strlen(a), bl = strlen(b), cl = strlen(c);
    char *out = (char *)malloc(al + bl + cl + 1);

    if (out == NULL) {
        return NULL;
    }
    memcpy(out, a, al);
    memcpy(out + al, b, bl);
    memcpy(out + al + bl, c, cl);
    out[al + bl + cl] = '\0';
    return out;
}

static int is_http_url(const char *u)
{
    return strncmp(u, "https://", 8) == 0 || strncmp(u, "http://", 7) == 0;
}

int pt_sig_split(const char *cipher, const char *url, pt_sig_parts *out)
{
    const char *ks, *vs, *ve;
    const char *q;

    if (out == NULL) {
        return PT_SIG_E_PARAM;
    }
    memset(out, 0, sizeof *out);
    if (cipher != NULL && cipher[0] != '\0') {
        const char *s_v = NULL, *s_e = NULL, *sp_v = NULL, *sp_e = NULL, *u_v = NULL, *u_e = NULL;

        if (find_kv(cipher, "s", &ks, &vs, &ve)) {
            s_v = vs;
            s_e = ve;
        }
        if (find_kv(cipher, "sp", &ks, &vs, &ve)) {
            sp_v = vs;
            sp_e = ve;
        }
        if (find_kv(cipher, "url", &ks, &vs, &ve)) {
            u_v = vs;
            u_e = ve;
        }
        if (s_v == NULL || u_v == NULL) {
            return PT_SIG_E_FORMAT;
        }
        out->s = decode(s_v, (size_t)(s_e - s_v), 1);
        if (sp_v != NULL) {
            out->sp = decode(sp_v, (size_t)(sp_e - sp_v), 1);
        } else {
            out->sp = (char *)malloc(sizeof "signature");
            if (out->sp != NULL) {
                memcpy(out->sp, "signature", sizeof "signature");
            }
        }
        out->url = decode(u_v, (size_t)(u_e - u_v), 0);
        if (out->s == NULL || out->sp == NULL || out->url == NULL) {
            pt_sig_parts_free(out);
            return PT_SIG_E_NOMEM;
        }
    } else if (url != NULL) {
        out->url = (char *)malloc(strlen(url) + 1);
        if (out->url == NULL) {
            return PT_SIG_E_NOMEM;
        }
        strcpy(out->url, url);
    } else {
        return PT_SIG_E_PARAM;
    }
    if (!is_http_url(out->url)) {
        pt_sig_parts_free(out);
        return PT_SIG_E_PARAM;
    }
    q = url_query(out->url);
    if (q != NULL && find_kv(q, "n", &ks, &vs, &ve)) {
        out->n = decode(vs, (size_t)(ve - vs), 0);
        if (out->n == NULL) {
            pt_sig_parts_free(out);
            return PT_SIG_E_NOMEM;
        }
    }
    return PT_SIG_OK;
}

/* The URL with the value of `name` replaced by `value` (already encoded), or with name=value appended. */
static char *replace_param(const char *url, const char *name, const char *value)
{
    const char *q = url_query(url);
    const char *ks = NULL, *vs = NULL, *ve = NULL;
    size_t ul = strlen(url);
    char *out;

    if (q != NULL && find_kv(q, name, &ks, &vs, &ve)) {
        size_t pl = (size_t)(vs - url);          /* up to and including "name=" */
        size_t rl = ul - (size_t)(ve - url);     /* from the end of the value, the NUL included */
        size_t vl = strlen(value);

        out = (char *)malloc(pl + vl + rl + 1);
        if (out == NULL) {
            return NULL;
        }
        memcpy(out, url, pl);
        memcpy(out + pl, value, vl);
        memcpy(out + pl + vl, ve, rl);
        out[pl + vl + rl] = '\0';
        return out;
    }
    {
        char *kv = join3(name, "=", value);
        const char *sep;

        if (kv == NULL) {
            return NULL;
        }
        sep = (q != NULL) ? "&" : "?";
        out = concat(url, ul, sep, 1);
        if (out != NULL) {
            char *o2 = concat(out, ul + 1, kv, strlen(kv));
            free(out);
            out = o2;
        }
        free(kv);
        return out;
    }
}

int pt_sig_finish(const pt_sig_parts *p, const char *n_answer, const char *s_answer, char **out)
{
    char *cur;
    char *enc;

    if (p == NULL || out == NULL || p->url == NULL) {
        return PT_SIG_E_PARAM;
    }
    *out = NULL;
    cur = concat(p->url, strlen(p->url), "", 0);
    if (cur == NULL) {
        return PT_SIG_E_NOMEM;
    }
    if (p->n != NULL) {
        char *next;

        if (n_answer == NULL) {
            free(cur);
            return PT_SIG_E_PARAM;
        }
        enc = encode(n_answer, strlen(n_answer));
        if (enc == NULL) {
            free(cur);
            return PT_SIG_E_NOMEM;
        }
        next = replace_param(cur, "n", enc);
        free(enc);
        free(cur);
        if (next == NULL) {
            return PT_SIG_E_NOMEM;
        }
        cur = next;
    }
    if (p->s != NULL) {
        char *next;
        char *kv;
        const char *name = (p->sp != NULL) ? p->sp : "signature";

        if (s_answer == NULL) {
            free(cur);
            return PT_SIG_E_PARAM;
        }
        enc = encode(s_answer, strlen(s_answer));
        if (enc == NULL) {
            free(cur);
            return PT_SIG_E_NOMEM;
        }
        kv = join3(name, "=", enc);
        free(enc);
        if (kv == NULL) {
            free(cur);
            return PT_SIG_E_NOMEM;
        }
        next = replace_param(cur, name, kv + strlen(name) + 1);
        free(kv);
        free(cur);
        if (next == NULL) {
            return PT_SIG_E_NOMEM;
        }
        cur = next;
    }
    *out = cur;
    return PT_SIG_OK;
}

void pt_sig_parts_free(pt_sig_parts *p)
{
    if (p == NULL) {
        return;
    }
    free(p->url);
    free(p->s);
    free(p->sp);
    free(p->n);
    memset(p, 0, sizeof *p);
}

const char *pt_sig_strerror(int err)
{
    switch (err) {
        case PT_SIG_OK: return "ok";
        case PT_SIG_E_PARAM: return "no usable URL (or not http)";
        case PT_SIG_E_NOMEM: return "out of memory";
        case PT_SIG_E_FORMAT: return "cipher without s or url";
        default: return "unknown signature error";
    }
}
