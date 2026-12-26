/* cc -std=c99 -DZOIB_HOST -Isrc/firmware/include -Isrc/firmware/native \
 *    -Isrc/firmware/packages/service/sdmidi -Isrc/shared test/load_sd.c \
 *    -o /tmp/zoib-load-sd-test && /tmp/zoib-load-sd-test
 */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void (*fw_screen_turn)(void);
static void fw_screen_set(void *turn, void *push, void *button, void *shift, void *leds, void *extra);
static void (*fw_list_draw_p)(int, const char *(*)(int), const char *, int);
static void fw_ui_notice(void (*dismiss)(int), const char *message);
static int fw_snprintf(char *buf, unsigned size, const char *format, ...);

#include "zpackage.h"
#undef ZOIB_IMPORTS
#define ZOIB_IMPORTS
#include "../src/firmware/packages/system/zbase/load_sd.c"

static unsigned allocations, installs, closes, probes, lists, modal_draws;
static char result[112];
static struct zsched_work *queued;
static enum { NO_IO, ENUMERATE, OPENING, READING, CLOSING } request;
static zoib_result readiness;
static int picker_selected = 1, opened = -1;
static unsigned transferred;
static uint8_t module_prefix[ZPK_CONTRACT_HEADER] = { 'Z', 'P', 'K', 2 };
static uint8_t service_prefix[ZPK_CONTRACT_HEADER] = { 'Z', 'P', 'K', 2 };
static const zsd_fs_entry entries[] = {
    { "tone.WAV", 16 }, { "SYSTEM.ZPK", sizeof service_prefix },
    { "new.zpk", sizeof module_prefix }, { "UPDATE.ZPK", sizeof module_prefix },
    { "SAME.ZPK", sizeof module_prefix }, { "BAD.ZPK", 10 },
    { "refused.zpk", sizeof module_prefix },
};

void *fw_alloc(int kind, unsigned size)
{
    assert(kind == ZALLOC_SDRAM);
    ++allocations;
    return malloc(size);
}

void fw_free(void *p)
{
    assert(p && allocations);
    --allocations;
    free(p);
}

static int fw_snprintf(char *buf, unsigned size, const char *format, ...)
{
    va_list args;
    va_start(args, format);
    int n = vsnprintf(buf, size, format, args);
    va_end(args);
    return n;
}

static void fw_screen_set(void *fn, void *p, void *b, void *shift, void *leds, void *extra)
{
    assert(p && b && !shift && !leds && !extra);
    fw_screen_turn = (void (*)(void))fn;
}

static void draw(int rows, const char *(*name)(int), const char *title, int cursor)
{
    assert(rows == 1 && cursor == 0);
    ++modal_draws;
    assert(!strcmp(name(0), "BACK: stop") && !strcmp(title, "Loading modules"));
}

void zpick_open(void) { fw_screen_turn = NULL; }

int zpick_sd_selected(void) { return picker_selected && !fw_screen_turn; }

void zpick_sd_status(const char *title)
{
    assert(zpick_sd_selected() && allocations == 0 && request == NO_IO);
    snprintf(result, sizeof result, "%s", title);
}

zoib_result zsd_prepare(zsd_owner owner)
{
    assert(owner == &scan && allocations == 0 && request == NO_IO && opened == -1);
    ++probes;
    return readiness;
}

static void fw_ui_notice(void (*dismiss)(int), const char *message)
{
    assert(allocations == 0 && opened == -1 && request == NO_IO);
    snprintf(result, sizeof result, "%s", message);
    dismiss(0);
}

static uint64_t now(void) { return 0; }

static zoib_result schedule(struct zsched_work *item, uint64_t deadline)
{
    assert(!queued && deadline == 0);
    queued = item;
    return ZOIB_OK;
}

zoib_result zsd_list(zsd_owner owner, unsigned first, zsd_fs_entry *out, unsigned capacity)
{
    assert(owner == &scan && first == 0 && capacity >= sizeof entries / sizeof entries[0]);
    assert(request == NO_IO && opened == -1);
    ++lists;
    memcpy(out, entries, sizeof entries);
    request = ENUMERATE;
    transferred = sizeof entries / sizeof entries[0];
    return ZOIB_OK;
}

zoib_result zsd_open(zsd_owner owner, const char *name, zsd_fs_mode mode)
{
    assert(owner == &scan && request == NO_IO && opened == -1 && mode == ZSD_FS_READ);
    for (unsigned i = 1; i < sizeof entries / sizeof entries[0]; ++i) {
        if (!strcmp(name, entries[i].name)) {
            opened = (int)i;
            transferred = entries[i].size;
            request = OPENING;
            return ZOIB_OK;
        }
    }
    assert(0);
    return ZOIB_ENOENT;
}

zoib_result zsd_read(zsd_owner owner, unsigned offset, void *out, unsigned size)
{
    assert(owner == &scan && request == NO_IO && opened > 0 && !offset);
    assert(size == sizeof module_prefix);
    memcpy(out, opened == 1 ? service_prefix : module_prefix, size);
    request = READING;
    transferred = size;
    return ZOIB_OK;
}

zoib_result zsd_close(zsd_owner owner)
{
    assert(owner == &scan && request == NO_IO && opened > 0);
    ++closes;
    request = CLOSING;
    return ZOIB_OK;
}

zoib_result zsd_poll(zsd_owner owner, unsigned *value, int *done)
{
    assert(owner == &scan && request != NO_IO);
    if (request == CLOSING)
        opened = -1;
    request = NO_IO;
    *done = 1;
    *value = transferred;
    return ZOIB_OK;
}

static zoib_result install(const char name[8], const uint8_t *data, unsigned size,
                           uint32_t crc, struct zoib_delivery *out)
{
    assert(request == NO_IO && opened == -1);
    assert(size == sizeof module_prefix && crc == zpk_crc32(0, module_prefix, size));
    assert(!memcmp(data, module_prefix, size));
    ++installs;
    if (!strcmp(name, "REFUSED"))
        return ZOIB_EMISSING;
    out->action = !strcmp(name, "NEW") ? ZOIB_INSTALL_LOADED :
                  !strcmp(name, "UPDATE") ? ZOIB_INSTALL_REPLACED : ZOIB_INSTALL_UNCHANGED;
    return ZOIB_OK;
}

static void tick(void)
{
    assert(queued);
    struct zsched_work *item = queued;
    queued = NULL;
    item->run(item);
}

int main(void)
{
    static const struct zoib_SCHED_v1 scheduler = { .now = now, .arm_at = schedule };
    static const struct zoib_SDLOAD_v1 loader = { .module = install };
    load_sched = &scheduler;
    load_install = &loader;
    fw_list_draw_p = draw;
    memcpy(module_prefix + ZPK_HEADER, "module", 6);
    memcpy(service_prefix + ZPK_HEADER, "service", 7);

    zpick_load_sd();
    while (queued)
        tick();
    assert(installs == 4 && closes == 6 && strstr(result, "New 1, updated 1"));
    assert(strstr(result, "Same 1, failed 2") && strstr(result, "BAD.ZPK err 9"));

    installs = closes = 0;
    zpick_load_sd();
    while (scan.phase != READ_WAIT)
        tick();
    button(BUTTON_BACK, 1);
    while (queued)
        tick();
    assert(installs == 0 && closes == 2 && strstr(result, "SD load stopped"));

    unsigned previous_lists = lists, previous_draws = modal_draws;
    readiness = ZOIB_ENOTREADY;
    zpick_load_sd();
    while (queued)
        tick();
    assert(!strcmp(result, "SD not mounted"));
    assert(lists == previous_lists && modal_draws == previous_draws && zpick_sd_selected());

    readiness = ZOIB_EIO;
    zpick_load_sd();
    while (queued)
        tick();
    assert(!strcmp(result, "SD mount failed"));
    assert(lists == previous_lists && modal_draws == previous_draws && zpick_sd_selected());

    readiness = ZOIB_EBUSY;
    zpick_load_sd();
    while (queued)
        tick();
    assert(!strcmp(result, "SD busy - retry"));
    assert(lists == previous_lists && modal_draws == previous_draws && zpick_sd_selected());

    unsigned previous_probes = probes;
    zpick_load_sd();
    picker_selected = 0;
    while (queued)
        tick();
    assert(probes == previous_probes && modal_draws == previous_draws);

    picker_selected = 1;
    readiness = ZOIB_OK;
    zpick_load_sd();
    while (queued)
        tick();
    assert(lists == previous_lists + 1 && modal_draws == previous_draws + 1);
    assert(strstr(result, "New 1, updated 1"));
    puts("SD readiness, retry, mixed results and cancellation passed");
}
