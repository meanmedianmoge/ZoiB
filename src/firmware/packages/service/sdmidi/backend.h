#ifndef ZSD_BACKEND_H
#define ZSD_BACKEND_H

#include "fs.h"

typedef const void *zsd_owner;

/* One stock SD backend shared by all ZoiB foreground clients. The owner
 * is a unique, stable package-local address. A list holds it until its
 * terminal poll, as does REMOVE. Other opens hold it through close. */
struct zoib_SDFS_v1 {
    zoib_result (*ready)(zsd_owner);
    zoib_result (*list)(zsd_owner, unsigned, zsd_fs_entry *, unsigned);
    zoib_result (*open)(zsd_owner, const char *, zsd_fs_mode);
    zoib_result (*read)(zsd_owner, unsigned, void *, unsigned);
    zoib_result (*write)(zsd_owner, const void *, unsigned);
    zoib_result (*close)(zsd_owner);
    zoib_result (*poll)(zsd_owner, unsigned *, int *);
};

zoib_result zsd_ready(zsd_owner owner);
/* Foreground picker only. Try the stock mount once if media is present
 * and the shared backend and controller are idle. */
zoib_result zsd_prepare(zsd_owner owner);
zoib_result zsd_list(zsd_owner owner, unsigned first, zsd_fs_entry *entries, unsigned capacity);
zoib_result zsd_open(zsd_owner owner, const char *name, zsd_fs_mode mode);
zoib_result zsd_read(zsd_owner owner, unsigned offset, void *dst, unsigned length);
zoib_result zsd_write(zsd_owner owner, const void *src, unsigned length);
zoib_result zsd_close(zsd_owner owner);
zoib_result zsd_poll(zsd_owner owner, unsigned *value, int *done);

#endif
