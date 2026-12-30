/* Real ZBase filesystem state machine, simulated stock callbacks and FAT32 card. */
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "test.h"
#include "zoia.h"
#include "zoia_sd.h"
#include "stock/sd_busy.h"

static unsigned fw_ipend = 0x8000, fw_portf, fw_sd_present = 1, fw_sd_state = 4;
static unsigned fw_fs_ready = 1, fw_sd_cache_lba, fat[128];
static struct fw_volume volume = {
    .sector_bytes = 512, .cluster_sectors = 1, .fat_sectors = 1, .cluster_count = 64, .fat = fat
};
static struct fw_volume *fw_sd_volume = &volume;
static unsigned char disk[8][512], cache[512];
static const unsigned char *fw_sd_cache = cache;
static struct fw_dir dir = { .cluster = 2 };
static struct fw_file file;
static int truncations, flushes, fail_flush, change_slot, fail_truncate;

#define fw_root_dir() (&dir)
#define fw_release_dir(d) ((void)(d))
#define fw_release_file(f) ((void)(f))
#define fw_next_cluster(c) fat[c]
#define fw_cluster_lba(c) (c)
#define fw_free free
#define fw_alloc(k,n) malloc(n)
#define fw_fs_short(name) 1
#define fw_sampler_sd_stop() abort()
#define fw_sampler_sd_start(x) abort()
#define fw_fs_mount() abort()
#define fw_fs_unmount() abort()
#define fw_sd_init(a,b) abort()
#define fw_fs_create(...) (abort(), 1)
#define fw_fs_list(d,cb) ((void)(cb), abort(), 1)
#define fw_fs_write(...) (abort(), 1)
#define fw_fs_read(...) (abort(), 1)
#define fw_sd_ready() (!(fail_flush && flushes))

static int fw_fs_resolve(struct fw_dir *root, const char *name, fw_dir_cb cb)
{
    assert(root == &dir && !strcmp(name, "ZOIB"));
    cb(&dir, 0);
    return 0;
}

static int fw_fs_open(struct fw_dir *d, const char *name, fw_file_cb cb)
{
    assert(d == &dir && !strcmp(name, file.slot || file.lba == 4 ? "a.zir" : "A.ZIR"));
    cb(&file, 0);
    return 0;
}

static int fw_fs_truncate(struct fw_file *f, fw_status_cb cb)
{
    ++truncations;
    if (!fail_truncate) {
        unsigned char *e = disk[f->lba] + 32 * f->slot;
        memset(e + 20, 0, 2);
        memset(e + 26, 0, 6);
        if (change_slot) e[0] = 'B';
        f->cluster = f->size = 0;
    }
    cb(fail_truncate);
    return 0;
}

static void fw_cache_read(unsigned lba, void (*cb)(void))
{
    assert(lba < 8 && !fw_fs_dirty);
    memcpy(cache, disk[lba], 512);
    fw_sd_cache_lba = lba;
    cb();
}

static void fw_cache_flush(void (*cb)(void))
{
    assert(fw_fs_dirty);
    ++flushes;
    if (!fail_flush) memcpy(disk[fw_sd_cache_lba], cache, 512);
    fw_fs_dirty = 0;
    cb();
}

#include "../src/firmware/packages/service/sdmidi/fs.c"

static void reset_card(unsigned size)
{
    memset(&s, 0, sizeof s);
    memset(disk, 0, sizeof disk);
    stock_sd_busy_reset();
    truncations = flushes = fail_flush = change_slot = fail_truncate = 0;
    file = (struct fw_file){ .lba = 2, .cluster = size ? 5 : 0, .size = size };
    fat[2] = fat[5] = FAT_EOC;
    memcpy(disk[2], "A       ZIR", 11);
    disk[2][11] = 0x20;
    disk[2][26] = file.cluster;
    disk[2][28] = size;
}

static zoib_result run_remove(void)
{
    zoib_result r = zsd_open(&file, "a.zir", ZSD_FS_REMOVE);
    int done = 0;
    for (int i = 0; i < 32 && r == ZOIB_OK && !done; ++i) {
        assert(zsd_ready(&dir) == ZOIB_EBUSY);
        r = zsd_poll(&file, NULL, &done);
    }
    assert(r != ZOIB_OK || (done && !s.owner && !s.file));
    return r;
}

TEST regular_files(void)
{
    for (int empty = 0; empty <= 1; ++empty) {
        reset_card(empty ? 0 : 42);
        memcpy(disk[2] + 32, "B       ZIR", 11);
        ASSERT_RC(ZOIB_OK, run_remove());
        ASSERT_EQ(1 - empty, truncations);
        ASSERT_EQ(1, flushes);
        ASSERT_EQ(0xe5, disk[2][0]);
        ASSERT_EQ('B', disk[2][32]);
        ASSERT_RC(ZOIB_ENOENT, run_remove());
    }
    PASS();
}

TEST reject_unsafe_entries(void)
{
    reset_card(42);
    disk[2][11] = 0x21;
    ASSERT_RC(ZOIB_EINVAL, run_remove());
    disk[2][11] = 0x10;
    ASSERT_RC(ZOIB_EINVAL, run_remove());
    disk[2][11] = 0x20;
    memcpy(disk[2] + 32, disk[2], 32);
    ASSERT_RC(ZOIB_EINVAL, run_remove());
    disk[2][32] = 0;
    fat[5] = 5;
    ASSERT_RC(ZOIB_EIO, run_remove());
    file.size++;
    ASSERT_RC(ZOIB_EQUARANTINED, run_remove());
    ASSERT_EQ(0, truncations + flushes);
    PASS();
}

TEST interrupted_remove(void)
{
    for (int i = 0; i < 3; ++i) {
        reset_card(42);
        fail_truncate = i == 0;
        change_slot = i == 1;
        fail_flush = i == 2;
        ASSERT_RC(ZOIB_EQUARANTINED, run_remove());
        ASSERT_RC(ZOIB_EQUARANTINED, zsd_ready(&dir));
        ASSERT_EQ(fail_flush, flushes);
        ASSERT_EQ(change_slot ? 'B' : 'A', disk[2][0]);
    }
    PASS();
}

TEST case_only_long_name(void)
{
    for (int split = 0; split <= 1; ++split) {
        reset_card(42);
        file.lba = split ? 4 : 2;
        file.slot = split ? 0 : 1;
        unsigned char *entry = disk[file.lba] + 32 * file.slot;
        memcpy(entry, disk[2], 32);
        if (split) {
            fat[2] = 4;
            fat[4] = FAT_EOC;
            for (unsigned i = 0; i < 15; ++i) disk[2][32*i] = 0xe5;
        }
        unsigned char *prefix = disk[2] + (split ? 480 : 0);
        memset(prefix, 0xff, 32);
        prefix[0] = 0x41;
        prefix[11] = 15;
        prefix[12] = prefix[26] = prefix[27] = 0;
        for (int i = 0; i < 5; ++i) {
            prefix[1 + 2*i] = "a.zir"[i];
            prefix[2 + 2*i] = 0;
        }
        prefix[14] = prefix[15] = 0;
        prefix[13] = 0;
        ASSERT_RC(ZOIB_EINVAL, run_remove());
        ASSERT_EQ(0, truncations + flushes);
        for (int i = 0; i < 11; ++i)
            prefix[13] = (prefix[13] >> 1 | prefix[13] << 7) + entry[i];
        ASSERT_RC(ZOIB_OK, run_remove());
        ASSERT_EQ(1 + split, flushes);
        ASSERT_EQ(0xe5, prefix[0]);
        ASSERT_EQ(0xe5, entry[0]);
    }
    PASS();
}

GREATEST_MAIN_DEFS();
int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_TEST(regular_files);
    RUN_TEST(reject_unsafe_entries);
    RUN_TEST(interrupted_remove);
    RUN_TEST(case_only_long_name);
    GREATEST_MAIN_END();
}
