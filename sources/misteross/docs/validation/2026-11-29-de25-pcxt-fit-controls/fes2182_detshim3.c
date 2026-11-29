/* fes2182_detshim: #2182 experiment only. LD_PRELOAD shim that makes the
 * clock and random sources Quartus reads deterministic:
 *  - clock_gettime/gettimeofday/time return a virtual clock that starts at a
 *    fixed epoch and advances by a fixed step per call (see v3 below);
 *  - getrandom/getentropy fill zeros;
 *  - open/openat/fopen of /dev/urandom or /dev/random open /dev/zero.
 * v3: the call counter is per thread, so each OS thread sees the same clock
 * sequence whatever the interleaving between threads. Limits: an operation
 * moved to another worker sees a different value (only a constant clock would
 * pin that); direct clock_gettime and glibc start-up getrandom system calls
 * bypass this interposer. The record narrows the clock; it doesn't exclude it. */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>
#include <sys/random.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <sys/times.h>
#include <sys/resource.h>
#include <unistd.h>
#include <stdlib.h>

static __thread unsigned long long ticks; /* per thread: each thread sees its own sequence */
#define EPOCH_NS (1795910400ULL * 1000000000ULL) /* 2026-11-29T00:00:00Z */
#define STEP_NS 50000ULL                           /* 50 us per call */

static unsigned long long vnow(void) { return EPOCH_NS + (ticks++) * STEP_NS; }

int clock_gettime(clockid_t id, struct timespec *ts) {
    (void)id;
    unsigned long long n = vnow();
    ts->tv_sec = n / 1000000000ULL; ts->tv_nsec = n % 1000000000ULL;
    return 0;
}
int __clock_gettime(clockid_t id, struct timespec *ts) { return clock_gettime(id, ts); }
int gettimeofday(struct timeval *tv, void *tz) {
    (void)tz;
    { unsigned long long n = vnow(); tv->tv_sec = n / 1000000000ULL; tv->tv_usec = (n % 1000000000ULL) / 1000; }
    return 0;
}
time_t time(time_t *t) { time_t s = (time_t)(vnow() / 1000000000ULL); if (t) *t = s; return s; }

ssize_t getrandom(void *buf, size_t len, unsigned int flags) { (void)flags; memset(buf, 0, len); return (ssize_t)len; }
int getentropy(void *buf, size_t len) { memset(buf, 0, len); return 0; }

#define FROZEN_STAT "/data/projects/fes-2182/shim/frozen-stat"
static const char *redirect(const char *p) {
    if (!p) return p;
    if (!strcmp(p, "/dev/urandom") || !strcmp(p, "/dev/random")) return "/dev/zero";
    /* v2: freeze the process's own CPU-time and memory figures. */
    if (!strcmp(p, "/proc/self/stat") || !strcmp(p, "/proc/thread-self/stat")) return FROZEN_STAT;
    if (!strncmp(p, "/proc/", 6)) {
        char own[64]; snprintf(own, sizeof own, "/proc/%d/stat", (int)getpid());
        if (!strcmp(p, own)) return FROZEN_STAT;
    }
    return p;
}
typedef int (*open_fn)(const char *, int, ...);
typedef int (*openat_fn)(int, const char *, int, ...);
typedef FILE *(*fopen_fn)(const char *, const char *);
#define REAL(name, type) static type real_##name; if (!real_##name) real_##name = (type)dlsym(RTLD_NEXT, #name)
int open(const char *p, int f, ...) {
    REAL(open, open_fn);
    va_list a; va_start(a, f); int m = (f & O_CREAT) ? va_arg(a, int) : 0; va_end(a);
    return real_open(redirect(p), f, m);
}
int open64(const char *p, int f, ...) {
    REAL(open64, open_fn);
    va_list a; va_start(a, f); int m = (f & O_CREAT) ? va_arg(a, int) : 0; va_end(a);
    return real_open64(redirect(p), f, m);
}
int openat(int d, const char *p, int f, ...) {
    REAL(openat, openat_fn);
    va_list a; va_start(a, f); int m = (f & O_CREAT) ? va_arg(a, int) : 0; va_end(a);
    return real_openat(d, redirect(p), f, m);
}
int openat64(int d, const char *p, int f, ...) {
    REAL(openat64, openat_fn);
    va_list a; va_start(a, f); int m = (f & O_CREAT) ? va_arg(a, int) : 0; va_end(a);
    return real_openat64(d, redirect(p), f, m);
}
FILE *fopen(const char *p, const char *m) { REAL(fopen, fopen_fn); return real_fopen(redirect(p), m); }
FILE *fopen64(const char *p, const char *m) { REAL(fopen64, fopen_fn); return real_fopen64(redirect(p), m); }

/* v2: CPU-time clocks follow the same virtual counter. */
clock_t times(struct tms *b) {
    clock_t t = (clock_t)(vnow() / 10000000ULL);
    if (b) { b->tms_utime = b->tms_stime = b->tms_cutime = b->tms_cstime = 0; }
    return t;
}
clock_t clock(void) { return 0; }
int getrusage(int who, struct rusage *u) { (void)who; memset(u, 0, sizeof *u); return 0; }
