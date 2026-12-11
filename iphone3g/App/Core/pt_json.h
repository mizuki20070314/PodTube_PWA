/*
 * pt_json.h -- JSON parser producing a compact, arena-allocated tree (RFC 8259).
 *
 * Parsing is iterative (no recursion), nesting is limited to 128 levels, and a document
 * may have at most PT_JSON_MAX_NODES values. Strings are validated UTF-8 and returned as
 * NUL-terminated UTF-8 with escapes decoded (\uXXXX, surrogate pairs; a lone surrogate
 * becomes U+FFFD). Numbers are stored as double, plus an int64 when the literal is an
 * integer that fits (is_int).
 *
 * Usage:
 *     pt_json_error e;
 *     pt_json_doc *doc = pt_json_parse(buf, len, &e);
 *     if (!doc) { ... e.code, e.offset ... }
 *     const pt_json *title = pt_json_get(pt_json_root(doc), "title");
 *     ...
 *     pt_json_free(doc);       // frees every node and string at once
 *
 * The tree is read-only; pointers into it are valid until pt_json_free().
 */
#ifndef PT_JSON_H
#define PT_JSON_H

#include <stddef.h>
#include <stdint.h>

#define PT_JSON_MAX_DEPTH 128
#define PT_JSON_MAX_NODES 500000u

typedef struct pt_json_doc pt_json_doc;
typedef struct pt_json pt_json;
typedef struct pt_json_member pt_json_member;

enum pt_json_type {
    PT_JSON_NULL = 0,
    PT_JSON_BOOL,
    PT_JSON_NUMBER,
    PT_JSON_STRING,
    PT_JSON_ARRAY,
    PT_JSON_OBJECT
};

enum pt_json_err {
    PT_JSON_OK = 0,
    PT_JSON_E_PARAM,     /* NULL input, or input larger than 2 GB */
    PT_JSON_E_NOMEM,
    PT_JSON_E_SYNTAX,    /* unexpected character, missing comma/colon/bracket, trailing junk */
    PT_JSON_E_DEPTH,     /* nested deeper than PT_JSON_MAX_DEPTH */
    PT_JSON_E_NUMBER,    /* malformed number, or a number literal longer than 400 characters */
    PT_JSON_E_STRING,    /* unterminated string or raw control character in a string */
    PT_JSON_E_ESCAPE,    /* bad escape sequence or bad \u hex digits */
    PT_JSON_E_UTF8,      /* invalid UTF-8 in a string */
    PT_JSON_E_LIMIT      /* more than PT_JSON_MAX_NODES values */
};

typedef struct pt_json_error {
    int code;            /* enum pt_json_err */
    size_t offset;       /* byte offset in the input where the problem was detected */
} pt_json_error;

/* One value. Fields are valid according to type; do not rely on the others. */
struct pt_json {
    unsigned char type;       /* enum pt_json_type */
    unsigned char is_int;     /* NUMBER: 1 if the literal is an integer in int64 range */
    unsigned char boolean;    /* BOOL: 0 or 1 */
    unsigned char reserved_;
    uint32_t count;           /* STRING: byte length; ARRAY/OBJECT: number of children */
    union {
        double number;                    /* NUMBER (always set) */
        const char *string;              /* STRING: count bytes + NUL */
        const pt_json *items;            /* ARRAY: count elements */
        const pt_json_member *members;   /* OBJECT: count members, in document order */
    } v;
    int64_t integer;                     /* NUMBER with is_int */
};

/* One key/value pair of an object. */
struct pt_json_member {
    const char *key;     /* UTF-8, NUL-terminated (may contain NUL bytes: use key_len) */
    uint32_t key_len;
    pt_json value;
};

pt_json_doc *pt_json_parse(const void *data, size_t len, pt_json_error *err);
void pt_json_free(pt_json_doc *doc);
const pt_json *pt_json_root(const pt_json_doc *doc);

/* Lookup helpers. All return NULL / 0 on a type mismatch or a missing key. */
const pt_json *pt_json_get(const pt_json *object, const char *key);   /* first match */
const pt_json *pt_json_at(const pt_json *array, size_t index);
size_t pt_json_count(const pt_json *v);                               /* ARRAY/OBJECT only */
const pt_json_member *pt_json_member_at(const pt_json *object, size_t index);

/* Typed accessors. Return 1 on success and store the value; 0 if the type does not match. */
int pt_json_get_string(const pt_json *v, const char **out, size_t *len);
int pt_json_get_number(const pt_json *v, double *out);
int pt_json_get_int(const pt_json *v, int64_t *out);   /* only integer literals */
int pt_json_get_bool(const pt_json *v, int *out);

const char *pt_json_strerror(int code);

#endif /* PT_JSON_H */
