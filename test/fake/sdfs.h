/* In-memory SDFS v1 for the real SDMIDI client. Directory entries share
 * one file's worth of storage. Each transfer test uses a single data file. */
#ifndef TEST_FAKE_SDFS_H
#define TEST_FAKE_SDFS_H
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include "backend.h"

enum { FAKE_SDFS_ENTRIES = 16, FAKE_SDFS_BYTES = 32768 };
static struct {
    zsd_fs_entry dir[FAKE_SDFS_ENTRIES];
    unsigned count;
    zsd_owner owner;
    int busy, pending, lists, polls, files;
    zoib_result start_rc, poll_rc;
    unsigned value;
    zsd_fs_entry *file;
    zsd_fs_mode mode;
    uint8_t data[FAKE_SDFS_BYTES];
} fake_sdfs;

static zsd_fs_entry *fake_sdfs_add(const char *name)
{
    assert(fake_sdfs.count < FAKE_SDFS_ENTRIES && strlen(name) < ZSD_FS_NAME_SIZE);
    zsd_fs_entry *e = &fake_sdfs.dir[fake_sdfs.count++];
    strcpy(e->name, name);
    return e;
}

static zsd_fs_entry *fake_sdfs_find(const char *name)
{
    for (unsigned i = 0; i < fake_sdfs.count; ++i)
        if (!strcmp(fake_sdfs.dir[i].name, name)) return &fake_sdfs.dir[i];
    return NULL;
}

static zoib_result fake_sdfs_start(zsd_owner owner, unsigned value)
{
    assert(owner);
    if (fake_sdfs.busy || (fake_sdfs.owner && owner != fake_sdfs.owner)) return ZOIB_EBUSY;
    if (fake_sdfs.start_rc != ZOIB_OK) return fake_sdfs.start_rc;
    fake_sdfs.owner = owner;
    fake_sdfs.busy = 1;
    fake_sdfs.value = value;
    return ZOIB_OK;
}

static zoib_result fake_sdfs_poll(zsd_owner owner, unsigned *value, int *done)
{
    ++fake_sdfs.polls;
    if (!fake_sdfs.busy || owner != fake_sdfs.owner) return ZOIB_ESTALE;
    if (fake_sdfs.pending > 0) {
        --fake_sdfs.pending;
        *done = 0;
        return ZOIB_OK;
    }
    fake_sdfs.busy = 0;
    if (!fake_sdfs.file) fake_sdfs.owner = NULL;
    if (fake_sdfs.poll_rc != ZOIB_OK) return fake_sdfs.poll_rc;
    *value = fake_sdfs.value;
    *done = 1;
    return ZOIB_OK;
}

static zoib_result fake_sdfs_list(zsd_owner owner, unsigned first, zsd_fs_entry *entries,
                                  unsigned capacity)
{
    ++fake_sdfs.lists;
    unsigned n = first < fake_sdfs.count ? fake_sdfs.count - first : 0;
    if (n > capacity) n = capacity;
    zoib_result rc = fake_sdfs_start(owner, n);
    if (rc == ZOIB_OK && n) memcpy(entries, fake_sdfs.dir + first, n * sizeof *entries);
    return rc;
}

static zoib_result fake_sdfs_open(zsd_owner owner, const char *name, zsd_fs_mode mode)
{
    ++fake_sdfs.files;
    zsd_fs_entry *e = fake_sdfs_find(name);
    if ((mode == ZSD_FS_READ || mode == ZSD_FS_REMOVE) && !e) return ZOIB_ENOENT;
    if (mode == ZSD_FS_CREATE && e) return ZOIB_EEXIST;
    zoib_result rc = fake_sdfs_start(owner, mode == ZSD_FS_READ ? e->size : 0);
    if (rc != ZOIB_OK) return rc;
    if (mode == ZSD_FS_REMOVE) {
        *e = fake_sdfs.dir[--fake_sdfs.count];
        return ZOIB_OK;
    }
    if (!e) e = fake_sdfs_add(name);
    if (mode != ZSD_FS_READ) e->size = 0;
    fake_sdfs.file = e;
    fake_sdfs.mode = mode;
    return ZOIB_OK;
}

static zoib_result fake_sdfs_read(zsd_owner owner, unsigned offset, void *dst, unsigned length)
{
    ++fake_sdfs.files;
    if (!fake_sdfs.file || offset > fake_sdfs.file->size) return ZOIB_EINVAL;
    if (length > fake_sdfs.file->size - offset) length = fake_sdfs.file->size - offset;
    assert(fake_sdfs.file->size <= FAKE_SDFS_BYTES);
    zoib_result rc = fake_sdfs_start(owner, length);
    if (rc == ZOIB_OK) memcpy(dst, fake_sdfs.data + offset, length);
    return rc;
}

static zoib_result fake_sdfs_write(zsd_owner owner, const void *src, unsigned length)
{
    ++fake_sdfs.files;
    if (!fake_sdfs.file || fake_sdfs.mode == ZSD_FS_READ) return ZOIB_EINVAL;
    if (length > FAKE_SDFS_BYTES - fake_sdfs.file->size) return ZOIB_ELIMIT;
    zoib_result rc = fake_sdfs_start(owner, length);
    if (rc == ZOIB_OK) {
        memcpy(fake_sdfs.data + fake_sdfs.file->size, src, length);
        fake_sdfs.file->size += length;
    }
    return rc;
}

static zoib_result fake_sdfs_close(zsd_owner owner)
{
    ++fake_sdfs.files;
    if (!fake_sdfs.file) return ZOIB_EINVAL;
    zoib_result rc = fake_sdfs_start(owner, 0);
    if (rc == ZOIB_OK) fake_sdfs.file = NULL;
    return rc;
}

static const struct zoib_SDFS_v1 fake_sdfs_api = {
    .list = fake_sdfs_list, .open = fake_sdfs_open, .read = fake_sdfs_read,
    .write = fake_sdfs_write, .close = fake_sdfs_close, .poll = fake_sdfs_poll,
};
#endif
