/* Live SD reads use the stock worker. Each file is closed before handing
 * its verified bytes to the runtime installer. */
#include "backend.h"
#include "zbase_private.h"
#include "zinstall.h"
#include "zoia.h"
#include "zpackage.h"
#include "zpk/crc.h"
#include "zpk/zpk.h"
#include "zsched.h"

const struct zoib_SDLOAD_v1 *load_install ZOIB_IMPORTS;
const struct zoib_SCHED_v1 *load_sched ZOIB_IMPORTS;

enum phase {
    IDLE, CHECK_SD, LIST, LIST_WAIT, OPEN, OPEN_WAIT, PREFIX, PREFIX_WAIT,
    READ, READ_WAIT, CLOSE, CLOSE_WAIT, CHECKSUM, INSTALL,
};

enum {
    BUTTON_BACK = 42, MAX_FILES = 128 * 16, CRC_SLICE = 4096,
    MAX_PACKAGE = 1024 * 1024, IO_WAIT_MS = 1500,
};

static struct {
    enum phase phase;
    int cancelled;
    uint64_t deadline;
    zsd_fs_entry *entries;
    unsigned count, index, size, offset;
    uint8_t prefix[ZPK_CONTRACT_HEADER];
    uint8_t *file;
    uint32_t crc;
    zoib_result error, first_error;
    unsigned loaded, updated, same, failed;
    char first_name[ZSD_FS_NAME_SIZE];
} scan;
static char notice[112];

static void advance(struct zsched_work *item);
static struct zsched_work work = { .run = advance };

static void resume(int unused)
{
    (void)unused;
    zpick_open();
}

static void turn(int unused) { (void)unused; }
static void push(int unused) { (void)unused; }

static void button(unsigned key, int down)
{
    if (key == BUTTON_BACK && down)
        scan.cancelled = 1;
}

static const char *loading_label(int unused)
{
    (void)unused;
    return "BACK: stop";
}

static int screen_current(void)
{
    return fw_screen_turn == (void (*)(void))turn;
}

static void free_file(void)
{
    if (scan.file)
        fw_free(scan.file);
    scan.file = 0;
}

static void finish(zoib_result result)
{
    free_file();
    if (scan.entries)
        fw_free(scan.entries);
    scan.entries = 0;
    scan.phase = IDLE;

    if (!screen_current())
        return;
    if (result == ZOIB_ENOTREADY) {
        fw_ui_notice(resume, "SD not mounted.\nBACK: return");
        return;
    }
    if (result == ZOIB_EBUSY) {
        fw_ui_notice(resume, "SD busy. Try again.\nBACK: return");
        return;
    }
    if (result == ZOIB_EQUARANTINED) {
        fw_ui_notice(resume, "SD stopped. Reboot.\nBACK: return");
        return;
    }
    if (result != ZOIB_OK) {
        fw_snprintf(notice, sizeof notice, "SD stopped (%u).\nLoaded %u, updated %u",
                    (unsigned)result, scan.loaded, scan.updated);
    } else if (scan.first_error) {
        fw_snprintf(notice, sizeof notice, "New %u, updated %u\nSame %u, failed %u\n%s err %u",
                    scan.loaded, scan.updated, scan.same, scan.failed,
                    scan.first_name, (unsigned)scan.first_error);
    } else if (scan.cancelled) {
        fw_snprintf(notice, sizeof notice, "SD load stopped.\nNew %u, updated %u",
                    scan.loaded, scan.updated);
    } else if (!scan.loaded && !scan.updated && !scan.same) {
        fw_snprintf(notice, sizeof notice, "No modules in /ZOIB.\nBACK: return");
    } else {
        fw_snprintf(notice, sizeof notice, "New %u, updated %u\nSame %u\nBACK: return",
                    scan.loaded, scan.updated, scan.same);
    }
    fw_ui_notice(resume, notice);
}

static void enter(enum phase phase)
{
    scan.phase = phase;
    scan.deadline = load_sched->now() + zsched_ms(IO_WAIT_MS);
}

static int suffix_zpk(const char *name)
{
    unsigned n = 0;
    while (n < ZSD_FS_NAME_SIZE && name[n])
        ++n;
    return n >= 5 && n < ZSD_FS_NAME_SIZE && name[n-4] == '.' &&
           (name[n-3] == 'Z' || name[n-3] == 'z') &&
           (name[n-2] == 'P' || name[n-2] == 'p') &&
           (name[n-1] == 'K' || name[n-1] == 'k');
}

static int bytes_equal(const uint8_t *a, const uint8_t *b, unsigned size)
{
    for (unsigned i = 0; i < size; ++i) {
        if (a[i] != b[i])
            return 0;
    }
    return 1;
}

static int module_kind(const uint8_t *file)
{
    return bytes_equal(file + ZPK_HEADER, (const uint8_t *)"module\0", 8);
}

static void next_file(zoib_result result)
{
    if (result != ZOIB_OK) {
        if (!scan.first_error) {
            scan.first_error = result;
            memcpy(scan.first_name, scan.entries[scan.index].name, sizeof scan.first_name);
        }
        ++scan.failed;
    }
    free_file();
    ++scan.index;
    scan.error = ZOIB_OK;
    enter(OPEN);
}

static void start_io(zoib_result result, enum phase waiting)
{
    if (result == ZOIB_OK) {
        scan.phase = waiting;
        return;
    }
    if (result == ZOIB_EBUSY && load_sched->now() < scan.deadline)
        return;
    if ((scan.phase == PREFIX || scan.phase == READ) && result != ZOIB_EQUARANTINED) {
        scan.error = result;
        enter(CLOSE);
    } else if (scan.phase == OPEN && result != ZOIB_EQUARANTINED &&
               result != ZOIB_ENOTREADY && result != ZOIB_EBUSY) {
        next_file(result);
    } else {
        finish(scan.phase == CLOSE ? ZOIB_EQUARANTINED : result);
    }
}

static void poll_io(void)
{
    unsigned value;
    int done;
    zoib_result result = zsd_poll(&scan, &value, &done);
    if (result != ZOIB_OK) {
        if (scan.phase == OPEN_WAIT && result != ZOIB_EQUARANTINED && result != ZOIB_ENOTREADY)
            next_file(result);
        else
            finish(result);
        return;
    }
    if (!done)
        return;

    switch (scan.phase) {
    case LIST_WAIT:
        if (value > MAX_FILES) {
            finish(ZOIB_ELIMIT);
            return;
        }
        scan.count = value;
        enter(OPEN);
        break;
    case OPEN_WAIT:
        scan.size = value;
        if (scan.cancelled || value < sizeof scan.prefix) {
            scan.error = scan.cancelled ? ZOIB_OK : ZOIB_EBADMSG;
            enter(CLOSE);
        } else {
            enter(PREFIX);
        }
        break;
    case PREFIX_WAIT:
        if (value != sizeof scan.prefix || zpk_word(scan.prefix) != ZPK_MAGIC) {
            scan.error = ZOIB_EBADMSG;
        } else if (!scan.cancelled && module_kind(scan.prefix)) {
            if (scan.size > MAX_PACKAGE)
                scan.error = ZOIB_ELIMIT;
            else if (!(scan.file = fw_alloc(ZALLOC_SDRAM, scan.size)))
                scan.error = ZOIB_ENOMEM;
            else {
                enter(READ);
                return;
            }
        }
        enter(CLOSE);
        break;
    case READ_WAIT:
        if (value != scan.size || !bytes_equal(scan.file, scan.prefix, sizeof scan.prefix))
            scan.error = ZOIB_ESTALE;
        enter(CLOSE);
        break;
    case CLOSE_WAIT:
        if (scan.cancelled) {
            finish(ZOIB_OK);
        } else if (!scan.file || scan.error) {
            next_file(scan.error);
        } else {
            scan.crc = scan.offset = 0;
            enter(CHECKSUM);
        }
        break;
    default:
        break;
    }
}

/* Run in the scheduler foreground before creating a modal screen or
 * leaving a file request behind. A knob turn or Back can abandon the probe. */
static void check_sd(void)
{
    if (!zpick_sd_selected()) {
        scan.phase = IDLE;
        return;
    }

    zoib_result result = zsd_prepare(&scan);
    if (result != ZOIB_OK) {
        scan.phase = IDLE;
        if (result == ZOIB_ENOTREADY)
            zpick_sd_status("SD not mounted");
        else if (result == ZOIB_EBUSY)
            zpick_sd_status("SD busy - retry");
        else if (result == ZOIB_EIO)
            zpick_sd_status("SD mount failed");
        else if (result == ZOIB_EQUARANTINED)
            zpick_sd_status("SD stopped - reboot");
        else
            zpick_sd_status("SD check failed");
        return;
    }

    scan.entries = fw_alloc(ZALLOC_SDRAM, (MAX_FILES + 1) * sizeof *scan.entries);
    if (!scan.entries) {
        scan.phase = IDLE;
        zpick_sd_status("SD load out of RAM");
        return;
    }
    scan.cancelled = 0;
    scan.count = scan.index = 0;
    scan.loaded = scan.updated = scan.same = scan.failed = 0;
    scan.error = scan.first_error = ZOIB_OK;
    enter(LIST);
    fw_screen_set(turn, push, button, 0, 0, 0);
    fw_list_draw_p(1, loading_label, "Loading modules", 0);
}

static void advance(struct zsched_work *item)
{
    if (scan.phase != CHECK_SD && !screen_current())
        scan.cancelled = 1;
    switch (scan.phase) {
    case CHECK_SD:
        check_sd();
        break;
    case LIST:
        if (scan.cancelled) finish(ZOIB_OK);
        else start_io(zsd_list(&scan, 0, scan.entries, MAX_FILES + 1), LIST_WAIT);
        break;
    case OPEN:
        while (scan.index < scan.count && !suffix_zpk(scan.entries[scan.index].name))
            ++scan.index;
        if (scan.cancelled || scan.index == scan.count) finish(ZOIB_OK);
        else start_io(zsd_open(&scan, scan.entries[scan.index].name, ZSD_FS_READ), OPEN_WAIT);
        break;
    case PREFIX:
        if (scan.cancelled) enter(CLOSE);
        else start_io(zsd_read(&scan, 0, scan.prefix, sizeof scan.prefix), PREFIX_WAIT);
        break;
    case READ:
        if (scan.cancelled) enter(CLOSE);
        else start_io(zsd_read(&scan, 0, scan.file, scan.size), READ_WAIT);
        break;
    case CLOSE:
        start_io(zsd_close(&scan), CLOSE_WAIT);
        break;
    case LIST_WAIT:
    case OPEN_WAIT:
    case PREFIX_WAIT:
    case READ_WAIT:
    case CLOSE_WAIT:
        poll_io();
        break;
    case CHECKSUM: {
        if (scan.cancelled) {
            finish(ZOIB_OK);
            break;
        }
        unsigned n = scan.size - scan.offset;
        if (n > CRC_SLICE) n = CRC_SLICE;
        scan.crc = zpk_crc32(scan.crc, scan.file + scan.offset, n);
        scan.offset += n;
        if (scan.offset == scan.size)
            enter(INSTALL);
        break;
    }
    case INSTALL: {
        if (scan.cancelled) {
            finish(ZOIB_OK);
            break;
        }
        struct zoib_delivery delivery;
        char name[ZPK_NAME_SIZE] = { 0 };
        const char *file = scan.entries[scan.index].name;
        for (unsigned i = 0; i < sizeof name && file[i] != '.'; ++i) {
            char c = file[i];
            name[i] = c >= 'a' && c <= 'z' ? c - ('a' - 'A') : c;
        }
        zoib_result r = load_install->module(name, scan.file, scan.size, scan.crc, &delivery);
        if (r == ZOIB_EBUSY && load_sched->now() < scan.deadline)
            break;
        if (r == ZOIB_OK) {
            if (delivery.action == ZOIB_INSTALL_LOADED) ++scan.loaded;
            else if (delivery.action == ZOIB_INSTALL_REPLACED) ++scan.updated;
            else if (delivery.action == ZOIB_INSTALL_UNCHANGED) ++scan.same;
            else r = ZOIB_EIO;
        }
        next_file(r);
        break;
    }
    case IDLE:
        return;
    }

    /* After the first successful arm, dispatch stays enabled. The work
     * item is static and its callback does not change. */
    if (scan.phase != IDLE)
        load_sched->arm_at(item, 0);
}

void zpick_load_sd(void)
{
    if (scan.phase != IDLE)
        return;

    scan.phase = CHECK_SD;
    if (load_sched->arm_at(&work, 0) != ZOIB_OK) {
        scan.phase = IDLE;
        zpick_sd_status("Cannot start SD scan");
    }
}
