/*
 * pt_sig.h -- the challenges of a YouTube stream URL and the URL built from their answers (docs/PLAN.md,
 * "Playback"). Pure C99, no Objective-C; the answers are computed by the server (api.cgi/ejs/solve).
 *
 * A format of the web player has either a plain `url`, or a `signatureCipher` (a query-style text with
 * `s` (the scrambled signature), `sp` (the parameter the answer goes into; "signature" when absent) and
 * `url`). The URL always carries the parameter `n` (throttling), which has to be replaced by its answer.
 * So a format has up to two challenges: n (in the URL) and s (in the cipher). This module:
 *   pt_sig_split   takes the format's cipher or url and returns the URL without answers, s, sp and n
 *   pt_sig_finish  replaces n by its answer and adds sp=<answer of s> to the URL
 * Both work on the values as YouTube sends them (percent-encoded). The answers are percent-encoded here.
 */
#ifndef PT_SIG_H
#define PT_SIG_H

#include <stddef.h>

enum pt_sig_err {
    PT_SIG_OK = 0,
    PT_SIG_E_PARAM,     /* no URL, or the URL is not http(s) */
    PT_SIG_E_NOMEM,
    PT_SIG_E_FORMAT    /* a cipher without s or url */
};

typedef struct pt_sig_parts {
    char *url;         /* the URL without the answers (the decoded url of a cipher, or the plain url) */
    char *s;           /* the scrambled signature (decoded), NULL when the format has no cipher */
    char *sp;          /* the parameter the answer of s goes into ("signature" by default), NULL with s */
    char *n;           /* the value of the n parameter (decoded), NULL when the URL has no n */
} pt_sig_parts;

/*
 * cipher: the signatureCipher (or cipher) text of a format, or NULL. url: the plain url of a format, or NULL.
 * The cipher is used when it is given. On success every field of *out is set or NULL; free it with
 * pt_sig_parts_free(). The challenges are the non-NULL s and n.
 */
int pt_sig_split(const char *cipher, const char *url, pt_sig_parts *out);

/*
 * The final URL: when p->n is set, its value is replaced by n_answer (percent-encoded here); when p->s is
 * set, sp=s_answer is added. A NULL answer for a challenge that exists is an error (PT_SIG_E_PARAM).
 * *out is a malloc'd string (free it).
 */
int pt_sig_finish(const pt_sig_parts *p, const char *n_answer, const char *s_answer, char **out);

void pt_sig_parts_free(pt_sig_parts *p);

const char *pt_sig_strerror(int err);

#endif /* PT_SIG_H */
