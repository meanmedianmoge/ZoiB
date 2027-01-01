/* Drive the actual CLI poll with deterministic snapshots. Use the knob
 * reading as a stand-in for the SDK fingerprint in this single-value model. */
#include <assert.h>
#include "../src/host/zoib/session.c"

static unsigned downloads, sample, slot = 63, switch_slot;

zoib_result zoib_patch_observe(zoib_patch *p, struct zoib_observation *o)
{
    (void)p;
    *o = (struct zoib_observation){.revision = 1, .slot = slot, .values = 10};
    return ZOIB_OK;
}

zoib_result zoib_patch_graph(zoib_patch *p, zoib_graph_fn visit, void *ctx)
{
    (void)p;
    return visit(ctx, &(struct zoib_graph){.revision = 1});
}

zoib_result zoib_patch_params_with_hash(zoib_patch *p, zoib_param_fn visit, void *ctx, uint32_t *hash)
{
    (void)p;
    ++downloads;
    if (switch_slot) slot = 62;
    *hash = sample;
    return visit(ctx, &(struct zoib_parameter){.value = sample});
}

int main(void)
{
    struct editor e = {0};
    sample = 20;
    assert(!observe(&e, 0) && e.params.items[0].value == 20);
    sample = 10;
    assert(!observe(&e, 0) && e.params.items[0].value == 10 && downloads == 2);
    assert(!observe(&e, 0) && downloads == 2);
    switch_slot = 1;
    sample = 30;
    assert(!observe(&e, 1) && e.busy && e.params.items[0].value == 10);
    switch_slot = 0;
    sample = 10;
    assert(!observe(&e, 0) && !e.busy && e.observed.slot == 62 && downloads == 4);
    release(&e.graph);
    free(e.params.items);
}
