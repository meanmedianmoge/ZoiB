/* Optional boot patch recall. The newest valid SD record holds both the
 * setting and the slot. A write replaces only the older copy. */
#include "backend.h"
#include "zclear.h"
#include "zbase_private.h"
#include "zpackage.h"
#include "zpk/crc.h"
#include "wire/zbytes.h"
#include "zsched.h"

enum {
    SLOT_COUNT = 64, NO_SLOT = SLOT_COUNT, DISABLED,
    RECORD_SIZE = 16, RECORD_MAGIC = 0x3150525a, /* ZRP1 */
    MAX_RETRIES = 3, SETTLE_MS = 250, RETRY_MS = 1000, BOOT_MS = 1500, MENU_WAIT_MS = 1500,
};

enum phase { IDLE, PREPARE, OPEN, OPEN_WAIT, TRANSFER, TRANSFER_WAIT, CLOSE, CLOSE_WAIT };
enum setting_change { NO_CHANGE, TURN_ON, TURN_OFF };

static const char names[][ZSD_FS_NAME_SIZE] = { "RESUME0.DAT", "RESUME1.DAT" };

struct journal_entry {
    uint32_t sequence;
    unsigned value;
    int file; /* -1 if neither copy is valid */
};

static struct {
    enum phase phase;
    const struct fw_volume *volume;
    uint64_t boot_deadline, menu_deadline, write_after;
    struct journal_entry saved, scanned;
    unsigned copy, last_slot, start_slot;
    enum setting_change toggle;
    int ready, reading, verifying, valid, boot_pending;
    unsigned retries;
    int recoverable, fallback_pending, save_requested;
    uint8_t record[RECORD_SIZE];
    uint8_t readback[RECORD_SIZE];
} resume = { .saved = { .value = DISABLED, .file = -1 }, .last_slot = NO_SLOT };

static void advance(struct zsched_work *item);
static struct zsched_work work = { .run = advance };
static int load_rejected;
static char status_title[28];

static void schedule(uint64_t when)
{
    load_sched->arm_at(&work, when);
}

static int valid_record(const uint8_t *record)
{
    return zget_le(record, 4) == RECORD_MAGIC &&
           zget_le(record + 8, 4) <= DISABLED &&
           zget_le(record + 12, 4) == zpk_crc32(0, record, 12);
}

static void remember_record(struct journal_entry *entry)
{
    uint32_t sequence = zget_le(resume.record + 4, 4);
    uint32_t difference = sequence - entry->sequence;

    if (entry->file < 0 || (difference && difference < 0x80000000u)) {
        entry->sequence = sequence;
        entry->file = (int)resume.copy;
        entry->value = zget_le(resume.record + 8, 4);
    }
}

static void begin_read(void)
{
    resume.scanned = (struct journal_entry){ .value = DISABLED, .file = -1 };
    resume.volume = fw_sd_volume;
    resume.copy = 0;
    resume.valid = 0;
    resume.reading = 1;
    resume.phase = OPEN;
}

/* A failed scan or uncertain write invalidates the cached choice of
 * which copy to replace. Only retry by reading both copies afresh.
 * Background recovery never mounts media or resets a stopped backend. */
static void invalidate_journal(zoib_result result)
{
    resume.ready = 0;
    resume.recoverable = result == ZOIB_ENOTREADY || result == ZOIB_EBUSY ||
                         result == ZOIB_ETIMEDOUT || result == ZOIB_EIO ||
                         result == ZOIB_ESTALE || result == ZOIB_ENOENT;
}

static int needs_save(void)
{
    return resume.ready && resume.save_requested && resume.saved.value != DISABLED &&
           resume.last_slot < SLOT_COUNT && resume.last_slot != resume.saved.value;
}

static void schedule_idle(void)
{
    if (resume.recoverable && resume.retries < MAX_RETRIES)
        schedule(load_sched->now() + zsched_ms(RETRY_MS));
    else if (needs_save())
        schedule(resume.write_after);
}

static void select_start(unsigned slot)
{
    resume.boot_pending = 0;
    /* A panel or MIDI load during the SD read takes precedence. */
    if (!fw_load_state && resume.last_slot == NO_SLOT) {
        resume.fallback_pending = !resume.ready;
        fw_select_patch(slot);
    }
}

static void boot_patch(unsigned slot)
{
    resume.start_slot = slot;
    resume.boot_pending = 1;
    begin_read();
    if (!resume.volume || load_sched->arm_at(&work, 0) != ZOIB_OK) {
        resume.phase = IDLE;
        resume.reading = 0;
        invalidate_journal(ZOIB_ENOTREADY);
        select_start(slot);
        schedule_idle();
    }
}
ZHOOK_CALL(fw_hook_start_patch, fw_select_patch, boot_patch);

static volatile unsigned clear_generation;

unsigned zclear_generation(void)
{
    return clear_generation;
}

static void clear_graph(void (*done)(void));
ZHOOK_ENTRY(fw_clear_graph, clear_graph);

static void clear_graph(void (*done)(void))
{
    /* Stock 5.41's decoder calls clear_graph at 0x7d316 only on
     * rejection, immediately before invoking its completion callback. */
    if (__builtin_return_address(0) == (void *)0x7d31a)
        load_rejected = 1;
    ++clear_generation;
    fw_clear_graph_orig(done);
}

static void patch_finished(void);
ZHOOK_ENTRY(fw_patch_load_finished, patch_finished);

static void patch_finished(void)
{
    /* The loader also calls back on failure, and can be superseded by a
     * new request (state 1). State 4 is the decode/completion state. */
    int rejected = load_rejected;
    int fallback = resume.fallback_pending && fw_loading_slot == resume.start_slot;
    resume.fallback_pending = 0;
    load_rejected = 0;
    if (!rejected && fw_load_state == 4 && fw_loading_slot < SLOT_COUNT) {
        /* A late scan restores the setting, never the sound. Don't
         * overwrite the last good record with stock's fallback either. */
        resume.save_requested = !fallback;
        resume.last_slot = fw_loading_slot;
        if (resume.save_requested)
            resume.retries = 0;
        resume.write_after = load_sched->now() + zsched_ms(SETTLE_MS);
        if (resume.phase == IDLE)
            schedule_idle();
    }
    fw_patch_load_finished_orig();
}

const char *zresume_label(void)
{
    if (resume.toggle)
        return "Resume patch: Saving";
    return resume.saved.value == DISABLED ? "Resume patch: Off" : "Resume patch: On";
}

static void begin_write(unsigned value)
{
    resume.copy = resume.saved.file < 0 ? 0 : (unsigned)resume.saved.file ^ 1u;
    resume.valid = 0;
    zput_le(zput_le(zput_le(resume.record, RECORD_MAGIC, 4),
                  resume.saved.sequence + 1, 4), value, 4);
    zput_le(resume.record + 12, zpk_crc32(0, resume.record, 12), 4);
    resume.phase = OPEN;
}

int zresume_enabled(void)
{
    return resume.saved.value != DISABLED;
}

void zresume_set(int enabled)
{
    if (resume.phase != IDLE) {
        zpick_resume_status("Resume: SD busy");
        return;
    }
    if (enabled == zresume_enabled()) {
        zpick_resume_status("ZoiB");
        return;
    }
    if (load_sched->arm_at(&work, 0) != ZOIB_OK) {
        zpick_resume_status("Resume: SD unavailable");
        return;
    }

    /* Probe again in the foreground. The card may have become ready or
     * been replaced since the boot read. Rescan before writing either copy. */
    resume.retries = 0;
    resume.toggle = enabled ? TURN_ON : TURN_OFF;
    resume.menu_deadline = load_sched->now() + zsched_ms(MENU_WAIT_MS);
    resume.phase = PREPARE;
    zpick_resume_status("Saving resume setting");
}

static void finish_toggle(zoib_result result)
{
    if (!resume.toggle)
        return;
    resume.toggle = NO_CHANGE;
    if (result == ZOIB_OK)
        zpick_resume_status("ZoiB");
    else if (result == ZOIB_EBUSY)
        zpick_resume_status("Resume: SD busy");
    else if (result == ZOIB_ENOTREADY)
        zpick_resume_status("Resume: SD not mounted");
    else if (result == ZOIB_EQUARANTINED)
        zpick_resume_status("Resume: SD stopped");
    else {
        fw_snprintf(status_title, sizeof status_title, "Resume SD error %u", (unsigned)result);
        zpick_resume_status(status_title);
    }
}

static void end_read(zoib_result result)
{
    resume.reading = 0;
    resume.phase = IDLE;
    resume.boot_deadline = 0;
    if (result == ZOIB_OK) {
        resume.ready = 1;
        resume.recoverable = 0;
        resume.saved = resume.scanned;
    } else {
        invalidate_journal(result);
    }

    if (resume.boot_pending) {
        unsigned slot = resume.ready && resume.saved.value < SLOT_COUNT ?
                        resume.saved.value : resume.start_slot;
        select_start(slot);
    }

    if (resume.toggle && resume.ready) {
        unsigned slot = resume.last_slot;
        if (slot == NO_SLOT && resume.saved.value < SLOT_COUNT)
            slot = resume.saved.value;
        resume.menu_deadline = load_sched->now() + zsched_ms(MENU_WAIT_MS);
        begin_write(resume.toggle == TURN_ON ? slot : DISABLED);
    } else {
        finish_toggle(result);
    }
}

static void end_io(zoib_result result)
{
    if (resume.reading) {
        if (result == ZOIB_OK && resume.valid)
            remember_record(&resume.scanned);

        /* Missing/invalid records can be replaced. For an I/O failure
         * leave the SD data alone and let stock boot continue. */
        if (result != ZOIB_OK && result != ZOIB_ENOENT) {
            end_read(result);
        } else if (resume.copy == 0) {
            resume.copy = 1;
            resume.valid = 0;
            resume.phase = OPEN;
        } else {
            end_read(ZOIB_OK);
        }
        return;
    }

    if (!resume.verifying && result == ZOIB_OK && resume.valid) {
        /* Closing commits the write through stock. Confirm that a fresh
         * open can find and read this copy before acknowledging the save. */
        resume.verifying = 1;
        resume.valid = 0;
        resume.phase = OPEN;
        return;
    }

    resume.verifying = 0;
    resume.phase = IDLE;
    if (result == ZOIB_OK && resume.valid)
        remember_record(&resume.saved);
    else {
        if (result == ZOIB_OK)
            result = ZOIB_EIO;
        invalidate_journal(result);
    }
    finish_toggle(result);
}

static void start_io(zoib_result result, enum phase wait)
{
    if (result == ZOIB_OK)
        resume.phase = wait;
    else if (resume.phase == OPEN && resume.boot_pending &&
             (result == ZOIB_ENOTREADY || result == ZOIB_ESTALE))
        return;
    else if (result != ZOIB_EBUSY ||
             (resume.phase == OPEN &&
              (resume.toggle ? load_sched->now() >= resume.menu_deadline : !resume.boot_pending)))
        end_io(result);
}

static void poll_io(void)
{
    unsigned count;
    int done;
    zoib_result result = zsd_poll(&resume, &count, &done);

    if (result != ZOIB_OK) {
        end_io(result);
        return;
    }
    if (!done)
        return;

    switch (resume.phase) {
    case OPEN_WAIT:
        resume.phase = (!resume.reading && !resume.verifying) || count == RECORD_SIZE ?
                       TRANSFER : CLOSE;
        break;
    case TRANSFER_WAIT:
        resume.valid = count == RECORD_SIZE && (!resume.reading || valid_record(resume.record));
        if (resume.verifying) {
            for (unsigned i = 0; i < RECORD_SIZE; ++i)
                resume.valid &= resume.record[i] == resume.readback[i];
        }
        resume.phase = CLOSE;
        break;
    case CLOSE_WAIT:
        end_io(ZOIB_OK);
        break;
    default:
        break;
    }
}

static void advance(struct zsched_work *item)
{
    (void)item;
    uint64_t now = load_sched->now();

    if (resume.boot_pending && !resume.boot_deadline)
        resume.boot_deadline = now + zsched_ms(BOOT_MS);
    if (resume.boot_deadline && now >= resume.boot_deadline) {
        if (resume.boot_pending)
            select_start(resume.start_slot);
        /* No handle is held in OPEN. Any accepted operation still needs
         * to be polled through close before releasing our SD owner. */
        if (resume.phase == OPEN) {
            end_read(ZOIB_ETIMEDOUT);
            schedule_idle();
            return;
        }
    }

    if (resume.phase == IDLE && resume.recoverable && resume.retries < MAX_RETRIES) {
        ++resume.retries;
        if (!fw_sd_volume) {
            schedule_idle();
            return;
        }
        begin_read();
    }

    if (resume.phase == IDLE && needs_save()) {
        if (now < resume.write_after || fw_load_state) {
            schedule(now < resume.write_after ? resume.write_after : now + zsched_ms(SETTLE_MS));
            return;
        }
        begin_write(resume.last_slot);
    }

    switch (resume.phase) {
    case PREPARE: {
        zoib_result result = zsd_prepare(&resume);
        if (result == ZOIB_OK) {
            begin_read();
        } else if (result != ZOIB_EBUSY || now >= resume.menu_deadline) {
            end_read(result);
        }
        break;
    }
    case OPEN:
        if (fw_sd_volume != resume.volume) {
            end_io(ZOIB_ENOTREADY);
            break;
        }
        start_io(zsd_open(&resume, names[resume.copy],
                          resume.reading || resume.verifying ? ZSD_FS_READ : ZSD_FS_TRUNCATE),
                 OPEN_WAIT);
        break;
    case TRANSFER:
        if (resume.reading || resume.verifying)
            start_io(zsd_read(&resume, 0, resume.verifying ? resume.readback : resume.record,
                              RECORD_SIZE), TRANSFER_WAIT);
        else
            start_io(zsd_write(&resume, resume.record, RECORD_SIZE), TRANSFER_WAIT);
        break;
    case CLOSE:
        start_io(zsd_close(&resume), CLOSE_WAIT);
        break;
    case OPEN_WAIT:
    case TRANSFER_WAIT:
    case CLOSE_WAIT:
        poll_io();
        break;
    case IDLE:
        return;
    }

    if (resume.phase != IDLE)
        schedule(0);
    else
        schedule_idle();
}
