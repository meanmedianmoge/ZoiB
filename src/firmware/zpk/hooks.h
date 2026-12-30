/* Runtime hooks on aligned Blackfin instructions, from checked ZPK records. */
#ifndef ZOIB_HOOKS_H
#define ZOIB_HOOKS_H

#include "zpk/zpk.h"

/* Native pointers need not fit in a Blackfin address or an unsigned long. */
typedef uintptr_t address_t;

/* The caller keeps the original records unchanged through publication. */
struct zoib_hooks {
    const uint8_t *records;
    uint32_t base;
    unsigned count;
#ifdef ZOIB_HOST
    int (*host_commit)(void);
    volatile uint32_t *host_callback;
    volatile uint32_t *host_code; /* optional backing: address A at [A / 4] */
#endif
};

struct zoib_hook {
    uint32_t address;
    address_t site; /* separate backing in native tests */
    uint32_t expected[3];
    uint32_t tag;
    unsigned span;
    uint32_t replacement;
};

static inline int zpk_conditional(uint32_t tag)
{
    return tag >= ZPK_JUMP_IF && tag < ZPK_TRY16;
}

static inline int zpk_literal(uint32_t tag)
{
    return tag == ZPK_WORD32 || tag == ZPK_WORD16 || tag == ZPK_TRY16;
}

int zoib_hook_valid(const struct zoib_hook *h, uint32_t previous_end);
int zoib_hooks_locked_init(const struct zoib_hooks *hooks);
/* Only after the final guard check under the same IRQ mask. */
void zoib_hooks_commit_locked(const struct zoib_hooks *hooks,
                              void (*sync_code)(uint32_t, unsigned));

/* Zero means the destination is not directly encodable. */
enum zoib_branch { ZOIB_JUMP = 0xe200, ZOIB_CALL = 0xe300 };
uint32_t zoib_branch(enum zoib_branch op, uint32_t address, uint32_t target);

/* Decode one record within a checked extent. No live code is read. */
void zoib_hook_at(const struct zoib_hooks *hooks, unsigned index, struct zoib_hook *out);

/* Check the live guards of a structurally checked, nonempty view. The
 * caller owns the IRQ mask so interface publication can commit in the same
 * section. Both return ZOIB_EGUARD on refusal. apply_locked requires a
 * sync callback and rechecks all guards before making any store. */
zoib_result zoib_hooks_check(const struct zoib_hooks *hooks);
zoib_result zoib_hooks_apply_locked(const struct zoib_hooks *hooks,
                                    void (*sync_code)(uint32_t, unsigned));

#endif
