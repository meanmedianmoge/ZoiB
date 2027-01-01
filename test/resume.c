/* cc -std=c99 -DZOIB_HOST -Isrc/firmware/include -Isrc/firmware/native
 *    -Isrc/firmware/packages/service/sdmidi -Isrc/shared test/resume.c
 *    -o /tmp/zoib-resume-test && /tmp/zoib-resume-test
 */
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "zoia_sd.h"
#include "zoia.h"
#undef ZHOOK_CALL
#define ZHOOK_CALL(...)
#define ZHOOK_ENTRY(...)
static const struct fw_volume card;
static const struct fw_volume *fw_sd_volume = &card;
static unsigned fw_loading_slot, fw_load_state;
static void fw_select_patch(unsigned);
static void fw_clear_graph_orig(void (*done)(void)) { (void)done; }
static void fw_patch_load_finished_orig(void) {}
static int fw_snprintf(char *out, unsigned size, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int result = vsnprintf(out, size, format, args);
    va_end(args);
    return result;
}
#include "../src/firmware/packages/system/zbase/resume.c"

static void (*fw_screen_turn)(void);
static void (*encoder_push)(int);
static void (*encoder_turn)(int);
static unsigned fw_browser_state[8];
static int module_count;
static uint32_t module_generation;
static const char *last_title;

static void draw(int rows, const char *(*label)(int), const char *title, int cursor)
{
    assert(rows == module_count + 2 && cursor >= 0 && cursor < rows);
    assert(!strncmp(label(rows - 1), "Resume patch: ", 14));
    last_title = title;
}
static void cursor(int index) { assert(index >= 0 && index < module_count + 2); }
static void (*fw_list_draw_p)(int, const char *(*)(int), const char *, int) = draw;
static void (*fw_list_cursor_p)(int) = cursor;
static void fw_browser_shift(unsigned key) { (void)key; }
static void fw_browser_leds(void) {}
static void fw_ui_mark_clear(int unused) { (void)unused; }
static void fw_browser_open(unsigned key, int arg) { (void)key; (void)arg; }
static void fw_screen_set(void (*turn)(int), void (*push)(int), void (*button)(unsigned, int),
                          void (*shift)(unsigned), void (*leds)(void), void *extra)
{
    assert(button && shift && leds && !extra);
    encoder_turn = turn;
    encoder_push = push;
    fw_screen_turn = (void (*)(void))turn;
}
static void fw_module_edit(zinst_t *m, const zdesc_t *d, unsigned key, const uint8_t *opts)
{
    (void)m; (void)d; (void)key; (void)opts;
    assert(0);
}
static void fw_inst_preview(uint8_t *opts, const zdesc_t *d, int flags)
{
    (void)opts; (void)d; (void)flags;
    assert(0);
}
int zmod_count(void) { return module_count; }
int zmod_rank(unsigned fid) { (void)fid; return 0; }
const struct zmod *zmod_nth(int i) { (void)i; return NULL; }
void zmod_defaults(const struct zmod *m, uint8_t *opts) { (void)m; (void)opts; assert(0); }
zoib_result zmod_generation(uint32_t *out) { *out = module_generation; return ZOIB_OK; }
void zpick_load_sd(void) { assert(0); }

#include "../src/firmware/packages/system/zbase/picker.c"

static struct {
    uint8_t bytes[RECORD_SIZE];
    unsigned size;
} files[2];
static uint8_t write_buffer[RECORD_SIZE];
static unsigned selected, writes, transferred, queued, transaction, writable;
static unsigned fail_close, busy, busy_preflight;
static int file;
static zoib_result open_error;
static unsigned opens, fail_open_at;
static uint64_t clock_ticks;
static uint64_t now(void) { return clock_ticks; }
static zoib_result arm(struct zsched_work *item, uint64_t due)
{
    assert(item == &work);
    item->deadline = due;
    queued = 1;
    return ZOIB_OK;
}
static const struct zoib_SCHED_v1 scheduler = { .now = now, .arm_at = arm };
const struct zoib_SCHED_v1 *load_sched = &scheduler;
zoib_result zsd_prepare(zsd_owner owner)
{
    assert(owner == &resume && !transaction && file == -1);
    if (busy_preflight) {
        --busy_preflight;
        return ZOIB_EBUSY;
    }
    fw_sd_volume = &card;
    return ZOIB_OK;
}
static void fw_select_patch(unsigned slot)
{
    assert(selected == NO_SLOT);
    selected = slot;
}
static void run(void)
{
    for (unsigned steps = 0; queued; ++steps) {
        assert(steps < 80);
        if (clock_ticks < work.deadline) clock_ticks = work.deadline;
        ++clock_ticks;
        queued = 0;
        work.run(&work);
    }
}
static void reset(void)
{
    memset(&resume, 0, sizeof resume);
    resume.saved = (struct journal_entry){ .value = DISABLED, .file = -1 };
    resume.last_slot = selected = NO_SLOT;
    queued = transaction = writable = busy = load_rejected = fw_load_state = fail_close = busy_preflight = 0;
    file = -1;
    fw_sd_volume = &card;
    fw_screen_turn = NULL;
    module_count = 0;
    module_generation = 0;
}
static void boot(unsigned expected)
{
    reset();
    boot_patch(10);
    run();
    assert(selected == expected);
}
static void loaded(unsigned slot, unsigned load_state)
{
    fw_loading_slot = slot;
    fw_load_state = load_state;
    patch_finished();
    fw_load_state = 0;
}
zoib_result zsd_open(zsd_owner owner, const char *name, zsd_fs_mode mode)
{
    assert(owner == &resume && !transaction && file == -1);
    ++opens;
    if (opens == fail_open_at) return open_error;
    if (busy) { clock_ticks += zsched_ms(100); return ZOIB_EBUSY; }
    unsigned index = name[6] - '0';
    assert(index < 2);
    writable = mode == ZSD_FS_TRUNCATE;
    if (!writable && !files[index].size) return ZOIB_ENOENT;
    file = (int)index;
    if (writable) files[index].size = 0;
    transferred = files[index].size;
    transaction = 1;
    return ZOIB_OK;
}
zoib_result zsd_read(zsd_owner owner, unsigned offset, void *dst, unsigned size)
{
    assert(owner == &resume && !transaction && file >= 0 && !offset && size == files[file].size);
    memcpy(dst, files[file].bytes, size);
    transferred = size;
    transaction = 1;
    return ZOIB_OK;
}
zoib_result zsd_write(zsd_owner owner, const void *src, unsigned size)
{
    assert(owner == &resume && !transaction && file >= 0 && writable && size == RECORD_SIZE);
    memcpy(write_buffer, src, size);
    transferred = size;
    transaction = 1;
    return ZOIB_OK;
}
zoib_result zsd_close(zsd_owner owner)
{
    assert(owner == &resume && !transaction && file >= 0);
    if (writable && fail_close) {
        fail_close = 0;
        file = -1;
        return ZOIB_EQUARANTINED;
    }
    if (writable) {
        memcpy(files[file].bytes, write_buffer, RECORD_SIZE);
        files[file].size = RECORD_SIZE;
        ++writes;
    }
    transaction = 1;
    file = -1;
    transferred = 0;
    return ZOIB_OK;
}
zoib_result zsd_poll(zsd_owner owner, unsigned *value, int *done)
{
    assert(owner == &resume && transaction);
    *value = transferred;
    *done = 1;
    transaction = 0;
    return ZOIB_OK;
}
int main(void)
{
    /* Stock fallback, no writes until explicitly enabled. */
    boot(10);
    loaded(39, 4);
    run();
    assert(writes == 0 && resume.saved.value == DISABLED);
    zpick_open();
    encoder_turn(1);
    encoder_push(0);
    assert(!strcmp(last_title, "Turn to adjust") && !queued && !writes);
    encoder_push(1);
    encoder_turn(1);
    assert(!strcmp(last_title, "Click to save") && !queued && !writes);
    encoder_push(0);
    run();
    assert(writes == 1 && resume.saved.value == 39);
    encoder_push(1);
    run();
    assert(writes == 1 && resume.saved.value == 39);
    boot(39);
    loaded(39, 4);
    run();
    assert(writes == 1);

    /* Only completed successful loads persist; two rapid loads coalesce. */
    unsigned before_clear = zclear_generation();
    clear_graph(NULL); /* Ordinary clears must not mark a load as rejected. */
    assert(zclear_generation() == before_clear + 1);
    assert(!load_rejected);
    load_rejected = 1;
    loaded(44, 4);
    loaded(45, 1);
    run();
    assert(writes == 1 && resume.last_slot == 39);
    loaded(46, 4);
    loaded(47, 4);
    run();
    assert(writes == 2 && resume.saved.value == 47);

    /* Losing the target during close leaves the other file usable. */
    fail_close = 1;
    loaded(48, 4);
    run();
    assert(writes == 2 && !resume.ready);
    boot(47);

    /* A valid newer off record supersedes a valid older slot. */
    zpick_open();
    encoder_turn(1);
    /* A refresh can move special rows while they are selected. */
    ++module_count;
    ++module_generation;
    encoder_push(1);
    assert(pick_cursor == 2 && !strcmp(last_title, "Turn to adjust"));
    encoder_turn(-1);
    encoder_push(1);
    assert(pick_cursor == 2 && !strcmp(last_title, "Saving resume setting"));
    run();
    assert(resume.saved.value == DISABLED);
    boot(10);
    assert(resume.saved.value == DISABLED);

    /* Corrupt records never supply a patch. */
    files[0].bytes[12] ^= 1;
    files[1].bytes[12] ^= 1;
    boot(10);

    reset();
    fw_sd_volume = NULL;
    boot_patch(10);
    assert(selected == 10);
    run();
    assert(!resume.ready);

    reset();
    busy = 1;
    boot_patch(10);
    run();
    assert(selected == 10 && !resume.ready);

    reset();
    boot_patch(10);
    loaded(31, 4);
    run();
    assert(selected == NO_SLOT && resume.last_slot == 31);
    /* A failed boot probe must not disable the menu for the session.
     * Recover the mount and retry a busy SD controller on the first press. */
    memset(files, 0, sizeof files);
    reset();
    fw_sd_volume = NULL;
    boot_patch(10);
    assert(selected == 10 && !resume.ready);
    loaded(19, 4);
    busy_preflight = 2;
    zresume_set(1);
    run();
    assert(resume.saved.value == 19 && !strcmp(last_title, "ZoiB"));
    boot(19);

    /* A module registration and a delayed foreground pass must not lose
     * a pending save. Simulate a busy card on its first open, then a
     * newer program change while the retry is waiting. */
    unsigned before = writes;
    loaded(63, 4);
    ++module_generation;
    ++module_count;
    clock_ticks += zsched_ms(2500);
    busy = 1;
    assert(queued);
    queued = 0;
    work.run(&work);
    assert(queued && writes == before && resume.saved.value == 19);
    busy = 0;
    loaded(39, 4);
    run();
    assert(writes == before + 1 && resume.saved.value == 39);
    boot(39);
    /* Boot without a mounted volume. Recover the setting without
     * selecting a second patch or saving the automatic fallback. */
    before = writes;
    reset();
    fw_sd_volume = NULL;
    boot_patch(10);
    assert(selected == 10);
    loaded(10, 4);
    fw_sd_volume = &card;
    run();
    assert(resume.ready && resume.saved.value == 39 && writes == before);
    loaded(63, 4);
    run();
    ++before;
    assert(writes == before && resume.saved.value == 63);

    /* Lose the second read. A user choice during recovery takes priority
     * over both the stock fallback and the old journal. */
    reset();
    open_error = ZOIB_EIO;
    fail_open_at = opens + 2;
    boot_patch(10);
    for (unsigned i = 0; queued && selected == NO_SLOT; ++i) {
        assert(i < 20);
        queued = 0;
        work.run(&work);
    }
    assert(selected == 10 && queued && work.deadline > clock_ticks);
    loaded(10, 4);
    loaded(39, 4);
    run();
    ++before;
    assert(writes == before && resume.saved.value == 39);

    /* Transient failure before opening for write, then loss of the
     * verification read after commit. Never commit the latter twice. */
    open_error = ZOIB_ENOTREADY;
    fail_open_at = opens + 1;
    loaded(63, 4);
    run();
    ++before;
    assert(writes == before && resume.saved.value == 63);
    fail_open_at = opens + 2;
    loaded(39, 4);
    run();
    ++before;
    assert(writes == before && resume.saved.value == 39);
    boot(39);

    /* The boot deadline can expire with an accepted open outstanding.
     * Drain it before retrying. A rejected fallback must not suppress a
     * subsequent deliberate load of that same slot. */
    reset();
    boot_patch(10);
    queued = 0;
    work.run(&work);
    assert(transaction && file == 0);
    clock_ticks += zsched_ms(BOOT_MS);
    run();
    assert(selected == 10 && resume.ready && !transaction && file == -1);
    load_rejected = 1;
    loaded(10, 4);
    loaded(10, 4);
    run();
    ++before;
    assert(writes == before && resume.saved.value == 10);

    /* A long outage exhausts the background retries. The next successful
     * load kicks off a fresh scan, even after the original boot timeout. */
    reset();
    busy = 1;
    boot_patch(10);
    run();
    assert(selected == 10 && !resume.ready && !queued);
    loaded(10, 4);
    unsigned exhausted = opens;
    loaded(63, 4);
    run();
    assert(!queued && writes == before && opens == exhausted + MAX_RETRIES);
    busy = 0;
    loaded(47, 4);
    run();
    ++before;
    assert(writes == before && resume.saved.value == 47);

    /* Quarantine is terminal, including across later patch changes. */
    fail_close = 1;
    loaded(39, 4);
    run();
    unsigned stopped = opens;
    loaded(63, 4);
    run();
    assert(!resume.ready && writes == before && opens == stopped);
    boot(47);

    /* A later Off record must prevail even if the first scan fails. */
    zresume_set(0);
    run();
    before = writes;
    reset();
    open_error = ZOIB_EIO;
    fail_open_at = opens + 2;
    boot_patch(10);
    run();
    loaded(39, 4);
    run();
    assert(selected == 10 && resume.ready && !zresume_enabled() && writes == before);
    puts("Patch resume, recovery after boot fallback, and interrupted SD writes passed");
}
