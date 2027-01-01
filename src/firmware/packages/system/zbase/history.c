/* Live writers own the list nodes, sample rings and both cursor snapshots. */
#include "zbase_private.h"
#include "zhistory.h"

static struct zhistory_writer *writers;
static unsigned last_owner;

/* Foreground edits, single-core graph ISR readers. Publish a fully built
 * node in one aligned store; unlink before the vendor frees its state. */
static void link_writer(struct zhistory_writer **link, struct zhistory_writer *w)
{
    __asm__ volatile("" ::: "memory");
    *(struct zhistory_writer *volatile *)link = w;
    __asm__ volatile("" ::: "memory");
}

zoib_result zhistory_attach(struct zhistory_writer *w, const int32_t *audio, unsigned capacity)
{
    if (!w || !audio || !capacity || capacity % ZOIA_BLOCK) return ZOIB_EINVAL;
    if (w->slots[0].view.owner) return ZOIB_EBUSY;
    if (last_owner == 0xffffffffu) return ZOIB_ELIMIT;
    ++last_owner;
    for (unsigned i = 0; i < 2; ++i) {
        struct zhistory_publication *slot = &w->slots[i];
        slot->block = (struct ztime_block){0};
        slot->view.audio = audio;
        slot->view.capacity = capacity;
        slot->view.owner = last_owner;
    }
    w->next = writers;
    link_writer(&writers, w);
    return ZOIB_OK;
}

void zhistory_detach(struct zhistory_writer *w)
{
    for (struct zhistory_writer **p = &writers; *p; p = &(*p)->next) {
        if (*p != w) continue;
        link_writer(p, w->next);
        w->slots[0].view.owner = 0;
        return;
    }
}

void zhistory_publish(struct zhistory_writer *w, unsigned id, unsigned next, unsigned valid)
{
    struct ztime_block block = zbase_time_block(0);
    struct zhistory_publication *slot = &w->slots[block.lo & 1];
    slot->id = id;
    slot->view.next = next;
    slot->view.valid = valid;
    slot->block = block;
}

const struct zhistory_view *zhistory_read(unsigned id)
{
    struct ztime_block prev = zbase_time_block(1);
    if (!(prev.lo | prev.hi)) return 0;
    const struct zhistory_view *match = 0;
    for (struct zhistory_writer *w = writers; w; w = w->next) {
        const struct zhistory_publication *slot = &w->slots[prev.lo & 1];
        if (slot->id != id || !ztime_equal(slot->block, prev)) continue;
        if (match) return 0;
        match = &slot->view;
    }
    return match;
}
