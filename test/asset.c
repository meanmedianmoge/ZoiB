/* Exercise the actual picker and reader with a delayed stock directory list.
 * The two formats live in separate packages on the pedal. */
#include <assert.h>
#include "test.h"
#include "zoia.h"
#include "zasset.h"

static zedit_t fw_edit_state;
static void (*fw_ui_handlers[4])(void);
static void fw_edit_leave(void);
static void fw_screen_set(void *, void *, void *, void *, void *, void *);
static void fw_ui_notice(void (*dismiss)(int), const char *);
static void fw_list_draw_p(int, const char *(*)(int), const char *, int);
static void fw_list_cursor_p(int);

static const struct asset_format nam = { ASSET_FILES("NAM", "MODEL", ".ZNA", "models") };
static const struct asset_format ir = { ASSET_FILES("IR", "ROOM", ".ZIR", "IRs") };
static const struct asset_format *active;
#define asset_format (*active)
#include "../src/firmware/packages/module/asset_picker.c"
#include "../src/firmware/packages/module/sd_asset.c"
#undef asset_format

static zinst_t inst;
static int status;
static struct zsched_work *queued;
static zsd_fs_entry *borrowed;
static unsigned count;
static int fail_alloc, fail_arm, wait_poll, allocations, lists, completed, left;
static zoib_result list_rc, poll_rc;
static const char *message, *title;
static const char *(*row)(int);
static int rows, cursor;
static void (*dismiss)(int), (*rotate)(int), (*press)(int), (*key)(unsigned, int);

static void fw_screen_set(void *t, void *p, void *b, void *shift, void *leds, void *exit_fn)
{
    assert(!shift && !leds && exit_fn);
    rotate = t;
    press = p;
    key = b;
    fw_ui_handlers[3] = exit_fn;
}

static void fw_edit_leave(void)
{
    ++left;
    fw_edit_state.inst = NULL;
}

static void fw_ui_notice(void (*cb)(int), const char *text)
{
    dismiss = cb;
    message = text;
    fw_ui_handlers[3] = NULL;
}

static void fw_list_draw_p(int n, const char *(*name)(int), const char *heading, int at)
{
    rows = n;
    row = name;
    title = heading;
    cursor = at;
}

static void fw_list_cursor_p(int at) { cursor = at; }

void *fw_alloc(int kind, unsigned size)
{
    assert(kind == ZALLOC_SDRAM);
    if (fail_alloc) return NULL;
    ++allocations;
    return calloc(1, size);
}

void fw_free(void *ptr)
{
    assert(ptr && ptr != borrowed && allocations);
    --allocations;
    free(ptr);
}

static zoib_result arm(struct zsched_work *item, uint64_t deadline)
{
    if (fail_arm) return ZOIB_EGUARD;
    if (item != &work) {
        assert(!deadline && !queued);
        queued = item;
    }
    return ZOIB_OK;
}

static uint64_t now(void) { return 1; }
static const struct zoib_SCHED_v1 sched = { .arm_at = arm, .now = now };

static void tick(void)
{
    struct zsched_work *item = queued;
    assert(item);
    queued = NULL;
    item->run(item);
}

zoib_result zsd_fs_list(unsigned first, zsd_fs_entry *files, unsigned capacity)
{
    assert(!first && capacity == MAX_FILES+1 && !borrowed);
    ++lists;
    if (list_rc == ZOIB_OK) borrowed = files;
    return list_rc;
}

static void add(const char *name)
{
    assert(borrowed && count <= MAX_FILES && strlen(name) < ZSD_FS_NAME_SIZE);
    strcpy(borrowed[count++].name, name);
}

zoib_result zsd_fs_poll(unsigned *n, int *done)
{
    assert(borrowed);
    if (wait_poll) {
        *done = 0;
        return ZOIB_OK;
    }
    borrowed = NULL;
    if (poll_rc != ZOIB_OK) return poll_rc;
    *n = count;
    *done = 1;
    return ZOIB_OK;
}

zoib_result zsd_fs_open(const char *name, zsd_fs_mode mode)
{
    (void)name; (void)mode;
    abort();
}
zoib_result zsd_fs_read(unsigned offset, void *ptr, unsigned length)
{
    (void)offset; (void)ptr; (void)length;
    abort();
}
zoib_result zsd_fs_close(void) { abort(); }

static void returned(const uint8_t *opts)
{
    assert(!asset_browsing() && !borrowed);
    ++completed;
    memcpy(inst.opt, opts, sizeof inst.opt);
}

static void setup(void *ctx)
{
    (void)ctx;
    active = &nam;
    asset_sched = &sched;
    inst = (zinst_t){.opt = {77, 0, 0, 0, 0, 0, 0, 14}};
    fw_edit_state.inst = &inst;
    fail_alloc = fail_arm = wait_poll = lists = completed = left = rows = 0;
    status = READY;
    memset(&job, 0, sizeof job);
    assert(asset_attach(&inst, &status) == ZOIB_OK);
    job.valid = 1;
    count = 0;
    message = title = NULL;
    list_rc = poll_rc = ZOIB_OK;
}

static void teardown(void *ctx)
{
    (void)ctx;
    assert(!asset_browsing() && !allocations && !borrowed && !queued);
}

static void start(void) { asset_pick(&inst, 0, returned); }
static const char *edited(void) { return asset_label((int)(uintptr_t)&inst, 0, 0); }

TEST sorted_models_and_saved_key(void)
{
    ASSERT(asset_special(&inst, 0) && !asset_special(&inst, 1));
    ASSERT_STR_EQ("browse", asset_label(0, 0, 0));
    ASSERT_STR_EQ("MODEL.ZNA", edited());
    start();
    start();
    tick();
    add("Z.ZNA"); add("ROOM.ZIR"); add("model.zna"); add("a.zna"); add("bad~.ZNA");
    tick();
    ASSERT_EQ(1, lists);
    ASSERT_STR_EQ("NAM", title);
    ASSERT_EQ(3, rows);
    ASSERT_EQ(1, cursor);
    ASSERT_STR_EQ("A.ZNA", row(0));
    ASSERT_STR_EQ("Z.ZNA", row(2));
    ASSERT_STR_EQ("", row(3));
    rotate(127);
    ASSERT_EQ(2, cursor);
    rotate(0x80);
    ASSERT_EQ(0, cursor);
    press(1);
    ASSERT_EQ(0, completed);
    press(0);
    const uint8_t expected[] = {77, 1, 0, 0, 0, 0, 0, 14};
    ASSERT_MEM_EQ(expected, inst.opt, sizeof expected);
    ASSERT_EQ(1, completed);
    advance(&work);
    ASSERT_EQ(OPEN, job.phase);
    ASSERT_STR_EQ("A.ZNA", job.name);
    PASS();
}

TEST room_preselection_and_default(void)
{
    active = &ir;
    inst.opt[7] = 9;
    ASSERT_STR_EQ("ROOM.ZIR", edited());
    ASSERT(zstem_encode("Z_34-678.ZIR", "ROOM.ZIR", ".ZIR", inst.opt+1));
    start(); tick();
    add("z_34-678.zir"); add("ROOM.ZIR"); add("MODEL.ZNA");
    advance(&work);
    ASSERT_EQ(WATCH, job.phase);
    tick();
    ASSERT_STR_EQ("IR", title);
    ASSERT_EQ(2, rows);
    ASSERT_EQ(1, cursor);
    ASSERT_STR_EQ("Z_34-678.ZIR", row(cursor));
    rotate(255);
    press(0);
    const uint8_t expected[] = {77, 0, 0, 0, 0, 0, 0, 9};
    ASSERT_MEM_EQ(expected, inst.opt, sizeof expected);
    PASS();
}

TEST invalid_key_cancel_and_repair(void)
{
    inst.opt[1] = 63;
    ASSERT_STR_EQ("invalid", edited());
    start(); tick(); add("A.ZNA"); tick();
    key(42, 0); key(41, 1);
    ASSERT_EQ(0, completed);
    key(42, 1);
    ASSERT_EQ(63, inst.opt[1]);
    count = 0;
    start(); tick(); add("A.ZNA"); tick(); press(0);
    ASSERT_STR_EQ("A.ZNA", edited());
    PASS();
}

TEST only_explicit_selection_retries_failed_file(void)
{
    status = -ZOIB_EIO;
    start(); tick(); add("MODEL.ZNA"); tick(); key(42, 1);
    advance(&work);
    ASSERT_EQ(WATCH, job.phase);
    count = 0;
    start(); tick(); add("MODEL.ZNA"); tick(); press(0);
    advance(&work);
    ASSERT_EQ(OPEN, job.phase);
    ASSERT_STR_EQ("MODEL.ZNA", job.name);
    PASS();
}

TEST cancel_before_scan(void)
{
    start(); key(42, 1); tick();
    ASSERT_EQ(0, lists);
    ASSERT_EQ(1, completed);
    PASS();
}

TEST cancel_while_pending(int patch_change)
{
    start(); tick();
    wait_poll = 1;
    if (patch_change) fw_ui_handlers[3]();
    else key(42, 1);
    tick();
    ASSERT(asset_browsing() && borrowed);
    ASSERT_EQ(0, completed);
    start();
    ASSERT_EQ(1, allocations);
    wait_poll = 0;
    add("MODEL.ZNA");
    tick();
    ASSERT_EQ(0, rows);
    ASSERT(!message);
    ASSERT_EQ(patch_change, left);
    ASSERT_EQ(!patch_change, completed);
    PASS();
}

TEST leave_screen(int ticks)
{
    start();
    if (ticks) {
        tick();
        if (ticks == 2) add("MODEL.ZNA");
        tick();
        if (ticks == 2) ASSERT_EQ(1, rows);
        else ASSERT_STR_EQ("No .ZNA in /ZOIB.\nBACK: return", message);
    }
    ASSERT(fw_ui_handlers[3]);
    fw_ui_handlers[3]();
    if (!ticks) tick();
    ASSERT_EQ(1, left);
    ASSERT_EQ(0, completed);
    ASSERT_EQ(!!ticks, lists);
    PASS();
}

TEST file_limit(int n)
{
    active = &ir;
    start(); tick();
    for (int i = 0; i < n; ++i) {
        char file[ZSD_FS_NAME_SIZE];
        snprintf(file, sizeof file, "%03u.ZIR", (unsigned)i % 1000);
        add(file);
    }
    add("MODEL.ZNA");
    tick();
    if (n == 128) {
        ASSERT_EQ(128, rows);
        key(42, 1);
    } else {
        ASSERT_STR_EQ("Max 128 IRs.\nBACK: return", message);
        dismiss(0);
    }
    ASSERT_EQ(1, completed);
    PASS();
}

TEST busy_and_failed_start(void)
{
    job.phase = READ;
    start();
    ASSERT_STR_EQ("SD busy.\nBACK: return", message);
    ASSERT(!allocations && !queued);
    dismiss(0);
    job.phase = WATCH;
    fail_alloc = 1;
    start();
    ASSERT_STR_EQ("Cannot start SD list.\nBACK: return", message);
    dismiss(0);
    fail_alloc = 0;
    fail_arm = 1;
    start();
    ASSERT_STR_EQ("Cannot start SD list.\nBACK: return", message);
    dismiss(0);
    ASSERT_EQ(3, completed);
    PASS();
}

TEST read_error(int accepted)
{
    if (accepted) poll_rc = ZOIB_EIO;
    else list_rc = ZOIB_EBUSY;
    start(); tick();
    if (accepted) tick();
    ASSERT_STR_EQ("SD read failed.\nBACK: return", message);
    dismiss(0);
    ASSERT_EQ(1, completed);
    PASS();
}

TEST failed_rearm_keeps_borrowed_storage(void)
{
    start();
    fail_arm = 1;
    tick();
    ASSERT_STR_EQ("SD stopped. Reboot.", message);
    ASSERT(borrowed && allocations == 1);
    /* Only the simulated reboot may release a stranded transfer. */
    free(borrowed);
    borrowed = NULL;
    --allocations;
    dismiss(0);
    PASS();
}

SUITE(asset)
{
    SET_SETUP(setup, NULL);
    SET_TEARDOWN(teardown, NULL);
    RUN_TEST(sorted_models_and_saved_key);
    RUN_TEST(room_preselection_and_default);
    RUN_TEST(invalid_key_cancel_and_repair);
    RUN_TEST(only_explicit_selection_retries_failed_file);
    RUN_TEST(cancel_before_scan);
    RUN_TESTp(cancel_while_pending, 0);
    RUN_TESTp(cancel_while_pending, 1);
    RUN_TESTp(leave_screen, 0);
    RUN_TESTp(leave_screen, 1);
    RUN_TESTp(leave_screen, 2);
    RUN_TESTp(file_limit, 128);
    RUN_TESTp(file_limit, 129);
    RUN_TEST(busy_and_failed_start);
    RUN_TESTp(read_error, 0);
    RUN_TESTp(read_error, 1);
    RUN_TEST(failed_rearm_keeps_borrowed_storage);
}

GREATEST_MAIN_DEFS();
int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(asset);
    GREATEST_MAIN_END();
}
