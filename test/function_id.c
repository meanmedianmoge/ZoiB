/* Run from the ZoiB root. No pedal, SD card or firmware build required.
 * cc -std=c11 -DZOIB_HOST -Isrc/firmware/include -Isrc/firmware/native \
 *    -Isrc/firmware/lib -Isrc/shared test/function_id.c src/firmware/native/firmware.c \
 *    src/firmware/packages/system/zbase/proxy.c src/firmware/boot/zgraph.c \
 *    -lm -o /tmp/zoib-function-id-test \
 *    && /tmp/zoib-function-id-test
 */
#if !defined(ZOIB_HOST) || defined(NDEBUG)
#error This test requires the native host with assertions enabled.
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "zoia.h"
#include "zbase_private.h"
#include "../src/firmware/boot/zgraph.h"

#ifdef __APPLE__
#undef ZMOD_SECTION
#define ZMOD_SECTION "__DATA,zmods"
#endif
#include "../src/firmware/packages/module/slope/slope.c"

static unsigned calls;

static void substitute_process(zinst_t *inst)
{
    (void)inst;
    ++calls;
}

/* Only the eight saved option bytes reach the proxy, including FID 15. */
static void load(const struct zmod *expected, unsigned substitute_calls)
{
    const uint8_t saved[ZOIA_NOPTS] = {0, 1, 1, 0, 0, 0, 0, 15};
    zinst_t inst = {.desc = zmod_proxy_desc()};
    calls = 0;
    int count = inst.desc->init(&inst, saved);
    assert(!memcmp(inst.opt, saved, sizeof saved));
    if (expected) {
        assert(inst.desc == &expected->vdesc);
        assert(count == (int)expected->njacks);
    } else {
        assert(count == 1 && !strcmp(inst.desc->name, "unknown fn"));
    }
    inst.desc->process(&inst);
    assert(!zmod_bad_blocks && calls == substitute_calls);
    printf("FID %u -> %s, substitute calls %u\n", saved[ZMOD_ID_BYTE], inst.desc->name, calls);

    while (inst.jacks) {
        zlist_t *node = inst.jacks;
        inst.jacks = node->next;
        fw_jack_free(node->item);
        fw_free(node);
    }
    zmod_free(&inst);
    fw_free(inst.state);
}

static zoib_result register_ready(void *fake, struct zgraph_node *node)
{
    const struct zmod *module = !memcmp(node->file.name, "SLOPE", 6)
        ? &zmod_rec_slope_filter : fake;
    return zmod_register(module, NULL);
}

static void boot_both(struct zreg *registry, struct zmod *fake, unsigned fake_index,
                      const char *fake_name, int fake_first)
{
    /* Both packages become ready when ZBase provides ZMOD. */
    struct zgraph_node nodes[2] = {0};
    unsigned real_index = 1 - fake_index;
    memcpy(nodes[fake_index].file.name, fake_name, strlen(fake_name));
    memcpy(nodes[real_index].file.name, "SLOPE", 5);
    nodes[0].result = nodes[1].result = ZGRAPH_PENDING;
    assert(!registry->live);
    *registry = (struct zreg){.version = ZREG_VERSION};
    unsigned loaded;
    assert(zgraph_run(nodes, 2, register_ready, fake, &loaded) == ZOIB_OK);
    unsigned winner = fake_first ? fake_index : real_index;
    assert(loaded == 1 && nodes[winner].result == ZGRAPH_LOADED);
    assert(nodes[1 - winner].result == ZGRAPH_LOAD_FAILED);
    assert(nodes[1 - winner].detail == ZOIB_EBUSY);
    printf("%s and SLOPE, fake at index %u: ", fake_name, fake_index);
    load(fake_first ? fake : &zmod_rec_slope_filter, fake_first);
}

int main(void)
{
    static struct zreg registry;
    const struct zmod *slope = &zmod_rec_slope_filter;
    struct zmod other = *slope;
    other.vdesc.name = "Fake Slope";
    other.callbacks.process = substitute_process;

    assert(zbase_init(&registry) == ZOIB_OK);
    load(NULL, 0);
    assert(zmod_register(slope, NULL) == ZOIB_OK);
    assert(zmod_register(&other, NULL) == ZOIB_EBUSY);
    load(slope, 0);

    /* Simulate a fresh module list while keeping ZBase's registry binding. */
    assert(!registry.live);
    registry = (struct zreg){.version = ZREG_VERSION};
    assert(zmod_register(&other, NULL) == ZOIB_OK);
    assert(zmod_register(slope, NULL) == ZOIB_EBUSY);
    load(&other, 1);

    /* The SD discovery order does not decide which package wins. */
    for (unsigned i = 0; i < 2; ++i) {
        boot_both(&registry, &other, i, "FAKESLP", 1);
        boot_both(&registry, &other, i, "ZSLOPE", 0);
    }

    /* Even the name, option table and jacks can all match. */
    assert(!registry.live);
    registry = (struct zreg){.version = ZREG_VERSION};
    other.vdesc.name = slope->vdesc.name;
    assert(zmod_register(&other, NULL) == ZOIB_OK);
    load(&other, 1);
    return 0;
}
