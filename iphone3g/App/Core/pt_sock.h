/*
 * pt_sock.h -- socket platform shim.
 *
 * This is the only App/Core file that has #ifdef _WIN32 for sockets. Winsock is used on
 * Windows (host tests on the development PC); BSD sockets everywhere else (iOS, Darwin).
 * Everything above this layer (pt_tls, pt_http) uses only the functions declared here.
 *
 * Portable C99. Assumes nothing about the width of long or size_t.
 */
#ifndef PT_SOCK_H
#define PT_SOCK_H

#include <stddef.h>
#include <stdint.h>

#ifdef _WIN32
#  ifndef _WIN32_WINNT
#    define _WIN32_WINNT 0x0601
#  endif
#  include <winsock2.h>
#  include <ws2tcpip.h>
   typedef SOCKET pt_socket;
#  define PT_INVALID_SOCKET INVALID_SOCKET
#else
#  include <sys/types.h>
#  include <sys/socket.h>
#  include <netinet/in.h>
#  include <netdb.h>
   typedef int pt_socket;
#  define PT_INVALID_SOCKET (-1)
#endif

/* One-time process setup (WSAStartup on Windows, nothing elsewhere). 0 on success. */
int pt_sock_init(void);

/* Close a socket. Safe to call with PT_INVALID_SOCKET. */
void pt_sock_close(pt_socket s);

/* Last socket error (errno on BSD, WSAGetLastError() on Windows). */
int pt_sock_errno(void);

/* Error classification. */
int pt_sock_is_timeout(int err);      /* EAGAIN/EWOULDBLOCK/ETIMEDOUT, WSAEWOULDBLOCK/WSAETIMEDOUT */
int pt_sock_is_in_progress(int err);  /* EINPROGRESS/EINTR/WSAEWOULDBLOCK after a non-blocking connect */

/*
 * New TCP socket with our defaults: TCP_NODELAY, and no SIGPIPE on write where the
 * platform supports it (SO_NOSIGPIPE on Darwin; MSG_NOSIGNAL is used by pt_sock_send
 * elsewhere). Returns PT_INVALID_SOCKET on failure.
 */
pt_socket pt_sock_create(int family, int socktype, int protocol);

/* Blocking mode switch. Returns 0 on success, -1 on failure. */
int pt_sock_set_nonblocking(pt_socket s, int on);

/* SO_RCVTIMEO and SO_SNDTIMEO in milliseconds (0 = no timeout). Returns 0 on success. */
int pt_sock_set_timeout_ms(pt_socket s, int ms);

/* connect(). Returns 0 on success or -1 (use pt_sock_errno()). */
int pt_sock_connect(pt_socket s, const struct sockaddr *addr, size_t addrlen);

/*
 * After a non-blocking connect() returned "in progress", wait up to timeout_ms.
 * Returns 1 when connected, 0 on timeout, -1 on failure (*sys_err holds the reason).
 */
int pt_sock_connect_wait(pt_socket s, int timeout_ms, int *sys_err);

/* Poll for readability. Returns 1 if readable (data or EOF), 0 if not within timeout_ms,
 * -1 on error. timeout_ms = 0 is a pure check. */
int pt_sock_poll_readable(pt_socket s, int timeout_ms);

/* send()/recv() with EINTR retried. send: bytes sent (>0) or -1. recv: bytes (>0),
 * 0 on orderly shutdown by the peer, or -1 on error (use pt_sock_errno()). */
int pt_sock_send(pt_socket s, const void *buf, size_t len);
int pt_sock_recv(pt_socket s, void *buf, size_t len);

/* A TCP listener bound to 127.0.0.1. *port is the port to bind (0 = any); on return it holds
 * the port that was bound. Returns PT_INVALID_SOCKET on failure. */
pt_socket pt_sock_listen_loopback(unsigned short *port);

/* accept() on a listener. The accepted socket gets TCP_NODELAY and, on Darwin, SO_NOSIGPIPE
 * (a write to a closed peer must not raise SIGPIPE). Returns PT_INVALID_SOCKET on failure. */
pt_socket pt_sock_accept(pt_socket listener);

/* Milliseconds since an arbitrary point, for idle timers. Wraps after ~49 days; compare
 * with unsigned subtraction only. */
uint32_t pt_now_ms(void);

#endif /* PT_SOCK_H */
