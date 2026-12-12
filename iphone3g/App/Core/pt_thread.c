/*
 * pt_thread.c -- see pt_thread.h. The only platform split for threads is here.
 */
#include "pt_thread.h"

#include <stdlib.h>

#define PT_THREAD_STACK (256u * 1024u)

/* The start record: copied out and freed by the new thread, so a thread never reads the caller's stack. */
typedef struct pt_start {
    void (*fn)(void *arg);
    void *arg;
} pt_start;

#ifdef _WIN32

#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  ifndef _WIN32_WINNT
#    define _WIN32_WINNT 0x0601
#  endif
#  include <windows.h>

struct pt_mutex {
    CRITICAL_SECTION cs;
};

static DWORD WINAPI pt_win_entry(LPVOID p)
{
    pt_start s = *(pt_start *)p;

    free(p);
    s.fn(s.arg);
    return 0;
}

int pt_thread_start(void (*fn)(void *arg), void *arg)
{
    pt_start *s;
    HANDLE h;

    if (fn == NULL) {
        return -1;
    }
    s = (pt_start *)malloc(sizeof *s);
    if (s == NULL) {
        return -1;
    }
    s->fn = fn;
    s->arg = arg;
    h = CreateThread(NULL, PT_THREAD_STACK, pt_win_entry, s, 0, NULL);
    if (h == NULL) {
        free(s);
        return -1;
    }
    CloseHandle(h);
    return 0;
}

pt_mutex *pt_mutex_new(void)
{
    pt_mutex *m = (pt_mutex *)malloc(sizeof *m);

    if (m != NULL) {
        InitializeCriticalSection(&m->cs);
    }
    return m;
}

void pt_mutex_free(pt_mutex *m)
{
    if (m != NULL) {
        DeleteCriticalSection(&m->cs);
        free(m);
    }
}

void pt_mutex_lock(pt_mutex *m)
{
    EnterCriticalSection(&m->cs);
}

void pt_mutex_unlock(pt_mutex *m)
{
    LeaveCriticalSection(&m->cs);
}

void pt_sleep_ms(unsigned int ms)
{
    Sleep(ms);
}

#else  /* POSIX: iOS, Darwin, Linux */

#  include <pthread.h>
#  include <sys/select.h>
#  include <sys/time.h>

struct pt_mutex {
    pthread_mutex_t mu;
};

static void *pt_posix_entry(void *p)
{
    pt_start s = *(pt_start *)p;

    free(p);
    s.fn(s.arg);
    return NULL;
}

int pt_thread_start(void (*fn)(void *arg), void *arg)
{
    pthread_attr_t attr;
    pthread_t tid;
    pt_start *s;
    int rc;

    if (fn == NULL) {
        return -1;
    }
    s = (pt_start *)malloc(sizeof *s);
    if (s == NULL) {
        return -1;
    }
    s->fn = fn;
    s->arg = arg;
    if (pthread_attr_init(&attr) != 0) {
        free(s);
        return -1;
    }
    pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
    pthread_attr_setstacksize(&attr, PT_THREAD_STACK);
    rc = pthread_create(&tid, &attr, pt_posix_entry, s);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        free(s);
        return -1;
    }
    return 0;
}

pt_mutex *pt_mutex_new(void)
{
    pt_mutex *m = (pt_mutex *)malloc(sizeof *m);

    if (m != NULL && pthread_mutex_init(&m->mu, NULL) != 0) {
        free(m);
        m = NULL;
    }
    return m;
}

void pt_mutex_free(pt_mutex *m)
{
    if (m != NULL) {
        pthread_mutex_destroy(&m->mu);
        free(m);
    }
}

void pt_mutex_lock(pt_mutex *m)
{
    pthread_mutex_lock(&m->mu);
}

void pt_mutex_unlock(pt_mutex *m)
{
    pthread_mutex_unlock(&m->mu);
}

void pt_sleep_ms(unsigned int ms)
{
    struct timeval tv;

    tv.tv_sec = (long)(ms / 1000u);
    tv.tv_usec = (long)((ms % 1000u) * 1000u);
    select(0, NULL, NULL, NULL, &tv);
}

#endif
