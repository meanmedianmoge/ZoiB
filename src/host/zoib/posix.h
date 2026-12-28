#ifndef ZOIB_CLI_POSIX_H
#define ZOIB_CLI_POSIX_H

#include "zoib_result.h"
#include <stdint.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

zoib_result posix_ready(int fd, short events, uint64_t start, unsigned timeout,
                        short *revents);

typedef struct stat local_stat;

static inline int platform_init(void)
{
    return signal(SIGPIPE, SIG_IGN) != SIG_ERR;
}

static inline int open_input(const char *path)
{
    return open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
}

static inline int input_stat(int fd, local_stat *st)
{
    return fstat(fd, st);
}

static inline FILE *open_output(const char *path, int exclusive)
{
    return fopen(path, exclusive ? "wbx" : "wb");
}

static inline const char *local_name(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

#endif
