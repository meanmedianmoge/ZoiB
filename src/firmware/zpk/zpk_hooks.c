/*
 * ZPK hook preflight. Packages describe original sites and local TEXT
 * offsets. Validate the entire checked range without touching live code.
 */

#include "load.h"

static int trampoline(const uint8_t *p, uint32_t site)
{
    /* Load P2 with site+8, restore the two stack-limit loads, JUMP (P2). */
    const uint32_t resume = site + 8;
    return zpk_word(p) == ((resume << 16) | 0xe10a) &&
           zpk_word(p + 4) == ((resume & 0xffff0000) | 0xe14a) &&
           zpk_word(p + 8) == ZPK_ENTRY_OLD0 && zpk_word(p + 12) == ZPK_ENTRY_OLD1 &&
           p[16] == 0x52 && !p[17];
}

zoib_result zpk_plan_hooks(const uint8_t *fixups, const struct zoib_hooks *hooks, unsigned text)
{
    const uint8_t *r = hooks->records;
    const uint8_t *body = r + hooks->count * ZPK_HOOK_SIZE;
    uint32_t end = ZPK_CODE_START;

    for (unsigned i = 0; r != body; ++i, r += ZPK_HOOK_SIZE) {
        struct zoib_hook h;
        zoib_hook_at(hooks, i, &h);
        if (!zoib_hook_valid(&h, end)) return ZOIB_EBADMSG;
        end = h.address + h.span;
        if (zpk_literal(h.tag)) continue;

        unsigned handler = zpk_word(r + 8);
        if ((handler & 1) || handler >= text || text - handler < 2) return ZOIB_EBADMSG;
        if (zpk_conditional(h.tag)) {
            unsigned pred = h.tag - ZPK_JUMP_IF;
            if ((pred & 1) || pred >= text || text - pred < 2) return ZOIB_EBADMSG;
        }
        if (h.tag < ZPK_JUMP_IF) {
            unsigned orig = h.tag;
            /* P1 = [P1]; P2 = imm7 (X). Only the signed immediate varies. */
            if ((h.expected[2] & 0xfc07ffff) != 0x6802ac09 || (orig & 1) || orig > text ||
                text - orig < ZPK_TRAMP_SIZE || !trampoline(body + orig, h.address)) {
                return ZOIB_EBADMSG;
            }

            /* No handler may start inside a trampoline. No other trampoline
             * or relocation may rewrite any part of the verified sequence. */
            unsigned limit = orig + ZPK_TRAMP_SIZE;
            for (const uint8_t *p = hooks->records; p != body; p += ZPK_HOOK_SIZE) {
                unsigned entry = zpk_word(p + 8);
                unsigned other = zpk_word(p + 12);
                if (zpk_literal(other)) continue;
                unsigned pred = other - ZPK_JUMP_IF;

                if ((orig <= entry && entry < limit) ||
                    (zpk_conditional(other) && orig <= pred && pred < limit) ||
                    (p < r && other < limit && (orig <= other || orig - other < ZPK_TRAMP_SIZE))) {
                    return ZOIB_EBADMSG;
                }
            }

            for (const uint8_t *f = fixups; f != hooks->records; f += ZPK_RECORD) {
                unsigned start = zpk_word(f + 4) - (zpk_word(f) == ZPK_ABS32 ? 0 : 2);

                if (start >= limit) {
                    break;
                }
                if (orig < start + 4) {
                    return ZOIB_EBADMSG;
                }
            }
        }
    }

    return ZOIB_OK;
}
