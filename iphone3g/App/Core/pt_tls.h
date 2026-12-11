/*
 * pt_tls.h -- blocking TLS 1.2 client connection (BearSSL) or plain TCP, one API.
 *
 * Trust: only the roots in pt_trust_anchors.c (generated from tools/roots/). Time: the
 * device clock (time()). Hosts must be DNS names (IP-literal certificates are not matched).
 *
 * Threading: a pt_tls_conn is used by one thread at a time. pt_tls_sessions is not
 * synchronised; keep one per client object, on one thread.
 */
#ifndef PT_TLS_H
#define PT_TLS_H

#include <stddef.h>
#include <stdint.h>

typedef struct pt_tls_conn pt_tls_conn;
typedef struct pt_tls_sessions pt_tls_sessions;

enum pt_tls_err {
    PT_TLS_OK = 0,
    PT_TLS_E_PARAM,        /* bad arguments */
    PT_TLS_E_NOMEM,        /* allocation failed */
    PT_TLS_E_RESOLVE,      /* name lookup failed */
    PT_TLS_E_CONNECT,      /* TCP connect refused or unreachable on every address */
    PT_TLS_E_TIMEOUT,      /* connect, handshake, read or write timed out */
    PT_TLS_E_IO,           /* socket error, or the peer dropped the TCP connection */
    PT_TLS_E_CLOCK,        /* certificate date check failed: the device clock is probably wrong */
    PT_TLS_E_UNTRUSTED,    /* certificate chain does not end in one of our trust anchors */
    PT_TLS_E_NAME,         /* certificate does not name this host */
    PT_TLS_E_CERT,         /* other certificate problem (bad signature, unsupported key, ...) */
    PT_TLS_E_HANDSHAKE,    /* protocol problem: no common version/cipher, alert from peer, ... */
    PT_TLS_E_CLOSED        /* the TLS session was already closed by the peer */
};

/*
 * Open a connection. host: DNS name (ASCII, at most 254 bytes); port: 1..65535.
 * use_tls: non-zero for TLS 1.2 (HTTPS), zero for plain TCP (HTTP).
 * timeout_ms: applied to the connect, to the handshake and to every later read/write
 *             (SO_RCVTIMEO/SO_SNDTIMEO); <= 0 means 20000.
 * sessions: optional resumption table (pt_tls_sessions_new); NULL disables resumption.
 * Returns NULL on failure and stores a PT_TLS_E_* code in *err (*err may be NULL).
 */
pt_tls_conn *pt_tls_connect(const char *host, unsigned int port, int use_tls, int timeout_ms,
                            pt_tls_sessions *sessions, int *err);

/* Same as pt_tls_connect. On a handshake failure, *detail (if non-NULL) receives the
 * certificate error (BR_ERR_X509_*) if there was one, else the BearSSL engine error
 * (BR_ERR_*). For logs only; 0 when not applicable. */
pt_tls_conn *pt_tls_connect_ex(const char *host, unsigned int port, int use_tls, int timeout_ms,
                               pt_tls_sessions *sessions, int *err, int *detail);

/* Write every byte. Returns 0 on success; -1 on failure (see pt_tls_error). */
int pt_tls_write_all(pt_tls_conn *c, const void *buf, size_t len);

/*
 * Read at most len bytes. Returns > 0 (bytes read); 0 when the peer closed the
 * connection (pt_tls_clean_eof tells a TLS close_notify from a bare TCP FIN); -1 on
 * error (see pt_tls_error).
 */
int pt_tls_read(pt_tls_conn *c, void *buf, size_t len);

/* 1 if the connection looks reusable: no EOF seen, the session is open, and nothing is
 * waiting on the socket. Never blocks. */
int pt_tls_is_idle_ok(pt_tls_conn *c);

/* 1 if the last end-of-stream was a TLS close_notify, 0 otherwise. */
int pt_tls_clean_eof(const pt_tls_conn *c);

/* PT_TLS_* error recorded by the last failing call on this connection. */
int pt_tls_error(const pt_tls_conn *c);

/* BearSSL engine error (BR_ERR_* / BR_ERR_X509_*) for diagnostics; 0 if none. */
int pt_tls_detail(const pt_tls_conn *c);

/* 1 if the handshake resumed a session from the sessions table. */
int pt_tls_resumed(const pt_tls_conn *c);

/* Send close_notify (TLS only, without waiting for the peer), close the socket, free. */
void pt_tls_close(pt_tls_conn *c);

/* Resumption table: remembers the session of the last handshake per host:port. */
pt_tls_sessions *pt_tls_sessions_new(void);
void pt_tls_sessions_free(pt_tls_sessions *s);

/* Human-readable text for a PT_TLS_* code. Never NULL. */
const char *pt_tls_strerror(int err);

#endif /* PT_TLS_H */
