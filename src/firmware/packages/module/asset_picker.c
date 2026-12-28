/* Shared by NAM and IR Room. Each package owns its scan and option snapshot. */
#include "zasset.h"
#include "zoia.h"
#include "fs.h"
#include "zsched.h"
#include "zstem.h"

/* The stock open path scans up to 128 sectors of 16 directory slots. */
enum { MAX_FILES = 128*16, MAX_LISTED = 128 };
static struct {
    asset_done done;
    uint8_t opts[ZOIA_NOPTS];
    zsd_fs_entry *files;
    int count, cursor, cancelled;
    enum { NO_SCAN, QUEUED, PENDING } scan;
} picker;

int asset_browsing(void) { return picker.done != 0 || picker.scan != NO_SCAN; }
int asset_filename(const uint8_t *key, char *out)
{
    return zstem_decode(key, asset_format.default_name, asset_format.suffix, out);
}

static int encode(const char *name, uint8_t *key)
{
    return zstem_encode(name, asset_format.default_name, asset_format.suffix, key);
}

int asset_special(zinst_t *inst, int index) { return inst && index == 0; }

const char *asset_label(int instance, int index, int value)
{
    (void)index; (void)value;
    /* Only the stock editor passes the instance address in its 32-bit slot. */
    const zinst_t *inst = fw_edit_state.inst;
    static char name[ZSD_FS_NAME_SIZE];
    if (!inst || (unsigned)instance != (unsigned)(uintptr_t)inst) return "browse";
    return asset_filename(inst->opt+1, name) ? name : "invalid";
}

static void resume(int unused)
{
    (void)unused;
    asset_done done = picker.done;
    if (picker.files) fw_free(picker.files);
    picker.files = 0;
    picker.done = 0;
    picker.count = 0;
    if (done) done(picker.opts);
}

/* A patch change replaces the editor. Revert like the stock leave handler,
 * but never redraw the old editor when the outstanding list drains. */
static void leave(void)
{
    if (!picker.done) return;
    picker.done = 0;
    if (picker.scan != NO_SCAN) picker.cancelled = 1;
    else resume(0);
    fw_edit_leave();
}

static void notice(const char *text)
{
    picker.count = 0;
    fw_ui_notice(resume, text);
    fw_ui_handlers[3] = leave; /* Stock notices clear the sixth screen handler. */
}

static const char *label(int row)
{
    return picker.files && (unsigned)row < (unsigned)picker.count ? picker.files[row].name : "";
}

static void turn(int delta)
{
    if (!picker.count) return;
    int row = picker.cursor + (int8_t)delta;
    picker.cursor = row < 0 ? 0 : row >= picker.count ? picker.count-1 : row;
    fw_list_cursor_p(picker.cursor);
}

static void push(int arg)
{
    if (arg == 1 || !picker.count) return;
    uint8_t key[ZSTEM_BYTES];
    if (encode(label(picker.cursor), key)) {
        memcpy(picker.opts+1, key, sizeof key);
        asset_selected();
        resume(0);
    }
}

static void button(unsigned key, int down)
{
    if (key != 42 || !down) return;
    /* Don't free the directory buffer until the accepted operation drains. */
    if (picker.scan != NO_SCAN) picker.cancelled = 1;
    else resume(0);
}

static int compare(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a - *b;
}

/* Compact in place. The visible order must not depend on FAT slot reuse. */
static void show(unsigned n)
{
    char current[ZSD_FS_NAME_SIZE];
    if (!asset_filename(picker.opts+1, current)) current[0] = 0;
    for (unsigned i = 0; i < n; ++i) {
        uint8_t key[ZSTEM_BYTES];
        if (!encode(picker.files[i].name, key)) continue;
        if (picker.count == MAX_LISTED) {
            notice(asset_format.limit_notice);
            return;
        }
        zsd_fs_entry entry = picker.files[i];
        asset_filename(key, entry.name);
        int row = picker.count++;
        while (row && compare(entry.name, picker.files[row-1].name) < 0) {
            picker.files[row] = picker.files[row-1];
            --row;
        }
        picker.files[row] = entry;
    }
    if (!picker.count) {
        notice(asset_format.empty_notice);
        return;
    }
    for (int i = 0; i < picker.count; ++i)
        if (!compare(current, label(i))) picker.cursor = i;
    fw_list_draw_p(picker.count, label, asset_format.title, picker.cursor);
}

static void scan(struct zsched_work *item)
{
    unsigned n = 0;
    int done = 0;
    zoib_result r;
    if (picker.scan == QUEUED) {
        if (picker.cancelled) {
            picker.scan = NO_SCAN;
            resume(0);
            return;
        }
        r = zsd_fs_list(0, picker.files, MAX_FILES+1);
        if (r == ZOIB_OK) picker.scan = PENDING;
    } else {
        r = zsd_fs_poll(&n, &done);
    }
    if (r == ZOIB_OK && !done) {
        if (asset_sched->arm_at(item, 0) == ZOIB_OK) return;
        /* An accepted transfer still borrows files. Never free it. */
        picker.files = 0;
        picker.scan = NO_SCAN;
        if (picker.done) notice("SD stopped. Reboot.");
        return;
    }
    picker.scan = NO_SCAN;
    if (picker.cancelled) resume(0);
    else if (r != ZOIB_OK) notice("SD read failed.\nBACK: return");
    else if (n > MAX_FILES) notice("Too many files in /ZOIB.\nBACK: return");
    else show(n);
}

void asset_pick(zinst_t *inst, int index, asset_done done)
{
    static struct zsched_work item = { .run = scan };
    if (asset_browsing() || !asset_special(inst, index) || !done) return;
    picker.done = done;
    picker.cursor = picker.count = picker.cancelled = 0;
    memcpy(picker.opts, inst->opt, sizeof picker.opts);
    /* Stock latches the first row count. Draw only once the scan finishes. */
    fw_screen_set(turn, push, button, 0, 0, leave);
    if (!asset_can_pick()) {
        notice("SD busy.\nBACK: return");
        return;
    }
    picker.files = fw_alloc(ZALLOC_SDRAM, (MAX_FILES+1)*sizeof *picker.files);
    if (!picker.files || asset_sched->arm_at(&item, 0) != ZOIB_OK) {
        notice("Cannot start SD list.\nBACK: return");
        return;
    }
    picker.scan = QUEUED;
}
