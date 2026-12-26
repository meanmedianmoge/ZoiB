/* A package-local client of the ZBASE stock SD backend. */
#include "backend.h"
#include "zpackage.h"

const struct zoib_SDFS_v1 *zsd_backend ZOIB_IMPORTS;

zoib_result zsd_fs_ready(void)
{
    return zsd_backend->ready(&zsd_backend);
}

zoib_result zsd_fs_list(unsigned first, zsd_fs_entry *entries, unsigned capacity)
{
    return zsd_backend->list(&zsd_backend, first, entries, capacity);
}

zoib_result zsd_fs_open(const char *name, zsd_fs_mode mode)
{
    return zsd_backend->open(&zsd_backend, name, mode);
}

zoib_result zsd_fs_read(unsigned offset, void *dst, unsigned length)
{
    return zsd_backend->read(&zsd_backend, offset, dst, length);
}

zoib_result zsd_fs_write(const void *src, unsigned length)
{
    return zsd_backend->write(&zsd_backend, src, length);
}

zoib_result zsd_fs_close(void)
{
    return zsd_backend->close(&zsd_backend);
}

zoib_result zsd_fs_poll(unsigned *value, int *done)
{
    return zsd_backend->poll(&zsd_backend, value, done);
}
