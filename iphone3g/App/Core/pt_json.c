/*
 * pt_json.c -- iterative JSON parser with an arena-allocated result (see pt_json.h).
 *
 * How it works: values are pushed on one temporary stack (vs). When an array or object
 * closes, its children are the top entries of vs; they are copied into one arena block
 * and popped. Object members are (key, value) pairs on the stack. The arena holds the
 * final tree and all strings; pt_json_free releases it in one go.
 */
#include "pt_json.h"

#include <stdlib.h>
#include <string.h>

#define PT_JSON_ARENA_CHUNK 65536u
#define PT_JSON_MAX_NUMBER 400u

/* ------------------------------------------------------------------------- */
/* Arena                                                                     */
/* ------------------------------------------------------------------------- */

typedef union {
    double d;
    int64_t i;
    void *p;
} pt_json_align;

typedef struct pt_json_chunk {
    struct pt_json_chunk *next;
    size_t used;
    size_t cap;
    pt_json_align pad;          /* forces the data that follows to 8-byte alignment */
} pt_json_chunk;

struct pt_json_doc {
    pt_json_chunk *chunks;
    pt_json root;
};

static void *arena_alloc(pt_json_doc *doc, size_t n)
{
    pt_json_chunk *ch;
    size_t need = (n + 7u) & ~(size_t)7u;
    size_t cap;
    unsigned char *base;

    if (need == 0) {
        need = 8;
    }
    if (doc->chunks == NULL || doc->chunks->cap - doc->chunks->used < need) {
        cap = need > PT_JSON_ARENA_CHUNK ? need : PT_JSON_ARENA_CHUNK;
        ch = (pt_json_chunk *)malloc(sizeof(pt_json_chunk) + cap);
        if (ch == NULL) {
            return NULL;
        }
        ch->used = 0;
        ch->cap = cap;
        ch->next = doc->chunks;
        doc->chunks = ch;
    }
    ch = doc->chunks;
    base = (unsigned char *)ch + sizeof(pt_json_chunk);
    ch->used += need;
    return base + (ch->used - need);
}

/* ------------------------------------------------------------------------- */
/* Parser state                                                              */
/* ------------------------------------------------------------------------- */

typedef struct {
    size_t base;      /* index in vs where this container's children start */
    int is_obj;
} pt_json_frame;

typedef struct {
    const unsigned char *s;
    size_t n;
    size_t pos;
    pt_json_doc *doc;
    pt_json_error *err;

    pt_json *vs;          /* value stack */
    size_t vn;
    size_t vcap;

    pt_json_frame *fr;    /* open containers */
    size_t fn;
    size_t fcap;

    unsigned char *sb;    /* decoded-string scratch */
    size_t sn;
    size_t scap;

    unsigned long nodes;
} pt_parser;

static int fail(pt_parser *p, int code)
{
    if (p->err != NULL) {
        p->err->code = code;
        p->err->offset = p->pos;
    }
    return code;
}

static int push_value(pt_parser *p, const pt_json *v)
{
    if (p->nodes >= PT_JSON_MAX_NODES) {
        return fail(p, PT_JSON_E_LIMIT);
    }
    if (p->vn == p->vcap) {
        size_t ncap = p->vcap ? p->vcap * 2 : 64;
        pt_json *nv = (pt_json *)realloc(p->vs, ncap * sizeof *nv);
        if (nv == NULL) {
            return fail(p, PT_JSON_E_NOMEM);
        }
        p->vs = nv;
        p->vcap = ncap;
    }
    p->vs[p->vn++] = *v;
    p->nodes++;
    return PT_JSON_OK;
}

static int push_frame(pt_parser *p, int is_obj)
{
    if (p->fn >= PT_JSON_MAX_DEPTH) {
        return fail(p, PT_JSON_E_DEPTH);
    }
    if (p->fn == p->fcap) {
        size_t ncap = p->fcap ? p->fcap * 2 : 16;
        pt_json_frame *nf = (pt_json_frame *)realloc(p->fr, ncap * sizeof *nf);
        if (nf == NULL) {
            return fail(p, PT_JSON_E_NOMEM);
        }
        p->fr = nf;
        p->fcap = ncap;
    }
    p->fr[p->fn].base = p->vn;
    p->fr[p->fn].is_obj = is_obj;
    p->fn++;
    return PT_JSON_OK;
}

static void skip_ws(pt_parser *p)
{
    while (p->pos < p->n) {
        unsigned char c = p->s[p->pos];
        if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
            break;
        }
        p->pos++;
    }
}

/* ------------------------------------------------------------------------- */
/* Strings                                                                   */
/* ------------------------------------------------------------------------- */

static int sb_put(pt_parser *p, const void *data, size_t n)
{
    if (p->sn + n > p->scap) {
        size_t ncap = p->scap ? p->scap : 256;
        unsigned char *nb;
        while (ncap < p->sn + n) {
            ncap *= 2;
        }
        nb = (unsigned char *)realloc(p->sb, ncap);
        if (nb == NULL) {
            return PT_JSON_E_NOMEM;
        }
        p->sb = nb;
        p->scap = ncap;
    }
    memcpy(p->sb + p->sn, data, n);
    p->sn += n;
    return PT_JSON_OK;
}

static int sb_put_utf8(pt_parser *p, unsigned long cp)
{
    unsigned char b[4];
    if (cp < 0x80) {
        b[0] = (unsigned char)cp;
        return sb_put(p, b, 1);
    }
    if (cp < 0x800) {
        b[0] = (unsigned char)(0xC0 | (cp >> 6));
        b[1] = (unsigned char)(0x80 | (cp & 0x3F));
        return sb_put(p, b, 2);
    }
    if (cp < 0x10000) {
        b[0] = (unsigned char)(0xE0 | (cp >> 12));
        b[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
        b[2] = (unsigned char)(0x80 | (cp & 0x3F));
        return sb_put(p, b, 3);
    }
    b[0] = (unsigned char)(0xF0 | (cp >> 18));
    b[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
    b[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
    b[3] = (unsigned char)(0x80 | (cp & 0x3F));
    return sb_put(p, b, 4);
}

static int hexdigit(unsigned char c)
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

/* Four hex digits at s[i..i+3]; returns -1 if missing or not hex. */
static long hex4(const unsigned char *s, size_t n, size_t i)
{
    long v = 0;
    size_t k;
    if (i + 4 > n) {
        return -1;
    }
    for (k = 0; k < 4; k++) {
        int d = hexdigit(s[i + k]);
        if (d < 0) {
            return -1;
        }
        v = v * 16 + d;
    }
    return v;
}

/* Length of the UTF-8 sequence starting at s (avail bytes), or 0 if invalid. */
static size_t utf8_len(const unsigned char *s, size_t avail)
{
    unsigned char c0 = s[0];
    unsigned char lo = 0x80;
    unsigned char hi = 0xBF;
    size_t len;

    if (c0 >= 0xC2 && c0 <= 0xDF) {
        len = 2;
    } else if (c0 >= 0xE0 && c0 <= 0xEF) {
        len = 3;
        if (c0 == 0xE0) {
            lo = 0xA0;
        } else if (c0 == 0xED) {
            hi = 0x9F;   /* no UTF-16 surrogates in UTF-8 */
        }
    } else if (c0 >= 0xF0 && c0 <= 0xF4) {
        len = 4;
        if (c0 == 0xF0) {
            lo = 0x90;
        } else if (c0 == 0xF4) {
            hi = 0x8F;
        }
    } else {
        return 0;
    }
    if (avail < len) {
        return 0;
    }
    if (s[1] < lo || s[1] > hi) {
        return 0;
    }
    {
        size_t k;
        for (k = 2; k < len; k++) {
            if (s[k] < 0x80 || s[k] > 0xBF) {
                return 0;
            }
        }
    }
    return len;
}

/* Parse the string at p->pos (which must be '"'). On success the decoded bytes are in
 * p->sb[0..p->sn) and p->pos is just past the closing quote. */
static int scan_string(pt_parser *p)
{
    size_t i = p->pos + 1;

    p->sn = 0;
    for (;;) {
        size_t j;

        if (i >= p->n) {
            p->pos = i;
            return fail(p, PT_JSON_E_STRING);
        }
        /* Fast path: a run of plain ASCII. */
        j = i;
        while (j < p->n) {
            unsigned char c = p->s[j];
            if (c < 0x20 || c >= 0x80 || c == '"' || c == '\\') {
                break;
            }
            j++;
        }
        if (j > i) {
            int rc = sb_put(p, p->s + i, j - i);
            if (rc != PT_JSON_OK) {
                p->pos = j;
                return fail(p, rc);
            }
            i = j;
            continue;
        }
        if (i >= p->n) {
            p->pos = i;
            return fail(p, PT_JSON_E_STRING);
        }
        {
            unsigned char c = p->s[i];
            if (c == '"') {
                p->pos = i + 1;
                return PT_JSON_OK;
            }
            if (c < 0x20) {
                p->pos = i;
                return fail(p, PT_JSON_E_STRING);
            }
            if (c == '\\') {
                unsigned char e;
                int rc;
                if (i + 1 >= p->n) {
                    p->pos = i;
                    return fail(p, PT_JSON_E_STRING);
                }
                e = p->s[i + 1];
                switch (e) {
                case '"':  rc = sb_put(p, "\"", 1); i += 2; break;
                case '\\': rc = sb_put(p, "\\", 1); i += 2; break;
                case '/':  rc = sb_put(p, "/", 1); i += 2; break;
                case 'b':  rc = sb_put(p, "\b", 1); i += 2; break;
                case 'f':  rc = sb_put(p, "\f", 1); i += 2; break;
                case 'n':  rc = sb_put(p, "\n", 1); i += 2; break;
                case 'r':  rc = sb_put(p, "\r", 1); i += 2; break;
                case 't':  rc = sb_put(p, "\t", 1); i += 2; break;
                case 'u': {
                    long cp = hex4(p->s, p->n, i + 2);
                    if (cp < 0) {
                        p->pos = i;
                        return fail(p, PT_JSON_E_ESCAPE);
                    }
                    i += 6;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        long lo = -1;
                        if (i + 1 < p->n && p->s[i] == '\\' && p->s[i + 1] == 'u') {
                            lo = hex4(p->s, p->n, i + 2);
                        }
                        if (lo >= 0xDC00 && lo <= 0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            i += 6;
                        } else {
                            cp = 0xFFFD;   /* lone high surrogate */
                        }
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        cp = 0xFFFD;       /* lone low surrogate */
                    }
                    rc = sb_put_utf8(p, (unsigned long)cp);
                    break;
                }
                default:
                    p->pos = i;
                    return fail(p, PT_JSON_E_ESCAPE);
                }
                if (rc != PT_JSON_OK) {
                    p->pos = i;
                    return fail(p, rc);
                }
                continue;
            }
            /* c >= 0x80: validate one UTF-8 sequence and copy it. */
            {
                size_t len = utf8_len(p->s + i, p->n - i);
                int rc;
                if (len == 0) {
                    p->pos = i;
                    return fail(p, PT_JSON_E_UTF8);
                }
                rc = sb_put(p, p->s + i, len);
                if (rc != PT_JSON_OK) {
                    p->pos = i;
                    return fail(p, rc);
                }
                i += len;
            }
        }
    }
}

/* Scan a string and store it as a STRING node with its own arena copy. */
static int parse_string_node(pt_parser *p, pt_json *node)
{
    char *dst;
    int rc = scan_string(p);

    if (rc != PT_JSON_OK) {
        return rc;
    }
    if (p->sn > 0xFFFFFFFFu) {
        return fail(p, PT_JSON_E_LIMIT);
    }
    dst = (char *)arena_alloc(p->doc, p->sn + 1);
    if (dst == NULL) {
        return fail(p, PT_JSON_E_NOMEM);
    }
    if (p->sn > 0) {
        memcpy(dst, p->sb, p->sn);
    }
    dst[p->sn] = '\0';
    memset(node, 0, sizeof *node);
    node->type = PT_JSON_STRING;
    node->count = (uint32_t)p->sn;
    node->v.string = dst;
    return PT_JSON_OK;
}

/* ------------------------------------------------------------------------- */
/* Numbers and literals                                                      */
/* ------------------------------------------------------------------------- */

static int is_digit(unsigned char c)
{
    return c >= '0' && c <= '9';
}

static int parse_number_node(pt_parser *p, pt_json *node)
{
    size_t start = p->pos;
    size_t i = start;
    size_t len;
    int neg = 0;
    int is_float = 0;
    char tmp[PT_JSON_MAX_NUMBER + 1];

    if (i < p->n && p->s[i] == '-') {
        neg = 1;
        i++;
    }
    if (i >= p->n || !is_digit(p->s[i])) {
        p->pos = i;
        return fail(p, PT_JSON_E_NUMBER);
    }
    if (p->s[i] == '0') {
        i++;
    } else {
        while (i < p->n && is_digit(p->s[i])) {
            i++;
        }
    }
    if (i < p->n && p->s[i] == '.') {
        is_float = 1;
        i++;
        if (i >= p->n || !is_digit(p->s[i])) {
            p->pos = i;
            return fail(p, PT_JSON_E_NUMBER);
        }
        while (i < p->n && is_digit(p->s[i])) {
            i++;
        }
    }
    if (i < p->n && (p->s[i] == 'e' || p->s[i] == 'E')) {
        is_float = 1;
        i++;
        if (i < p->n && (p->s[i] == '+' || p->s[i] == '-')) {
            i++;
        }
        if (i >= p->n || !is_digit(p->s[i])) {
            p->pos = i;
            return fail(p, PT_JSON_E_NUMBER);
        }
        while (i < p->n && is_digit(p->s[i])) {
            i++;
        }
    }
    len = i - start;
    if (len > PT_JSON_MAX_NUMBER) {
        p->pos = start;
        return fail(p, PT_JSON_E_NUMBER);
    }
    memset(node, 0, sizeof *node);
    node->type = PT_JSON_NUMBER;
    if (!is_float) {
        uint64_t mag = 0;
        size_t k;
        int ok = 1;
        for (k = start + (neg ? 1 : 0); k < i; k++) {
            unsigned d = (unsigned)(p->s[k] - '0');
            if (mag > (UINT64_MAX - d) / 10u) {
                ok = 0;
                break;
            }
            mag = mag * 10u + d;
        }
        if (ok) {
            if (neg && mag <= (uint64_t)INT64_MAX + 1u) {
                node->is_int = 1;
                node->integer = (mag == (uint64_t)INT64_MAX + 1u) ? INT64_MIN : -(int64_t)mag;
            } else if (!neg && mag <= (uint64_t)INT64_MAX) {
                node->is_int = 1;
                node->integer = (int64_t)mag;
            }
        }
    }
    memcpy(tmp, p->s + start, len);
    tmp[len] = '\0';
    node->v.number = strtod(tmp, NULL);
    p->pos = i;
    return PT_JSON_OK;
}

static int match_literal(pt_parser *p, const char *lit, size_t litlen)
{
    if (p->n - p->pos < litlen || memcmp(p->s + p->pos, lit, litlen) != 0) {
        return 0;
    }
    p->pos += litlen;
    return 1;
}

/* Parse one scalar (string, number, true, false, null) into node. */
static int parse_scalar(pt_parser *p, pt_json *node)
{
    unsigned char c;

    if (p->pos >= p->n) {
        return fail(p, PT_JSON_E_SYNTAX);
    }
    c = p->s[p->pos];
    if (c == '"') {
        return parse_string_node(p, node);
    }
    if (c == '-' || is_digit(c)) {
        return parse_number_node(p, node);
    }
    memset(node, 0, sizeof *node);
    if (match_literal(p, "true", 4)) {
        node->type = PT_JSON_BOOL;
        node->boolean = 1;
        return PT_JSON_OK;
    }
    if (match_literal(p, "false", 5)) {
        node->type = PT_JSON_BOOL;
        node->boolean = 0;
        return PT_JSON_OK;
    }
    if (match_literal(p, "null", 4)) {
        node->type = PT_JSON_NULL;
        return PT_JSON_OK;
    }
    return fail(p, PT_JSON_E_SYNTAX);
}

/* ------------------------------------------------------------------------- */
/* Containers                                                                */
/* ------------------------------------------------------------------------- */

/* Close the innermost container: move its children from vs into the arena and push the
 * container itself as a value of its parent (or as the root). */
static int close_container(pt_parser *p, int is_obj)
{
    pt_json_frame *f;
    size_t base;
    size_t count;
    pt_json node;

    if (p->fn == 0) {
        return fail(p, PT_JSON_E_SYNTAX);
    }
    p->fn--;
    f = &p->fr[p->fn];
    base = f->base;
    memset(&node, 0, sizeof node);
    if (is_obj) {
        size_t i;
        pt_json_member *members;

        count = (p->vn - base) / 2;
        node.type = PT_JSON_OBJECT;
        node.count = (uint32_t)count;
        if (count > 0) {
            members = (pt_json_member *)arena_alloc(p->doc, count * sizeof *members);
            if (members == NULL) {
                return fail(p, PT_JSON_E_NOMEM);
            }
            for (i = 0; i < count; i++) {
                const pt_json *key = &p->vs[base + 2 * i];
                members[i].key = key->v.string;
                members[i].key_len = key->count;
                members[i].value = p->vs[base + 2 * i + 1];
            }
            node.v.members = members;
        }
    } else {
        pt_json *items;

        count = p->vn - base;
        node.type = PT_JSON_ARRAY;
        node.count = (uint32_t)count;
        if (count > 0) {
            items = (pt_json *)arena_alloc(p->doc, count * sizeof *items);
            if (items == NULL) {
                return fail(p, PT_JSON_E_NOMEM);
            }
            memcpy(items, p->vs + base, count * sizeof *items);
            node.v.items = items;
        }
    }
    p->vn = base;
    return push_value(p, &node);
}

/* Parse an object key at p->pos (must be '"') and push it as a STRING node. */
static int parse_key(pt_parser *p)
{
    pt_json key;
    int rc;

    if (p->pos >= p->n || p->s[p->pos] != '"') {
        return fail(p, PT_JSON_E_SYNTAX);
    }
    rc = parse_string_node(p, &key);
    if (rc != PT_JSON_OK) {
        return rc;
    }
    return push_value(p, &key);
}

/* Expect ':' after an object key. */
static int expect_colon(pt_parser *p)
{
    skip_ws(p);
    if (p->pos >= p->n || p->s[p->pos] != ':') {
        return fail(p, PT_JSON_E_SYNTAX);
    }
    p->pos++;
    return PT_JSON_OK;
}

/* Iterative driver. A value is expected, or the position is after a complete value. */
static int run_parser(pt_parser *p)
{
    int expect_value = 1;

    skip_ws(p);
    for (;;) {
        int rc;

        if (expect_value) {
            unsigned char c;

            skip_ws(p);   /* whitespace may follow ',' ':' and '[' */
            if (p->pos >= p->n) {
                return fail(p, PT_JSON_E_SYNTAX);
            }
            c = p->s[p->pos];
            if (c == '{') {
                rc = push_frame(p, 1);
                if (rc != PT_JSON_OK) {
                    return rc;
                }
                p->pos++;
                skip_ws(p);
                if (p->pos < p->n && p->s[p->pos] == '}') {
                    p->pos++;
                    rc = close_container(p, 1);
                    if (rc != PT_JSON_OK) {
                        return rc;
                    }
                    expect_value = 0;
                    continue;
                }
                rc = parse_key(p);
                if (rc != PT_JSON_OK) {
                    return rc;
                }
                skip_ws(p);
                rc = expect_colon(p);
                if (rc != PT_JSON_OK) {
                    return rc;
                }
                expect_value = 1;
                continue;
            }
            if (c == '[') {
                rc = push_frame(p, 0);
                if (rc != PT_JSON_OK) {
                    return rc;
                }
                p->pos++;
                skip_ws(p);
                if (p->pos < p->n && p->s[p->pos] == ']') {
                    p->pos++;
                    rc = close_container(p, 0);
                    if (rc != PT_JSON_OK) {
                        return rc;
                    }
                    expect_value = 0;
                    continue;
                }
                expect_value = 1;
                continue;
            }
            {
                pt_json v;
                rc = parse_scalar(p, &v);
                if (rc != PT_JSON_OK) {
                    return rc;
                }
                rc = push_value(p, &v);
                if (rc != PT_JSON_OK) {
                    return rc;
                }
            }
            expect_value = 0;
            continue;
        }

        /* After a complete value. */
        skip_ws(p);
        if (p->fn == 0) {
            if (p->pos != p->n) {
                return fail(p, PT_JSON_E_SYNTAX);
            }
            return PT_JSON_OK;
        }
        if (p->pos >= p->n) {
            return fail(p, PT_JSON_E_SYNTAX);
        }
        if (p->fr[p->fn - 1].is_obj) {
            unsigned char c = p->s[p->pos];
            if (c == ',') {
                p->pos++;
                skip_ws(p);
                rc = parse_key(p);
                if (rc != PT_JSON_OK) {
                    return rc;
                }
                skip_ws(p);
                rc = expect_colon(p);
                if (rc != PT_JSON_OK) {
                    return rc;
                }
                expect_value = 1;
                continue;
            }
            if (c == '}') {
                p->pos++;
                rc = close_container(p, 1);
                if (rc != PT_JSON_OK) {
                    return rc;
                }
                expect_value = 0;
                continue;
            }
            return fail(p, PT_JSON_E_SYNTAX);
        } else {
            unsigned char c = p->s[p->pos];
            if (c == ',') {
                p->pos++;
                expect_value = 1;
                continue;
            }
            if (c == ']') {
                p->pos++;
                rc = close_container(p, 0);
                if (rc != PT_JSON_OK) {
                    return rc;
                }
                expect_value = 0;
                continue;
            }
            return fail(p, PT_JSON_E_SYNTAX);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Public API                                                                */
/* ------------------------------------------------------------------------- */

void pt_json_free(pt_json_doc *doc)
{
    pt_json_chunk *ch;

    if (doc == NULL) {
        return;
    }
    ch = doc->chunks;
    while (ch != NULL) {
        pt_json_chunk *next = ch->next;
        free(ch);
        ch = next;
    }
    free(doc);
}

pt_json_doc *pt_json_parse(const void *data, size_t len, pt_json_error *err)
{
    pt_parser p;
    pt_json_doc *doc;
    int rc;

    if (err != NULL) {
        err->code = PT_JSON_OK;
        err->offset = 0;
    }
    if (data == NULL || len > 0x7fffffffu) {
        if (err != NULL) {
            err->code = PT_JSON_E_PARAM;
        }
        return NULL;
    }
    doc = (pt_json_doc *)calloc(1, sizeof *doc);
    if (doc == NULL) {
        if (err != NULL) {
            err->code = PT_JSON_E_NOMEM;
        }
        return NULL;
    }
    memset(&p, 0, sizeof p);
    p.s = (const unsigned char *)data;
    p.n = len;
    p.doc = doc;
    p.err = err;

    rc = run_parser(&p);
    if (rc == PT_JSON_OK) {
        if (p.vn != 1) {
            rc = fail(&p, PT_JSON_E_SYNTAX);
        } else {
            doc->root = p.vs[0];
        }
    }
    free(p.vs);
    free(p.fr);
    free(p.sb);
    if (rc != PT_JSON_OK) {
        pt_json_free(doc);
        return NULL;
    }
    return doc;
}

const pt_json *pt_json_root(const pt_json_doc *doc)
{
    return doc != NULL ? &doc->root : NULL;
}

const pt_json *pt_json_get(const pt_json *object, const char *key)
{
    size_t i;
    size_t klen;

    if (object == NULL || key == NULL || object->type != PT_JSON_OBJECT) {
        return NULL;
    }
    klen = strlen(key);
    for (i = 0; i < object->count; i++) {
        const pt_json_member *m = &object->v.members[i];
        if (m->key_len == klen && memcmp(m->key, key, klen) == 0) {
            return &m->value;
        }
    }
    return NULL;
}

const pt_json *pt_json_at(const pt_json *array, size_t index)
{
    if (array == NULL || array->type != PT_JSON_ARRAY || index >= array->count) {
        return NULL;
    }
    return &array->v.items[index];
}

size_t pt_json_count(const pt_json *v)
{
    if (v == NULL || (v->type != PT_JSON_ARRAY && v->type != PT_JSON_OBJECT)) {
        return 0;
    }
    return v->count;
}

const pt_json_member *pt_json_member_at(const pt_json *object, size_t index)
{
    if (object == NULL || object->type != PT_JSON_OBJECT || index >= object->count) {
        return NULL;
    }
    return &object->v.members[index];
}

int pt_json_get_string(const pt_json *v, const char **out, size_t *len)
{
    if (v == NULL || v->type != PT_JSON_STRING) {
        return 0;
    }
    if (out != NULL) {
        *out = v->v.string;
    }
    if (len != NULL) {
        *len = v->count;
    }
    return 1;
}

int pt_json_get_number(const pt_json *v, double *out)
{
    if (v == NULL || v->type != PT_JSON_NUMBER) {
        return 0;
    }
    if (out != NULL) {
        *out = v->v.number;
    }
    return 1;
}

int pt_json_get_int(const pt_json *v, int64_t *out)
{
    if (v == NULL || v->type != PT_JSON_NUMBER || !v->is_int) {
        return 0;
    }
    if (out != NULL) {
        *out = v->integer;
    }
    return 1;
}

int pt_json_get_bool(const pt_json *v, int *out)
{
    if (v == NULL || v->type != PT_JSON_BOOL) {
        return 0;
    }
    if (out != NULL) {
        *out = v->boolean ? 1 : 0;
    }
    return 1;
}

const char *pt_json_strerror(int code)
{
    switch (code) {
    case PT_JSON_OK:       return "no error";
    case PT_JSON_E_PARAM:  return "invalid argument";
    case PT_JSON_E_NOMEM:  return "out of memory";
    case PT_JSON_E_SYNTAX: return "invalid JSON syntax";
    case PT_JSON_E_DEPTH:  return "JSON nested too deeply";
    case PT_JSON_E_NUMBER: return "invalid JSON number";
    case PT_JSON_E_STRING: return "unterminated or invalid JSON string";
    case PT_JSON_E_ESCAPE: return "invalid escape sequence in JSON string";
    case PT_JSON_E_UTF8:   return "invalid UTF-8 in JSON string";
    case PT_JSON_E_LIMIT:  return "JSON document has too many values";
    default:               return "unknown JSON error";
    }
}
