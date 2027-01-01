/* Adapted from zevv/ZoiB 8991474 for the standalone C firmware. */
#include "zoia.h"
#include "zclear.h"
#include "zfix.h"
#include "zpackage.h"

ZOIB_QUALITY(ZOIB_UGLY);
const struct zoib_ZCLEAR_v1 *clear_events ZOIB_IMPORTS;

/* Native 5.41 group and cable prefix. Never retain list nodes or wires. */
struct group { zjack_t *dst; zlist_t *sources; };
struct wire { zjack_t *src, *dst; int32_t target; volatile int32_t current; };
union step {
    struct { zjack_t *dst; uint16_t count, type; } out;
    struct { zjack_t *src; int32_t gain; } in;
};
#ifndef ZOIB_HOST
_Static_assert(sizeof(union step) == 8, "plan stride");
#endif

enum { capacity = 1024 };
static const unsigned bypass = ~0u, building = ~1u;
static union step plan[capacity];
static unsigned generation;
volatile unsigned plan_size;

/* Only stable endpoints survive the foreground tick. Preserve native order.
 * Zero requests another attempt once stock has advanced the gain ramps. */
static unsigned compile(zlist_t *head)
{
    unsigned n = 0;
    for (; head; head = head->next) {
        const struct group *g = head->item;
        if (n == capacity || !g || !g->dst || !g->sources || g->dst->type > ZJACK_AUDIO ||
            (g->dst->type == ZJACK_AUDIO && !g->dst->buf))
            return bypass;
        union step *out = &plan[n++];
        out->out.dst = g->dst;
        out->out.type = g->dst->type;
        out->out.count = 0;
        for (zlist_t *p = g->sources; p; p = p->next) {
            const struct wire *w = p->item;
            if (n == capacity || !w || !w->src || w->dst != g->dst ||
                w->src->type != g->dst->type || (w->src->type == ZJACK_AUDIO && !w->src->buf))
                return bypass;
            if (w->target < 0) return bypass;
            if (!w->target || w->current != w->target) return 0;
            plan[n].in.src = w->src;
            plan[n++].in.gain = w->target;
            ++out->out.count;
        }
    }
    return n ? n : bypass;
}

static inline int32_t scale(int32_t x, int32_t gain)
{
#ifdef ZOIB_HOST
    return zf_mul_trn(x, gain);
#else
    /* Gains are positive, excluding the signed high-part overflow in zfix.h. */
    return __builtin_bfin_mult_fr1x32x32(x, gain);
#endif
}

static void audio(zjack_t *dst, const union step *p, const union step *end)
{
    int32_t *y = dst->buf;
    int first = 1;
    for (; p != end; ++p) {
        zjack_t *src = p->in.src;
        int32_t gain = p->in.gain;
        if (!src->u04 || !dst->u04) continue;
        const int32_t *x = src->buf;
        if (first && p + 1 == end) {
            if (gain == 0x20000000) {
                for (unsigned i = 0; i < ZOIA_BLOCK; ++i) y[i] = x[i] & ~3;
            } else {
                for (unsigned i = 0; i < ZOIA_BLOCK; ++i) y[i] = zf_shl(scale(x[i], gain), 2);
            }
            return;
        }
        if (gain == 0x20000000) {
            if (first) {
                for (unsigned i = 0; i < ZOIA_BLOCK; ++i) y[i] = x[i] >> 2;
            } else {
                for (unsigned i = 0; i < ZOIA_BLOCK; ++i) y[i] = zf_add(y[i], x[i] >> 2);
            }
        } else if (first) {
            for (unsigned i = 0; i < ZOIA_BLOCK; ++i) y[i] = scale(x[i], gain);
        } else {
            for (unsigned i = 0; i < ZOIA_BLOCK; ++i) y[i] = zf_add(y[i], scale(x[i], gain));
        }
        first = 0;
    }
    if (first) {
        for (unsigned i = 0; i < ZOIA_BLOCK; ++i) y[i] = 0;
    } else {
        for (unsigned i = 0; i < ZOIA_BLOCK; ++i) y[i] = zf_shl(y[i], 2);
    }
}

static void execute(unsigned n)
{
    for (const union step *p = plan; p != plan + n;) {
        zjack_t *dst = p->out.dst;
        unsigned count = p->out.count, type = p->out.type;
        ++p;
        const union step *end = p + count;
        if (type == ZJACK_AUDIO) {
            audio(dst, p, end);
        } else {
            int32_t sum = 0;
            if (dst->u04) {
                for (; p != end; ++p) {
                    zjack_t *src = p->in.src;
                    int32_t gain = p->in.gain;
                    if (src->u04) sum = zf_add(sum, scale(src->cv, gain));
                }
            }
            dst->cv = zf_shl(sum, 2);
        }
        p = end;
    }
}

/* The ZBASE generation covers whole-patch teardown even if the allocator
 * immediately reuses every jack address. Never consume a partially built list. */
static unsigned ready(unsigned now)
{
    unsigned n = plan_size;
    return now == generation && n <= capacity ? n : 0;
}

static unsigned last;
static int due(unsigned now, unsigned ticks)
{
    if (generation != now) plan_size = 0;
    if (plan_size || ticks - last < 16000000u) return 0;
    last = ticks;
    return 1;
}

static void publish(unsigned before, unsigned after, unsigned n)
{
    if (plan_size != building || before != after) {
        plan_size = 0;
        return;
    }
    generation = before;
    __asm__ volatile("" ::: "memory");
    plan_size = n;
}

static uint32_t steps(void)
{
    return ready(clear_events->generation());
}
#ifndef ZOIB_HOST
ZMETRIC_FN(steps, steps);
#endif

static void mix(zlist_t **groups);
ZHOOK_ENTRY(fw_cable_pass, mix);
static void mix(zlist_t **groups)
{
    unsigned n = steps();
    if (n) execute(n);
    else fw_cable_pass_orig(groups);
}

#ifndef ZOIB_HOST
static int maintain(zlist_t **groups);
ZHOOK_ENTRY(fw_cable_maintain, maintain);
static int maintain(zlist_t **groups)
{
    int removed = fw_cable_maintain_orig(groups);
    if (removed) plan_size = 0;
    unsigned ticks;
    __asm__ volatile("%0 = CYCLES;" : "=d"(ticks));
    unsigned before = clear_events->generation();
    if (due(before, ticks) && !fw_load_state && !fw_graph_busy() && !fw_edit_active()) {
        plan_size = building;
        unsigned n = compile(*groups);
        unsigned mask;
        __asm__ volatile("cli %0;" : "=d"(mask) : : "memory");
        publish(before, clear_events->generation(), n);
        __asm__ volatile("sti %0;" : : "d"(mask) : "memory");
    }
    return removed;
}
#endif

/* Invalidate before publication, ramp initiation or reclamation. */
static void insert(void *w);
ZHOOK_ENTRY(fw_insert_wire, insert);
static void insert(void *w) { plan_size = 0; fw_insert_wire_orig(w); }

static void strength(void *w, unsigned value);
ZHOOK_ENTRY(fw_set_strength, strength);
static void strength(void *w, unsigned value) { plan_size = 0; fw_set_strength_orig(w, value); }

static void erase(zjack_t *j);
ZHOOK_ENTRY(fw_jack_delete, erase);
static void erase(zjack_t *j) { plan_size = 0; fw_jack_delete_orig(j); }

#ifndef ZOIB_HOST
// fw_disconnect has a parallel load at +8, not the standard ENTRY prologue.
// R0 is the only argument. Stock overwrites R1 and P2 before reading them.
extern char disconnect_entry[];
__asm__(
    "    .text\n"
    "    .align 4\n"
    "    .global _disconnect_entry\n"
    "_disconnect_entry:\n"
    "    P1.L = _plan_size; P1.H = _plan_size;\n"
    "    R1 = 0; [P1] = R1;\n"
    "    P2.L = _fw_disconnect + 4; P2.H = _fw_disconnect + 4;\n"
    "    P1.L = _fw_stack_limit; JUMP (P2);\n"
    );
ZHOOK_JUMP(fw_disconnect, disconnect_entry);
#endif
