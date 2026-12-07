/* The two OS services the core needs: a plain mutex for the input ring, and a monotonic
 * nanosecond clock for animation time. Everything else in the core is C11 and portable.
 *
 * This is deliberately header-only and inline: it is not a platform abstraction layer, just
 * the smallest shim that keeps the core free of pthread.h on Windows. The POSIX branch is the
 * historical code, unchanged, so behaviour and timing are identical on Android, macOS and
 * Linux. */
#ifndef VELUM_PLATFORM_H
#define VELUM_PLATFORM_H

#include <stdint.h>

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

/* SRWLOCK is the leanest Win32 mutex: statically zero-initialized by the caller's memset,
 * exclusive only, and it needs no destroy. That matches the single lock every use here takes. */
typedef SRWLOCK velum_mutex_t;

static inline void velum_mutex_init(velum_mutex_t *m) { InitializeSRWLock(m); }
static inline void velum_mutex_destroy(velum_mutex_t *m) { (void)m; }
static inline void velum_mutex_lock(velum_mutex_t *m) { AcquireSRWLockExclusive(m); }
static inline void velum_mutex_unlock(velum_mutex_t *m) { ReleaseSRWLockExclusive(m); }

/* QueryPerformanceCounter is the monotonic clock on Windows. The split keeps the multiply
 * from overflowing after long uptimes: only the sub-second remainder is scaled. */
static inline int64_t velum_platform_now_ns(void) {
    LARGE_INTEGER freq, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&now);
    int64_t s = (int64_t)(now.QuadPart / freq.QuadPart);
    int64_t rem = (int64_t)(now.QuadPart % freq.QuadPart);
    return s * 1000000000ll + (rem * 1000000000ll) / freq.QuadPart;
}

#else

#include <pthread.h>
#include <time.h>

typedef pthread_mutex_t velum_mutex_t;

static inline void velum_mutex_init(velum_mutex_t *m) { pthread_mutex_init(m, NULL); }
static inline void velum_mutex_destroy(velum_mutex_t *m) { pthread_mutex_destroy(m); }
static inline void velum_mutex_lock(velum_mutex_t *m) { pthread_mutex_lock(m); }
static inline void velum_mutex_unlock(velum_mutex_t *m) { pthread_mutex_unlock(m); }

static inline int64_t velum_platform_now_ns(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000000ll + ts.tv_nsec;
}

#endif

#endif /* VELUM_PLATFORM_H */