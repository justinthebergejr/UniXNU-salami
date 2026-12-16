/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/time.h>
#include <time.h>

struct AndroidTimeval {
    int64_t seconds;
    int64_t microseconds;
};

int *corefp_android___errno(void)
{
    return &errno;
}

int corefp_android_gettimeofday(struct AndroidTimeval *out, void *timezone)
{
    if (!out || timezone) {
        errno = EINVAL;
        return -1;
    }
    struct timeval now;
    if (gettimeofday(&now, NULL) != 0) return -1;
    out->seconds = now.tv_sec;
    out->microseconds = now.tv_usec;
    return 0;
}

int corefp_android_clock_gettime(int android_id, struct timespec *out)
{
    /* Android and Darwin assign different numbers to these clocks. */
    clockid_t clock;
    switch (android_id) {
    case 0: clock = CLOCK_REALTIME; break;
    case 1: clock = CLOCK_MONOTONIC; break;
    case 2: clock = CLOCK_PROCESS_CPUTIME_ID; break;
    case 3: clock = CLOCK_THREAD_CPUTIME_ID; break;
    case 4: clock = CLOCK_MONOTONIC_RAW; break;
    default: errno = EINVAL; return -1;
    }
    return clock_gettime(clock, out);
}

int corefp_android___system_property_get(const char *name, char *value)
{
    if (!name || !value) {
        errno = EINVAL;
        return -1;
    }
    /* An absent Android property has an empty value and length zero. */
    value[0] = '\0';
    return 0;
}

uintptr_t corefp_android_pthread_self(void)
{
    return (uintptr_t)pthread_self();
}

int corefp_android_pthread_once(_Atomic uint32_t *state, void (*initialize)(void))
{
    /* Bionic's once flag is four bytes. Darwin's pthread_once_t cannot be used here. */
    uint32_t expected = 0;
    if (atomic_compare_exchange_strong(state, &expected, 1)) {
        initialize();
        atomic_store(state, 2);
        return 0;
    }
    if (expected > 2) return EINVAL;
    while (atomic_load(state) == 1) sched_yield();
    return 0;
}

/* Fail closed on imports whose Android layouts or side effects need explicit support. */
static int unsupported(const char *symbol)
{
    fprintf(stderr, "CoreFP Android ABI unavailable: %s\n", symbol);
    return ENOTSUP;
}

#define SYSCALL_UNSUPPORTED(symbol) \
    intptr_t corefp_android_##symbol(void) { errno = unsupported(#symbol); return -1; }
#define PTHREAD_UNSUPPORTED(symbol) \
    int corefp_android_##symbol(void) { return unsupported(#symbol); }

SYSCALL_UNSUPPORTED(__cxa_atexit)
SYSCALL_UNSUPPORTED(socket)
SYSCALL_UNSUPPORTED(ioctl)
SYSCALL_UNSUPPORTED(umask)
SYSCALL_UNSUPPORTED(open)
SYSCALL_UNSUPPORTED(flock)
SYSCALL_UNSUPPORTED(write)
SYSCALL_UNSUPPORTED(fstat)
SYSCALL_UNSUPPORTED(close)
SYSCALL_UNSUPPORTED(lstat)
SYSCALL_UNSUPPORTED(unlink)
SYSCALL_UNSUPPORTED(read)

PTHREAD_UNSUPPORTED(pthread_create)
PTHREAD_UNSUPPORTED(pthread_rwlock_init)
PTHREAD_UNSUPPORTED(pthread_rwlock_destroy)
PTHREAD_UNSUPPORTED(pthread_rwlock_rdlock)
PTHREAD_UNSUPPORTED(pthread_rwlock_wrlock)
PTHREAD_UNSUPPORTED(pthread_rwlock_unlock)

void corefp_android___cxa_finalize(void)
{
    unsupported("__cxa_finalize");
}

void *corefp_android_dlopen(void)
{
    errno = unsupported("dlopen");
    return NULL;
}

void *corefp_android_dlsym(void)
{
    errno = unsupported("dlsym");
    return NULL;
}
