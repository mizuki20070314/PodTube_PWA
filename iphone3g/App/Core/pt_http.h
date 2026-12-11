/*
 * pt_http.h -- HTTP/1.1 client on top of pt_tls (HTTPS via BearSSL, or plain HTTP).
 *
 * Features: GET/POST/any method with headers and a body; Content-Length, chunked and
 * close-delimited bodies; Content-Encoding: gzip (needs zlib, PT_HAVE_ZLIB); keep-alive
 * connection pool (idle timeout 15 s, up to 4 connections) with TLS session resumption;
 * redirects (only when max_redirects > 0, at most 3); buffered responses (max 4 MB by
 * default) or streaming via callbacks for large media.
 *
 * Threading: a pt_http_client is not thread-safe. Use one client per thread.
 */
#ifndef PT_HTTP_H
#define PT_HTTP_H

#include <stddef.h>
#include <stdint.h>

typedef struct pt_http_client pt_http_client;

enum pt_http_err {
    PT_HTTP_OK = 0,
    PT_HTTP_E_PARAM,        /* NULL or invalid argument, bad method, bad header text */
    PT_HTTP_E_URL,          /* not an http:// or https:// URL, or cannot be parsed */
    PT_HTTP_E_NOMEM,
    PT_HTTP_E_RESOLVE,      /* DNS lookup failed */
    PT_HTTP_E_CONNECT,      /* TCP connect refused or unreachable */
    PT_HTTP_E_TIMEOUT,      /* a socket operation timed out */
    PT_HTTP_E_IO,           /* connection error (reset, dropped) */
    PT_HTTP_E_TRUNCATED,    /* connection ended before the body was complete */
    PT_HTTP_E_CLOCK,        /* TLS: certificate date rejected; the device clock is probably wrong */
    PT_HTTP_E_UNTRUSTED,    /* TLS: certificate not issued by one of our trust anchors */
    PT_HTTP_E_NAME,         /* TLS: certificate does not match the host name */
    PT_HTTP_E_CERT,         /* TLS: other certificate problem */
    PT_HTTP_E_TLS,          /* TLS: handshake or protocol failure */
    PT_HTTP_E_PROTO,        /* malformed HTTP response */
    PT_HTTP_E_TOO_LARGE,    /* body (after decoding) or header block exceeds the limit */
    PT_HTTP_E_UNSUPPORTED,  /* transfer/content coding we cannot decode, or gzip without zlib */
    PT_HTTP_E_REDIRECTS,    /* more redirects than max_redirects */
    PT_HTTP_E_ABORTED       /* a streaming callback returned non-zero */
};

typedef struct pt_http_header {
    const char *name;       /* NUL-terminated; for responses, owned by the response */
    const char *value;
} pt_http_header;

/* Response head. Valid during on_headers, and until pt_http_response_free(). */
typedef struct pt_http_head {
    int status;                    /* 200, 404, ...; 0 if the status line was missing */
    int64_t content_length;        /* -1 if absent or chunked */
    int chunked;                   /* body was chunked on the wire */
    int gzip;                      /* body was gzip-encoded on the wire (it is decoded for you) */
    const char *content_type;      /* NULL if absent */
    const char *location;          /* NULL if absent */
    const pt_http_header *headers; /* all response headers, in order */
    size_t nheaders;
    const char *final_url;         /* the URL that produced this response (after redirects) */
} pt_http_head;

typedef struct pt_http_request {
    const char *method;             /* NULL means "GET" */
    const char *url;                /* "http://host[:port]/path" or "https://..." */
    const pt_http_header *headers;  /* extra request headers, may be NULL */
    size_t nheaders;                /* Host, Content-Length, Transfer-Encoding, Connection
                                       are set by the client and rejected here */
    const void *body;               /* request body, may be NULL */
    size_t body_len;
    int timeout_ms;                 /* per socket operation; <= 0 means 20000 */
    int max_redirects;              /* 0 = return 3xx responses as they are (default);
                                       1..3 = follow up to that many redirects */
    size_t max_body;                /* buffered mode limit on the decoded body; 0 = 4 MB */
    /* Streaming mode: set on_data to stream the body; it is then not buffered. */
    int (*on_headers)(void *ctx, const pt_http_head *head);       /* optional; != 0 aborts */
    int (*on_data)(void *ctx, const unsigned char *data, size_t len); /* != 0 aborts */
    void *ctx;
} pt_http_request;

typedef struct pt_http_response {
    pt_http_head head;      /* filled in both modes */
    unsigned char *body;    /* buffered mode: decoded body, NUL-terminated past body_len;
                               NULL when empty or streaming */
    size_t body_len;
    void *storage;          /* internal, owned by the response */
} pt_http_response;

typedef struct pt_http_stats {
    unsigned int requests;     /* requests written (each redirect hop counts) */
    unsigned int connects;     /* TCP connections opened */
    unsigned int handshakes;   /* TLS handshakes completed */
    unsigned int resumed;      /* of those, handshakes that resumed a session */
    unsigned int reused;       /* requests sent on a kept-alive connection */
} pt_http_stats;

pt_http_client *pt_http_client_new(void);
void pt_http_client_free(pt_http_client *c);

/* Close all kept-alive connections (for example on a memory warning or network change). */
void pt_http_close_idle(pt_http_client *c);

void pt_http_get_stats(const pt_http_client *c, pt_http_stats *out);

/*
 * Perform one request. On success returns PT_HTTP_OK and fills *resp; the caller must
 * call pt_http_response_free(resp) (also after an error, for a partially filled struct).
 * A non-2xx status is still PT_HTTP_OK: check resp->head.status.
 */
int pt_http_send(pt_http_client *c, const pt_http_request *req, pt_http_response *resp);

void pt_http_response_free(pt_http_response *resp);

/* Human-readable text for a PT_HTTP_* code. Never NULL. */
const char *pt_http_strerror(int err);

#endif /* PT_HTTP_H */
