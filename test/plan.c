/* Fixed-size native fixtures. No target hooks or real clock. */
#include <assert.h>
#include "zoia.h"
#define ZHOOK_ENTRY(site, handler)
static unsigned clears, stock, edits;
static unsigned epoch(void) { return clears; }
static void fw_cable_pass_orig(zlist_t **groups) { assert(groups); ++stock; }
static void fw_insert_wire_orig(void *);
static void fw_set_strength_orig(void *, unsigned);
static void fw_jack_delete_orig(zjack_t *);
#include "../src/firmware/packages/system/plan/plan.c"

static void fw_insert_wire_orig(void *w) { assert(w && !steps()); ++edits; }
static void fw_set_strength_orig(void *w, unsigned v) { assert(w && v == 17 && !steps()); ++edits; }
static void fw_jack_delete_orig(zjack_t *jack) { assert(jack && !steps()); ++edits; }

int main(void)
{
    static const struct zoib_ZCLEAR_v1 events = {epoch};
    clear_events = &events;
    enum { unity = 0x20000000, interval = 16000000 };
    int32_t x[ZOIA_BLOCK], y[ZOIA_BLOCK], z[ZOIA_BLOCK];
    zjack_t a = {.u04 = 1, .type = ZJACK_AUDIO, .buf = x};
    zjack_t b = {.u04 = 1, .type = ZJACK_AUDIO, .buf = y};
    zjack_t dst = {.u04 = 1, .type = ZJACK_AUDIO, .buf = z};
    struct wire w = {&a, &dst, unity, unity}, v = {&b, &dst, unity/2, unity/2};
    zlist_t one = {&w, NULL}, two = {&v, NULL};
    struct group g = {&dst, &one};
    zlist_t head = {&g, NULL};

    zlist_t *groups = &head;
    mix(&groups);
    assert(stock == 1 && !steps());
    assert(!due(0, interval - 1) && due(0, interval));
    plan_size = building;
    assert(!ready(0));
    publish(0, 0, compile(&head));
    assert(ready(0) == 2);
    for (unsigned i = 0; i < ZOIA_BLOCK; ++i) {
        x[i] = (int)i - 31;
        y[i] = 19 - (int)i;
    }
    mix(&groups);
    assert(stock == 1 && steps() == 2);
    for (unsigned i = 0; i < ZOIA_BLOCK; ++i) assert(z[i] == (x[i] & ~3));

    /* Clear without a wire removal, then invalidate during each build phase. */
    ++clears;
    mix(&groups);
    assert(stock == 2 && !steps() && due(1, 2 * interval));
    plan_size = building;
    publish(1, 2, compile(&head));
    assert(!ready(2));
    plan_size = 0;
    publish(2, 2, 2);
    assert(!ready(2));
    last = ~0u - interval + 1;
    assert(due(2, 0));

    one.next = &two;
    v.current = 1;
    assert(!compile(&head));
    v.current = v.target = 0;
    assert(!compile(&head));
    v.current = v.target = unity/2;
    plan_size = building;
    publish(2, 2, compile(&head));
    assert(ready(2) == 3);
    execute(3);
    for (unsigned i = 0; i < ZOIA_BLOCK; ++i)
        assert(z[i] == 4 * ((x[i] >> 2) + (y[i] >> 3)));
    a.u04 = 0;
    execute(3);
    for (unsigned i = 0; i < ZOIA_BLOCK; ++i) assert(z[i] == 4 * (y[i] >> 3));
    dst.u04 = 0;
    execute(3);
    for (unsigned i = 0; i < ZOIA_BLOCK; ++i) assert(!z[i]);

    a.u04 = dst.u04 = 1;
    a.type = b.type = dst.type = ZJACK_CV;
    a.cv = INT32_MIN;
    b.cv = INT32_MAX;
    v.current = v.target = unity;
    /* Five positive sources saturate before the four negative ones. */
    zlist_t nodes[capacity];
    for (unsigned i = 0; i < capacity; ++i)
        nodes[i] = (zlist_t){i < 5 ? &v : &w, nodes + i + 1};
    nodes[8].next = NULL;
    g.sources = nodes;
    assert(compile(&head) == 10);
    execute(10);
    assert(dst.cv == -4);
    for (int i = 0; i < 9; ++i) nodes[i].item = i < 4 ? &w : &v;
    execute(compile(&head));
    assert(dst.cv == INT32_MAX - 19);
    nodes[8].next = nodes + 9;
    nodes[capacity - 2].next = NULL;
    assert(compile(&head) == capacity);
    nodes[capacity - 2].next = nodes + capacity - 1;
    nodes[capacity - 1].next = NULL;
    assert(compile(&head) == bypass);
    plan_size = bypass;
    assert(!ready(2) && !due(2, interval));
    assert(due(3, interval));
    g.sources = &one;
    b.type = ZJACK_AUDIO;
    assert(compile(&head) == bypass);
    one.next = NULL;
    assert(compile(&head) == 2);
    generation = clears;
    plan_size = 2;
    insert(&w);
    assert(!steps());
    plan_size = 2;
    strength(&w, 17);
    assert(!steps());
    plan_size = 2;
    erase(&a);
    assert(edits == 3 && !steps());
    mix(&groups);
    assert(stock == 3);
}
