/*
 * pt_thread.h -- threads and mutexes for the media proxy: pthreads on iOS (and any POSIX
 * system), Win32 threads for the host tests. Portable C99; the platform split is only in
 * pt_thread.c.
 */
#ifndef PT_THREAD_H
#define PT_THREAD_H

/* Starts fn(arg) on a new detached thread (256 KB stack). 0 on success, -1 on failure. */
int pt_thread_start(void (*fn)(void *arg), void *arg);

typedef struct pt_mutex pt_mutex;

pt_mutex *pt_mutex_new(void);             /* NULL on failure */
void pt_mutex_free(pt_mutex *m);          /* NULL is ignored */
void pt_mutex_lock(pt_mutex *m);
void pt_mutex_unlock(pt_mutex *m);

/* Sleeps for about ms milliseconds. */
void pt_sleep_ms(unsigned int ms);

#endif /* PT_THREAD_H */
