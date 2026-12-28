/* Shared POSIX timers and timed patch input. */
#define _POSIX_C_SOURCE 200809L
#include "posix.h"
#include "stream.h"
#include "input.h"
#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <time.h>

zoib_result monotonic_ms(void *ctx, uint64_t *out)
{
    (void)ctx;
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0) {
        return ZOIB_EIO;
    }
    if (t.tv_nsec < 0 || t.tv_nsec >= 1000000000) {
        errno = EOVERFLOW;
        return ZOIB_EIO;
    }
    uint64_t fraction = t.tv_nsec / 1000000;
    if ((uintmax_t)t.tv_sec > (UINT64_MAX - fraction) / 1000) {
        errno = EOVERFLOW;
        return ZOIB_EIO;
    }
    *out = (uint64_t)t.tv_sec * 1000 + fraction;
    return ZOIB_OK;
}

zoib_result delay_ms(void *ctx, unsigned ms)
{
    (void)ctx;
    struct timespec t = { ms / 1000, (ms % 1000) * 1000000 }, remaining;
    while (nanosleep(&t, &remaining) != 0) {
        if (errno != EINTR) {
            return ZOIB_EIO;
        }
        t = remaining;
    }
    return ZOIB_OK;
}

zoib_result posix_ready(int fd, short events, uint64_t start, unsigned timeout,
                        short *revents)
{
    struct pollfd p = { .fd = fd, .events = events };
    for (;;) {
        uint64_t now;
        zoib_result rv = now_ms(&now);
        if (rv != ZOIB_OK) {
            return rv;
        }
        uint64_t elapsed = now - start;
        if (elapsed >= timeout) {
            return ZOIB_ETIMEDOUT;
        }
        unsigned left = timeout - (unsigned)elapsed;
        /* A capped poll or an interrupt does not reset the deadline. */
        int rc = poll(&p, 1, left > INT_MAX ? INT_MAX : (int)left);
        if (rc > 0) {
            if (p.revents & POLLNVAL) {
                errno = EBADF;
                return ZOIB_EIO;
            }
            *revents = p.revents;
            return ZOIB_OK;
        }
        if (rc < 0 && errno != EINTR) {
            return ZOIB_EIO;
        }
        if (rc == 0 && left <= INT_MAX) {
            return ZOIB_ETIMEDOUT;
        }
    }
}

zoib_result input_read(char *buf, unsigned timeout, unsigned *out)
{
    if (!buf || !out) {
        return ZOIB_EINVAL;
    }
    uint64_t start;
    zoib_result rv = now_ms(&start);
    if (rv != ZOIB_OK) {
        return rv;
    }
    for (;;) {
        short events;
        rv = posix_ready(STDIN_FILENO, POLLIN, start, timeout, &events);
        if (rv != ZOIB_OK) {
            return rv;
        }
        ssize_t n = read(STDIN_FILENO, buf, INPUT_SIZE);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return ZOIB_EIO;
        }
        *out = (unsigned)n;
        return ZOIB_OK;
    }
}
