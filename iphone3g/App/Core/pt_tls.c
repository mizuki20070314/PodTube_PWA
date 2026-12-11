/*
 * pt_tls.c -- blocking TLS 1.2 over BearSSL, or plain TCP, behind one API (see pt_tls.h).
 */
#include "pt_tls.h"
#include "pt_sock.h"
#include "pt_trust_anchors.h"
#include "bearssl.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PT_TLS_DEFAULT_TIMEOUT_MS 20000
#define PT_TLS_HOST_MAX 254
#define PT_TLS_SESSION_SLOTS 8

/* ------------------------------------------------------------------------- */
/* Resumption table                                                          */
/* ------------------------------------------------------------------------- */

struct pt_tls_session_slot {
    int used;
    char host[PT_TLS_HOST_MAX + 1];
    unsigned int port;
    br_ssl_session_parameters params;
};

struct pt_tls_sessions {
    struct pt_tls_session_slot slot[PT_TLS_SESSION_SLOTS];
    unsigned int next_victim;
};

pt_tls_sessions *pt_tls_sessions_new(void)
{
    return (pt_tls_sessions *)calloc(1, sizeof(pt_tls_sessions));
}

void pt_tls_sessions_free(pt_tls_sessions *s)
{
    free(s);
}

static struct pt_tls_session_slot *session_find(pt_tls_sessions *s, const char *host,
                                                unsigned int port)
{
    unsigned int i;

    if (s == NULL) {
        return NULL;
    }
    for (i = 0; i < PT_TLS_SESSION_SLOTS; i++) {
        struct pt_tls_session_slot *sl = &s->slot[i];
        if (sl->used && sl->port == port && strcmp(sl->host, host) == 0) {
            return sl;
        }
    }
    return NULL;
}

static void session_store(pt_tls_sessions *s, const char *host, unsigned int port,
                          const br_ssl_session_parameters *params)
{
    struct pt_tls_session_slot *sl;

    if (s == NULL || params->session_id_len == 0) {
        return;
    }
    sl = session_find(s, host, port);
    if (sl == NULL) {
        sl = &s->slot[s->next_victim];
        s->next_victim = (s->next_victim + 1) % PT_TLS_SESSION_SLOTS;
        sl->used = 1;
        sl->port = port;
        memcpy(sl->host, host, strlen(host) + 1);
    }
    sl->params = *params;
}

/* ------------------------------------------------------------------------- */
/* Connection object                                                         */
/* ------------------------------------------------------------------------- */

struct pt_tls_conn {
    pt_socket sock;
    int use_tls;
    int handshake_done;
    int err;          /* PT_TLS_* of the last failure */
    int sys_err;      /* socket error seen by the BearSSL callbacks (0 if none) */
    int br_err;       /* BearSSL engine error, diagnostics */
    int eof;          /* the socket reported end-of-stream */
    int clean_eof;    /* end-of-stream was a TLS close_notify */
    int resumed;
    unsigned int port;
    char host[PT_TLS_HOST_MAX + 1];   /* lower-cased DNS name: SNI, session key */
    pt_tls_sessions *sessions;        /* not owned */
    unsigned char *iobuf;             /* BR_SSL_BUFSIZE_BIDI bytes, owned */
    br_ssl_client_context cc;         /* must not move: BearSSL keeps pointers into it */
    br_x509_minimal_context xc;
    br_sslio_context ioc;
};

/* BearSSL calls these with the connection as context. BearSSL spins forever if a
 * low-level read returns 0, so end-of-stream is reported as -1 and remembered in eof. */
static int low_read(void *ctx, unsigned char *buf, size_t len)
{
    pt_tls_conn *c = (pt_tls_conn *)ctx;
    int r = pt_sock_recv(c->sock, buf, len);

    if (r > 0) {
        return r;
    }
    if (r == 0) {
        c->eof = 1;
        return -1;
    }
    c->sys_err = pt_sock_errno();
    return -1;
}

static int low_write(void *ctx, const unsigned char *buf, size_t len)
{
    pt_tls_conn *c = (pt_tls_conn *)ctx;
    int w = pt_sock_send(c->sock, buf, len);

    if (w > 0) {
        return w;
    }
    c->sys_err = pt_sock_errno();
    return -1;
}

/* Map a certificate-validation code to our error space. */
static int map_x509(int xerr)
{
    switch (xerr) {
    case BR_ERR_X509_EXPIRED:          /* covers "not yet valid" too in BearSSL 0.6 */
    case BR_ERR_X509_TIME_UNKNOWN:
        return PT_TLS_E_CLOCK;
    case BR_ERR_X509_NOT_TRUSTED:
        return PT_TLS_E_UNTRUSTED;
    case BR_ERR_X509_BAD_SERVER_NAME:
    case BR_ERR_X509_DN_MISMATCH:
        return PT_TLS_E_NAME;
    default:
        return PT_TLS_E_CERT;
    }
}

/* The X.509 engine's err field is 0 until it starts a chain, then BR_ERR_X509_OK (32,
 * not 0) while validation succeeds. Only anything else is a certificate error. */
static int x509_failed(const pt_tls_conn *c)
{
    return c->xc.err != 0 && c->xc.err != BR_ERR_X509_OK;
}

/* Classify a failure after a BearSSL call returned an error. Certificate problems win,
 * because they are the root cause when they happen. */
static int classify_failure(pt_tls_conn *c)
{
    c->br_err = br_ssl_engine_last_error(&c->cc.eng);
    if (x509_failed(c)) {
        return map_x509(c->xc.err);
    }
    if (c->sys_err != 0 && pt_sock_is_timeout(c->sys_err)) {
        return PT_TLS_E_TIMEOUT;
    }
    if (c->br_err == BR_ERR_OK) {
        return PT_TLS_E_CLOSED;
    }
    if (c->sys_err != 0 || c->eof || c->br_err == BR_ERR_IO) {
        return PT_TLS_E_IO;
    }
    return PT_TLS_E_HANDSHAKE;
}

static int tls_handshake(pt_tls_conn *c)
{
    struct pt_tls_session_slot *slot;
    unsigned char before_id[sizeof c->cc.eng.session.session_id];
    unsigned char before_len = 0;
    br_ssl_session_parameters stored;

    c->iobuf = (unsigned char *)malloc(BR_SSL_BUFSIZE_BIDI);
    if (c->iobuf == NULL) {
        return PT_TLS_E_NOMEM;
    }
    br_ssl_client_init_full(&c->cc, &c->xc, pt_trust_anchors, pt_trust_anchor_count);
    /* Must come after init (which zeroes the context) and before reset (which keeps it). */
    br_ssl_engine_set_buffer(&c->cc.eng, c->iobuf, BR_SSL_BUFSIZE_BIDI, 1);
    if (br_ssl_engine_last_error(&c->cc.eng) != BR_ERR_OK) {
        return PT_TLS_E_HANDSHAKE;
    }

    slot = session_find(c->sessions, c->host, c->port);
    if (slot != NULL) {
        stored = slot->params;
        memcpy(before_id, stored.session_id, sizeof before_id);
        before_len = stored.session_id_len;
        br_ssl_engine_set_session_parameters(&c->cc.eng, &stored);
    }
    if (!br_ssl_client_reset(&c->cc, c->host, slot != NULL)) {
        return PT_TLS_E_HANDSHAKE;
    }
    br_sslio_init(&c->ioc, &c->cc.eng, low_read, c, low_write, c);

    /* Flushing with nothing queued drives the handshake until application data can flow. */
    c->sys_err = 0;
    if (br_sslio_flush(&c->ioc) < 0) {
        return classify_failure(c);
    }
    c->handshake_done = 1;

    if (slot != NULL && before_len > 0
        && c->cc.eng.session.session_id_len == before_len
        && memcmp(c->cc.eng.session.session_id, before_id, before_len) == 0) {
        c->resumed = 1;
    }
    {
        br_ssl_session_parameters now;
        br_ssl_engine_get_session_parameters(&c->cc.eng, &now);
        session_store(c->sessions, c->host, c->port, &now);
    }
    return PT_TLS_OK;
}

/* ------------------------------------------------------------------------- */
/* Public API                                                                */
/* ------------------------------------------------------------------------- */

pt_tls_conn *pt_tls_connect(const char *host, unsigned int port, int use_tls, int timeout_ms,
                            pt_tls_sessions *sessions, int *err)
{
    return pt_tls_connect_ex(host, port, use_tls, timeout_ms, sessions, err, NULL);
}

pt_tls_conn *pt_tls_connect_ex(const char *host, unsigned int port, int use_tls, int timeout_ms,
                               pt_tls_sessions *sessions, int *err, int *detail)
{
    struct addrinfo hints;
    struct addrinfo *res = NULL;
    struct addrinfo *ai;
    char portstr[16];
    pt_socket sock = PT_INVALID_SOCKET;
    pt_tls_conn *c;
    int code = PT_TLS_E_CONNECT;
    int rc;
    size_t i;
    size_t hlen;

    if (detail != NULL) {
        *detail = 0;
    }
    if (err != NULL) {
        *err = PT_TLS_OK;
    }
    if (host == NULL || host[0] == '\0' || port == 0 || port > 65535) {
        if (err != NULL) {
            *err = PT_TLS_E_PARAM;
        }
        return NULL;
    }
    hlen = strlen(host);
    if (hlen > PT_TLS_HOST_MAX) {
        if (err != NULL) {
            *err = PT_TLS_E_PARAM;
        }
        return NULL;
    }
    if (timeout_ms <= 0) {
        timeout_ms = PT_TLS_DEFAULT_TIMEOUT_MS;
    }
    if (pt_sock_init() != 0) {
        if (err != NULL) {
            *err = PT_TLS_E_IO;
        }
        return NULL;
    }

    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    snprintf(portstr, sizeof portstr, "%u", port);
    rc = getaddrinfo(host, portstr, &hints, &res);
    if (rc != 0 || res == NULL) {
        if (err != NULL) {
            *err = PT_TLS_E_RESOLVE;
        }
        return NULL;
    }

    for (ai = res; ai != NULL && sock == PT_INVALID_SOCKET; ai = ai->ai_next) {
        pt_socket s = pt_sock_create(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        int sys_err = 0;
        int state;   /* 1 connected, 0 timeout, -1 failed */

        if (s == PT_INVALID_SOCKET) {
            code = PT_TLS_E_IO;
            continue;
        }
        if (pt_sock_set_nonblocking(s, 1) != 0) {
            pt_sock_close(s);
            code = PT_TLS_E_IO;
            continue;
        }
        if (pt_sock_connect(s, ai->ai_addr, ai->ai_addrlen) == 0) {
            state = 1;
        } else if (pt_sock_is_in_progress(pt_sock_errno())) {
            state = pt_sock_connect_wait(s, timeout_ms, &sys_err);
        } else {
            sys_err = pt_sock_errno();
            state = -1;
        }
        if (state == 1) {
            sock = s;
        } else {
            code = (state == 0) ? PT_TLS_E_TIMEOUT : PT_TLS_E_CONNECT;
            pt_sock_close(s);
        }
    }
    freeaddrinfo(res);
    if (sock == PT_INVALID_SOCKET) {
        if (err != NULL) {
            *err = code;
        }
        return NULL;
    }
    if (pt_sock_set_nonblocking(sock, 0) != 0 || pt_sock_set_timeout_ms(sock, timeout_ms) != 0) {
        pt_sock_close(sock);
        if (err != NULL) {
            *err = PT_TLS_E_IO;
        }
        return NULL;
    }

    c = (pt_tls_conn *)calloc(1, sizeof *c);
    if (c == NULL) {
        pt_sock_close(sock);
        if (err != NULL) {
            *err = PT_TLS_E_NOMEM;
        }
        return NULL;
    }
    c->sock = sock;
    c->use_tls = use_tls ? 1 : 0;
    c->port = port;
    c->sessions = sessions;
    for (i = 0; i < hlen; i++) {
        c->host[i] = (char)tolower((unsigned char)host[i]);
    }
    c->host[hlen] = '\0';

    if (c->use_tls) {
        int hs = tls_handshake(c);
        if (hs != PT_TLS_OK) {
            c->err = hs;
            if (err != NULL) {
                *err = hs;
            }
            if (detail != NULL) {
                *detail = x509_failed(c) ? c->xc.err : c->br_err;
            }
            pt_tls_close(c);   /* handshake not done: just closes the socket */
            return NULL;
        }
    }
    return c;
}

int pt_tls_write_all(pt_tls_conn *c, const void *buf, size_t len)
{
    if (c == NULL || (buf == NULL && len > 0)) {
        return -1;
    }
    c->err = PT_TLS_OK;
    c->sys_err = 0;
    if (!c->use_tls) {
        const unsigned char *p = (const unsigned char *)buf;
        while (len > 0) {
            int w = pt_sock_send(c->sock, p, len);
            if (w <= 0) {
                c->sys_err = pt_sock_errno();
                c->err = pt_sock_is_timeout(c->sys_err) ? PT_TLS_E_TIMEOUT : PT_TLS_E_IO;
                return -1;
            }
            p += w;
            len -= (size_t)w;
        }
        return 0;
    }
    if (br_sslio_write_all(&c->ioc, buf, len) < 0) {
        c->err = classify_failure(c);
        return -1;
    }
    if (br_sslio_flush(&c->ioc) < 0) {
        c->err = classify_failure(c);
        return -1;
    }
    return 0;
}

int pt_tls_read(pt_tls_conn *c, void *buf, size_t len)
{
    int r;

    if (c == NULL || (buf == NULL && len > 0)) {
        return -1;
    }
    if (len == 0) {
        return 0;
    }
    c->err = PT_TLS_OK;
    c->sys_err = 0;

    if (!c->use_tls) {
        r = pt_sock_recv(c->sock, buf, len);
        if (r > 0) {
            return r;
        }
        if (r == 0) {
            c->eof = 1;
            return 0;
        }
        c->sys_err = pt_sock_errno();
        c->err = pt_sock_is_timeout(c->sys_err) ? PT_TLS_E_TIMEOUT : PT_TLS_E_IO;
        return -1;
    }

    r = br_sslio_read(&c->ioc, buf, len);
    if (r > 0) {
        return r;
    }
    c->br_err = br_ssl_engine_last_error(&c->cc.eng);
    if (c->br_err == BR_ERR_OK && (br_ssl_engine_current_state(&c->cc.eng) & BR_SSL_CLOSED)) {
        c->clean_eof = 1;
        return 0;
    }
    if (c->eof && c->sys_err == 0) {
        /* The TCP stream ended without close_notify. Callers decide whether that is OK. */
        return 0;
    }
    c->err = classify_failure(c);
    return -1;
}

int pt_tls_is_idle_ok(pt_tls_conn *c)
{
    if (c == NULL || c->sock == PT_INVALID_SOCKET || c->eof) {
        return 0;
    }
    if (c->use_tls && (br_ssl_engine_current_state(&c->cc.eng) & BR_SSL_CLOSED)) {
        return 0;
    }
    return pt_sock_poll_readable(c->sock, 0) == 0;
}

int pt_tls_clean_eof(const pt_tls_conn *c)
{
    return c != NULL && c->clean_eof;
}

int pt_tls_error(const pt_tls_conn *c)
{
    return c != NULL ? c->err : PT_TLS_E_PARAM;
}

int pt_tls_detail(const pt_tls_conn *c)
{
    return c != NULL ? c->br_err : 0;
}

int pt_tls_resumed(const pt_tls_conn *c)
{
    return c != NULL && c->resumed;
}

void pt_tls_close(pt_tls_conn *c)
{
    if (c == NULL) {
        return;
    }
    if (c->sock != PT_INVALID_SOCKET) {
        if (c->use_tls && c->handshake_done && !c->eof) {
            /* Best effort close_notify. Do not wait for the peer's answer. */
            int guard;
            br_ssl_engine_close(&c->cc.eng);
            for (guard = 0; guard < 16; guard++) {
                size_t n = 0;
                unsigned char *buf;
                int w;
                if (!(br_ssl_engine_current_state(&c->cc.eng) & BR_SSL_SENDREC)) {
                    break;
                }
                buf = br_ssl_engine_sendrec_buf(&c->cc.eng, &n);
                if (n == 0) {
                    break;
                }
                w = pt_sock_send(c->sock, buf, n);
                if (w <= 0) {
                    break;
                }
                br_ssl_engine_sendrec_ack(&c->cc.eng, (size_t)w);
            }
        }
        pt_sock_close(c->sock);
        c->sock = PT_INVALID_SOCKET;
    }
    free(c->iobuf);
    free(c);
}

const char *pt_tls_strerror(int err)
{
    switch (err) {
    case PT_TLS_OK:
        return "no error";
    case PT_TLS_E_PARAM:
        return "invalid argument";
    case PT_TLS_E_NOMEM:
        return "out of memory";
    case PT_TLS_E_RESOLVE:
        return "cannot resolve the server name (no network, or DNS failure)";
    case PT_TLS_E_CONNECT:
        return "cannot connect to the server";
    case PT_TLS_E_TIMEOUT:
        return "the connection timed out";
    case PT_TLS_E_IO:
        return "network error (the connection was lost)";
    case PT_TLS_E_CLOCK:
        return "the server certificate is not valid at this date; the device clock is probably wrong";
    case PT_TLS_E_UNTRUSTED:
        return "the server certificate is not issued by a trusted authority";
    case PT_TLS_E_NAME:
        return "the server certificate does not match this host name";
    case PT_TLS_E_CERT:
        return "the server certificate could not be verified";
    case PT_TLS_E_HANDSHAKE:
        return "TLS handshake failed (the server needs TLS 1.2 with a supported cipher)";
    case PT_TLS_E_CLOSED:
        return "the connection was closed by the server";
    default:
        return "unknown TLS error";
    }
}
