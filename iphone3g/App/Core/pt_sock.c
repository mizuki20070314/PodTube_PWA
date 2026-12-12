/*
 * pt_sock.c -- socket platform shim (Winsock on Windows, BSD sockets elsewhere).
 */
#include "pt_sock.h"

#include <string.h>

#ifdef _WIN32
#  include <windows.h>
#else
#  include <errno.h>
#  include <fcntl.h>
#  include <netinet/tcp.h>
#  include <sys/time.h>
#  include <unistd.h>
#endif

/* Upper bound for one send()/recv() call (keeps the int casts honest). */
#define PT_SOCK_MAX_IO (1u << 30)

int pt_sock_init(void)
{
#ifdef _WIN32
    /* Not thread-safe; the Windows build is only used for host tests. */
    static int done = 0;
    static int rc = 0;
    if (!done) {
        WSADATA wsa;
        rc = (WSAStartup(MAKEWORD(2, 2), &wsa) == 0) ? 0 : -1;
        done = 1;
    }
    return rc;
#else
    return 0;
#endif
}

void pt_sock_close(pt_socket s)
{
    if (s == PT_INVALID_SOCKET) {
        return;
    }
#ifdef _WIN32
    closesocket(s);
#else
    close(s);
#endif
}

int pt_sock_errno(void)
{
#ifdef _WIN32
    return WSAGetLastError();
#else
    return errno;
#endif
}

int pt_sock_is_timeout(int err)
{
#ifdef _WIN32
    return err == WSAEWOULDBLOCK || err == WSAETIMEDOUT;
#else
    return err == EAGAIN || err == EWOULDBLOCK || err == ETIMEDOUT;
#endif
}

int pt_sock_is_in_progress(int err)
{
#ifdef _WIN32
    return err == WSAEWOULDBLOCK || err == WSAEINPROGRESS;
#else
    return err == EINPROGRESS || err == EINTR;
#endif
}

pt_socket pt_sock_create(int family, int socktype, int protocol)
{
    pt_socket s;
    int one = 1;

    s = socket(family, socktype, protocol);
    if (s == PT_INVALID_SOCKET) {
        return PT_INVALID_SOCKET;
    }
    if (socktype == SOCK_STREAM) {
        /* Requests and responses are small; do not wait for Nagle's algorithm. */
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof one);
    }
#ifdef SO_NOSIGPIPE
    /* Darwin/iOS: a write to a reset connection must not kill the process with SIGPIPE. */
    setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, (const char *)&one, sizeof one);
#endif
    return s;
}

int pt_sock_set_nonblocking(pt_socket s, int on)
{
#ifdef _WIN32
    u_long mode = on ? 1UL : 0UL;
    return ioctlsocket(s, FIONBIO, &mode) == 0 ? 0 : -1;
#else
    int flags = fcntl(s, F_GETFL, 0);
    if (flags < 0) {
        return -1;
    }
    flags = on ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK);
    return fcntl(s, F_SETFL, flags) == 0 ? 0 : -1;
#endif
}

int pt_sock_set_timeout_ms(pt_socket s, int ms)
{
    int ok;

    if (ms < 0) {
        ms = 0;
    }
#ifdef _WIN32
    {
        DWORD v = (DWORD)ms;
        ok = setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char *)&v, sizeof v) == 0
          && setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char *)&v, sizeof v) == 0;
    }
#else
    {
        struct timeval tv;
        tv.tv_sec = ms / 1000;
        tv.tv_usec = (ms % 1000) * 1000;
        ok = setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) == 0
          && setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv) == 0;
    }
#endif
    return ok ? 0 : -1;
}

int pt_sock_connect(pt_socket s, const struct sockaddr *addr, size_t addrlen)
{
#ifdef _WIN32
    return connect(s, addr, (int)addrlen) == 0 ? 0 : -1;
#else
    return connect(s, addr, (socklen_t)addrlen) == 0 ? 0 : -1;
#endif
}

int pt_sock_connect_wait(pt_socket s, int timeout_ms, int *sys_err)
{
    fd_set wfds;
    fd_set efds;
    struct timeval tv;
    int r;
    int so_err = 0;

    if (timeout_ms < 0) {
        timeout_ms = 0;
    }
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    FD_ZERO(&wfds);
    FD_ZERO(&efds);
    FD_SET(s, &wfds);
    FD_SET(s, &efds);
#ifdef _WIN32
    /* Winsock reports a failed non-blocking connect in the exception set. */
    r = select(0, NULL, &wfds, &efds, &tv);
#else
    r = select(s + 1, NULL, &wfds, &efds, &tv);
#endif
    if (r == 0) {
        return 0;
    }
    if (r < 0) {
        *sys_err = pt_sock_errno();
        return -1;
    }
    {
#ifdef _WIN32
        int len = (int)sizeof so_err;
        if (getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&so_err, &len) != 0) {
            *sys_err = pt_sock_errno();
            return -1;
        }
#else
        socklen_t len = (socklen_t)sizeof so_err;
        if (getsockopt(s, SOL_SOCKET, SO_ERROR, &so_err, &len) != 0) {
            *sys_err = pt_sock_errno();
            return -1;
        }
#endif
    }
    if (so_err == 0 && FD_ISSET(s, &efds)) {
#ifdef _WIN32
        so_err = WSAECONNREFUSED;
#else
        so_err = ECONNREFUSED;
#endif
    }
    if (so_err != 0) {
        *sys_err = so_err;
        return -1;
    }
    return 1;
}

int pt_sock_poll_readable(pt_socket s, int timeout_ms)
{
    fd_set rfds;
    struct timeval tv;
    int r;

    if (timeout_ms < 0) {
        timeout_ms = 0;
    }
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    FD_ZERO(&rfds);
    FD_SET(s, &rfds);
#ifdef _WIN32
    r = select(0, &rfds, NULL, NULL, &tv);
#else
    r = select(s + 1, &rfds, NULL, NULL, &tv);
#endif
    if (r < 0) {
        return -1;
    }
    return r > 0 ? 1 : 0;
}

int pt_sock_send(pt_socket s, const void *buf, size_t len)
{
    int n;

    if (len > PT_SOCK_MAX_IO) {
        len = PT_SOCK_MAX_IO;
    }
    for (;;) {
#ifdef _WIN32
        n = send(s, (const char *)buf, (int)len, 0);
#elif defined(MSG_NOSIGNAL)
        n = (int)send(s, buf, len, MSG_NOSIGNAL);
#else
        n = (int)send(s, buf, len, 0);
#endif
        if (n >= 0) {
            return n;
        }
#ifndef _WIN32
        if (errno == EINTR) {
            continue;
        }
#endif
        return -1;
    }
}

int pt_sock_recv(pt_socket s, void *buf, size_t len)
{
    int n;

    if (len > PT_SOCK_MAX_IO) {
        len = PT_SOCK_MAX_IO;
    }
    for (;;) {
#ifdef _WIN32
        n = recv(s, (char *)buf, (int)len, 0);
#else
        n = (int)recv(s, buf, len, 0);
#endif
        if (n >= 0) {
            return n;
        }
#ifndef _WIN32
        if (errno == EINTR) {
            continue;
        }
#endif
        return -1;
    }
}

static void pt_sock_nosigpipe(pt_socket s)
{
    int one = 1;

    (void)s;
    (void)one;
#ifdef SO_NOSIGPIPE
    setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, (const char *)&one, sizeof one);
#endif
}

pt_socket pt_sock_listen_loopback(unsigned short *port)
{
    struct sockaddr_in sa;
    pt_socket s;
    int one = 1;
#ifdef _WIN32
    int alen;
#else
    socklen_t alen;
#endif

    if (port == NULL || pt_sock_init() != 0) {
        return PT_INVALID_SOCKET;
    }
    s = pt_sock_create(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == PT_INVALID_SOCKET) {
        return PT_INVALID_SOCKET;
    }
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof one);
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    sa.sin_port = htons(*port);
    if (bind(s, (struct sockaddr *)&sa, sizeof sa) != 0 || listen(s, 8) != 0) {
        pt_sock_close(s);
        return PT_INVALID_SOCKET;
    }
    alen = (int)sizeof sa;
    if (getsockname(s, (struct sockaddr *)&sa, &alen) != 0) {
        pt_sock_close(s);
        return PT_INVALID_SOCKET;
    }
    *port = (unsigned short)ntohs(sa.sin_port);
    return s;
}

pt_socket pt_sock_accept(pt_socket listener)
{
    pt_socket s;
    int one = 1;

    if (listener == PT_INVALID_SOCKET) {
        return PT_INVALID_SOCKET;
    }
    s = accept(listener, NULL, NULL);
    if (s == PT_INVALID_SOCKET) {
        return PT_INVALID_SOCKET;
    }
    setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char *)&one, sizeof one);
    pt_sock_nosigpipe(s);
    return s;
}

uint32_t pt_now_ms(void)
{
#ifdef _WIN32
    return (uint32_t)GetTickCount();
#else
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (uint32_t)tv.tv_sec * 1000u + (uint32_t)tv.tv_usec / 1000u;
#endif
}
