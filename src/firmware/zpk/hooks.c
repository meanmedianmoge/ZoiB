/* Check the original Blackfin instructions before patching any hook site. */

#include "load.h"

uint32_t zoib_branch(enum zoib_branch op, uint32_t address, uint32_t target)
{
    /* Signed 24-bit displacement in halfwords. Use the actual direction
     * so an address-space wrap cannot masquerade as a short jump. */
    uint32_t d = target - address;
    if ((op != ZOIB_JUMP && op != ZOIB_CALL) || (address & 3) || (target & 1) ||
        (target >= address ? d >= (1u << 24) : d < -(1u << 24))) {
        return 0;
    }

    return (d << 15) | op | ((d >> 17) & 0xff);
}

void zoib_hook_at(const struct zoib_hooks *hooks, unsigned index, struct zoib_hook *out)
{
    const uint8_t *r = hooks->records + index * ZPK_HOOK_SIZE;
    uint32_t address = zpk_word(r);
    uint32_t guard = zpk_word(r + 4);
    uint32_t value = zpk_word(r + 8);
    uint32_t tag = zpk_word(r + 12);
    out->tag = tag;
    out->address = address;
    out->site = address;
#ifdef ZOIB_HOST
    if (tag == ZPK_POINTER) out->site = (address_t)hooks->host_callback;
    else if (hooks->host_code) out->site += (address_t)hooks->host_code;
#endif
    out->span = tag < ZPK_JUMP_IF ? 12 : (tag == ZPK_WORD16 || tag == ZPK_TRY16) ? 2 : 4;
    out->expected[0] = guard;
    if (zpk_literal(tag)) {
        out->replacement = value;
        return;
    }

    uint32_t target = hooks->base + value;
    out->replacement = 0;
    if (target < hooks->base) return;
    if (tag == ZPK_POINTER) {
        out->replacement = target;
    } else if (tag == ZPK_NO_TRAMP) {
        if (guard < ZPK_CODE_START || guard >= ZPK_CODE_END) return;
        out->expected[0] = zoib_branch(ZOIB_CALL, address, guard);
        out->replacement = zoib_branch(ZOIB_CALL, address, target);
    } else {
        if (tag < ZPK_JUMP_IF) {
            out->expected[0] = ZPK_ENTRY_OLD0;
            out->expected[1] = ZPK_ENTRY_OLD1;
            out->expected[2] = guard;
        }
        out->replacement = zoib_branch(ZOIB_JUMP, address, target);
    }
}

int zoib_hook_valid(const struct zoib_hook *h, uint32_t previous_end)
{
    if (h->address < previous_end || (h->address & (h->span == 2 ? 1 : 3)) ||
        h->replacement == h->expected[0]) return 0;
    if (h->tag == ZPK_POINTER) {
        /* Only the single documented firmware callback can be redirected. */
        return h->address == FW_CALLBACK_SLOT && h->expected[0] == FW_CALLBACK_ORIG &&
               h->replacement && !(h->replacement & 1);
    }
    if (h->address > ZPK_CODE_END - h->span) return 0;
    if (zpk_literal(h->tag))
        return h->span == 4 || !((h->expected[0] | h->replacement) >> 16);
    return h->expected[0] && h->replacement;
}

static int matches(const struct zoib_hook *h)
{
    if (h->span == 2) return *(volatile uint16_t *)h->site == h->expected[0];
    volatile uint32_t *p = (volatile uint32_t *)h->site;
    return p[0] == h->expected[0] &&
           (h->span == 4 || (p[1] == h->expected[1] && p[2] == h->expected[2]));
}

int zoib_hooks_locked_init(const struct zoib_hooks *hooks)
{
    for (unsigned i = 0; i < hooks->count; ++i) {
        const uint8_t *r = hooks->records + i * ZPK_HOOK_SIZE;
        uint32_t tag = zpk_word(r + 12), site = zpk_word(r);
        if ((site == FW_SITE_GRAPH_TICK && tag < ZPK_JUMP_IF) ||
            (site == FW_SITE_POWF && tag == ZPK_JUMP) ||
            (site == FW_SITE_HEAP_FULL && zpk_conditional(tag))) return 1;
    }
    return 0;
}

zoib_result zoib_hooks_check(const struct zoib_hooks *hooks)
{
    if (!hooks || !hooks->count || !hooks->records) return ZOIB_EGUARD;
    uint32_t end = ZPK_CODE_START;
    for (unsigned i = 0; i < hooks->count; ++i) {
        struct zoib_hook h;
        zoib_hook_at(hooks, i, &h);
        if (!zoib_hook_valid(&h, end) || !h.site || (h.tag != ZPK_TRY16 && !matches(&h)))
            return ZOIB_EGUARD;
#ifdef ZOIB_HOST
        if (zpk_conditional(h.tag) && !hooks->host_commit) return ZOIB_EGUARD;
#endif
        end = h.address + h.span;
    }
    return ZOIB_OK;
}

/* Sorted sites, applied in reverse. The POWF reset pointer precedes its
 * jump. The SRAM heap decision precedes the lower-address jack instruction. */
ZOIB_ASSERT(FW_CALLBACK_SLOT >= ZPK_CODE_END && FW_SITE_HEAP_FULL > FW_SITE_JACK_BUFFER_KIND,
            hook_commit_order);

void zoib_hooks_commit_locked(const struct zoib_hooks *hooks,
                              void (*sync_code)(uint32_t, unsigned))
{
    int heaps = 0;
    for (unsigned i = hooks->count; i; --i) {
        struct zoib_hook h;
        zoib_hook_at(hooks, i - 1, &h);
        if (zpk_conditional(h.tag)) {
#ifdef ZOIB_HOST
            int (*commit)(void) = hooks->host_commit;
#else
            int (*commit)(void) = (int (*)(void))(hooks->base + (h.tag - ZPK_JUMP_IF));
#endif
            if (!commit()) continue;
            if (h.address == FW_SITE_HEAP_FULL) heaps = 1;
        }
        if (h.span == 2) {
            if (h.tag == ZPK_TRY16 && (!matches(&h) ||
                (h.address == FW_SITE_JACK_BUFFER_KIND && !heaps))) continue;
            *(volatile uint16_t *)h.site = (uint16_t)h.replacement;
        } else {
            *(volatile uint32_t *)h.site = h.replacement;
        }
        if (h.tag != ZPK_POINTER) sync_code(h.address, h.span == 2 ? 2 : 4);
    }
}

zoib_result zoib_hooks_apply_locked(const struct zoib_hooks *hooks,
                                    void (*sync_code)(uint32_t, unsigned))
{
    if (!sync_code || zoib_hooks_check(hooks) != ZOIB_OK) return ZOIB_EGUARD;
    zoib_hooks_commit_locked(hooks, sync_code);
    return ZOIB_OK;
}
