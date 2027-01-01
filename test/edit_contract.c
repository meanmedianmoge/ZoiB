/* Exercise each vector via the SDK loopback and directly on the service.
 * Only the stock panel, module list and cable operations are simulated. */
#include "test.h"
#include "fake/loopback.h"
#include "stock/patch.h"
#include "zpackage.h"
#undef ZOIB_IMPORTS
#define ZOIB_IMPORTS
#undef ZOIB_EXPORTS
#define ZOIB_EXPORTS
#define ZHOOK_ENTRY(site, hook)
#include "../src/firmware/packages/service/patchmid/patch.c"
#include "../src/firmware/packages/service/patchmid/edit.c"
#include "../src/firmware/packages/service/patchmid/wires.c"
#include "fake/patchmid.h"

static struct loopback bus;
static zoib_session *session;
static zoib_patch *patch;
static zinst_t source;
static zjack_t output;
static zlist_t slots[4], source_node;
static uint8_t sent[ZL_MAX_PAYLOAD];
static unsigned sent_length;

static zoib_result dispatch(unsigned service, uint8_t *p, unsigned length, unsigned *size)
{
    assert(service == ZPM_SERVICE && length <= sizeof sent);
    sent_length = length;
    memcpy(sent, p, length);
    return command(p, length, size);
}

static const struct fw_wire_graph *wire_fixture(void)
{
    static zlist_t wire_node = {.item = &connection};
    static struct wire_group group = {.wires = &wire_node};
    static zlist_t group_node = {.item = &group};
    static const struct fw_wire_graph graph = {.groups = &group_node};
    return &graph;
}

static void setup(void *ctx)
{
    (void)ctx;
    memset(&s, 0, sizeof s);
    memset(&job, 0, sizeof job);
    used = serial = undo_clears = connected = 0;
    swap_lfo_jacks = strength_writes = wire_inserts = sent_length = 0;
    fw_wire_graph = NULL;
    connection = (cable){0};
    osc = (zinst_t){.desc = &oscillator, .key = 12, .color = 1, .jacks = &jack_node};
    frequency = (zjack_t){.inst = &osc, .name = "frequency", .type = ZJACK_CV,
                          .dir = ZJACK_IN, .knob = 1234, .u04 = 1};
    jack_node = (zlist_t){.item = &frequency};
    osc_node = (zlist_t){.item = &osc};
    source = (zinst_t){.desc = &lfo, .key = 24, .color = 2, .jacks = slots};
    output = (zjack_t){.inst = &source, .name = "out", .type = ZJACK_CV, .dir = ZJACK_OUT};
    for (unsigned i = 0; i < 3; ++i) slots[i].next = &slots[i + 1];
    slots[3].item = &output;
    source_node = (zlist_t){.item = &source, .next = &osc_node};
    modules = &source_node;
    fw_show_patch(fw_current_slot(), 0);
    ops = &patch_graph_ops;
    bus = (struct loopback){.dispatch = dispatch};
    struct zoib_io io = loopback_io(&bus);
    assert(zoib_create(&io, 100, 3, &session) == ZOIB_OK);
    assert(zoib_patch_create(session, &patch) == ZOIB_OK);
}

static void teardown(void *ctx)
{
    (void)ctx;
    oscillator = (zdesc_t){.id = 14, .name = "oscillator"};
    zoib_patch_destroy(patch);
    zoib_destroy(session);
}

/* Negative means omitted. Build the service input independently of the SDK,
 * including requests that should never cross the transport boundary. */
enum { OMIT = -1 };
struct vector {
    const char *name;
    int operation, extension;
    zoib_result sdk, firmware;
};
static const struct vector cases[] = {
    {"unity by omission", ZOIB_CONNECT, OMIT, ZOIB_OK, ZOIB_OK},
    {"explicit zero", ZOIB_CONNECT, 0, ZOIB_OK, ZOIB_OK},
    {"upper limit", ZOIB_CONNECT, 11200, ZOIB_OK, ZOIB_OK},
    {"over limit", ZOIB_CONNECT, 11201, ZOIB_EINVAL, ZOIB_EINVAL},
    {"color only", ZOIB_CONFIGURE, 15, ZOIB_OK, ZOIB_OK},
    {"no options or color", ZOIB_CONFIGURE, OMIT, ZOIB_EINVAL, ZOIB_EOPTIONS},
    {"zero color, no mask", ZOIB_CONFIGURE, 0, ZOIB_EINVAL, ZOIB_EOPTIONS},
    {"invalid color", ZOIB_CONFIGURE, 16, ZOIB_EINVAL, ZOIB_EINVAL},
};

static unsigned edit_bytes(uint8_t *p, uint32_t revision, const struct vector *v)
{
    p[0] = ZPM_PROTO;
    p[1] = EDIT;
    uint8_t *args = p + 2;
    zput_le(args, revision, 4);
    unsigned extra = 0;
    if (v->operation == ZOIB_CONNECT) {
        args[4] = ZPM_CONNECT;
        args[6] = 24;
        args[7] = 3;
        args[9] = 12;
        if (v->extension != OMIT) extra = 2;
    } else {
        args[4] = ZPM_CONFIGURE;
        args[6] = 12;
        if (v->extension != OMIT) extra = 1;
    }
    if (extra) zput_le(args + ZPM_EDIT_SIZE, v->extension, extra);
    return 2 + ZPM_EDIT_SIZE + extra;
}

static zoib_result sdk_edit(uint32_t revision, const struct vector *v)
{
    struct zoib_edit e = {.revision = revision, .operation = v->operation};
    if (v->operation == ZOIB_CONNECT) {
        e.first = (struct zoib_port){0,24,3};
        e.second = (struct zoib_port){0,12,0};
        if (v->extension != OMIT) {
            struct zoib_wire wire = {e.first, e.second, v->extension};
            return zoib_patch_connect_at(patch, &wire, revision);
        }
    } else {
        e.first.key = 12;
        e.color = v->extension == OMIT ? 0 : v->extension;
        memset(e.options, 0xff, sizeof e.options); /* unmasked bytes must not travel */
    }
    return zoib_patch_edit(patch, &e);
}

static zoib_result count_param(void *ctx, const struct zoib_parameter *p)
{
    unsigned *n = ctx;
    if (!n) return ZOIB_EIO;
    if (p->address.cable != (*n == 0)) return ZOIB_EBADMSG;
    ++*n;
    return ZOIB_OK;
}

TEST snapshot_fingerprint(void)
{
    source.key = 1; /* Cable sorts before the knob but is transmitted last. */
    connection = (cable){.source = &output, .target = &frequency, .gain = 0x20000000, .strength = 10000};
    fw_wire_graph = wire_fixture();
    frequency.knob = 0x1234;
    struct zoib_observation obs;
    ASSERT_RC(ZOIB_OK, zoib_patch_observe(patch, &obs));
    ASSERT_EQ(0xd57fedfau, obs.values); /* 34 12 10 27 00 00 */
    uint32_t hash = 42;
    unsigned n = 0;
    ASSERT_RC(ZOIB_EIO, zoib_patch_params_with_hash(patch, count_param, NULL, &hash));
    ASSERT_EQ(42u, hash);
    ASSERT_RC(ZOIB_OK, zoib_patch_params_with_hash(patch, count_param, &n, &hash));
    ASSERT_EQ(obs.values, hash);
    ASSERT_EQ(2u, n);
    n = 0;
    ASSERT_RC(ZOIB_OK, zoib_patch_params(patch, count_param, &n));
    ASSERT_EQ(2u, n);
    /* A duplicate cable must reject the entire download before any visit. */
    zlist_t duplicate = {.item = &connection};
    struct wire_group *g = wire_fixture()->groups->item;
    const zlist_t *original = g->wires;
    zlist_t pair = {.item = &connection, .next = &duplicate};
    g->wires = &pair;
    hash = 42;
    ASSERT_RC(ZOIB_EBADMSG, zoib_patch_params_with_hash(patch, count_param, &n, &hash));
    ASSERT_EQ(42u, hash);
    ASSERT_EQ(2u, n);
    g->wires = original;
    modules = NULL;
    fw_wire_graph = NULL;
    ASSERT_RC(ZOIB_OK, zoib_patch_params_with_hash(patch, count_param, &n, &hash));
    ASSERT_EQ(2166136261u, hash);
    ASSERT_EQ(2u, n);
    PASS();
}

TEST edit_agreement(const struct vector *v, int direct)
{
    uint32_t revision, after;
    ASSERT_RC(ZOIB_OK, patch_graph_ops.graph(NULL, NULL, &revision));
    uint8_t bytes[ZL_MAX_PAYLOAD] = {0};
    unsigned length = edit_bytes(bytes, revision, v), size;
    if (direct) {
        zoib_result rc = command(bytes, length, &size);
        ASSERT_EQm(v->name, v->firmware, rc);
        if (rc == ZOIB_OK) ASSERT(size == 1 && bytes[0] == ZPM_DONE);
    } else {
        zoib_result rc = sdk_edit(revision, v);
        ASSERT_EQm(v->name, v->sdk, rc);
        ASSERT_EQ(v->sdk == ZOIB_EINVAL ? 0u : 1u, bus.messages);
        if (bus.messages) {
            ASSERT_EQ(length, sent_length);
            ASSERT_MEM_EQ(bytes, sent, length);
        }
    }

    int accepted = v->firmware == ZOIB_OK;
    int wire = accepted && v->operation == ZOIB_CONNECT;
    ASSERT_EQ((unsigned)accepted, undo_clears);
    ASSERT_EQ((unsigned)wire, strength_writes);
    ASSERT_EQ((unsigned)wire, wire_inserts);
    ASSERT_EQ(wire, connected);
    ASSERT_EQ(accepted && !wire ? v->extension : 1, osc.color);
    ASSERT_EQ(1234u, frequency.knob);
    const uint8_t original[8] = {0};
    ASSERT_MEM_EQ(original, osc.opt, sizeof original);
    ASSERT_RC(ZOIB_OK, patch_graph_ops.graph(NULL, NULL, &after));
    ASSERT_EQ(accepted, after != revision);
    if (wire) {
        struct zoib_address address = {.first = {0,24,3}, .second = {0,12,0}, .cable = 1};
        struct zoib_parameter readback;
        ASSERT(connection.source == &output && connection.target == &frequency && connection.gain);
        ASSERT_RC(ZOIB_OK, zoib_patch_read(patch, &address, &readback));
        ASSERT_EQ(v->extension == OMIT ? 10000 : v->extension, readback.value);
        ASSERT_EQ(published_strength, readback.value);
    }
    if (!accepted) {
        /* The original revision must still authorize the next valid edit. */
        ASSERT_RC(ZOIB_OK, sdk_edit(revision, &cases[0]));
        ASSERT_EQ(1u, wire_inserts);
        ASSERT_EQ(1u, strength_writes);
        ASSERT_EQ(10000u, connection.strength);
    }
    PASS();
}

/* One synthetic option with a nonzero default distinguishes omission from zero. */
static int oscillator_choices(int index) { assert(index == 0); return 2; }
static const uint8_t oscillator_defaults[ZOIA_NOPTS] = {1};

TEST insert_option_omitted_or_explicit_zero(unsigned mask)
{
    oscillator.nopts = 1;
    oscillator.opt_count = oscillator_choices;
    oscillator.defaults = oscillator_defaults;
    modules = &osc_node;
    uint32_t rev;
    ASSERT_RC(ZOIB_OK, patch_graph_ops.graph(NULL, NULL, &rev));
    struct zoib_edit edit_request = {.operation = ZOIB_INSERT, .revision = rev,
        .first = {0,22,0}, .code = oscillator.id, .mask = mask};
    /* Omitted values are ignored, even if the caller's byte is invalid. */
    edit_request.options[0] = mask ? 0 : 255;
    ASSERT_RC(ZOIB_OK, zoib_patch_edit(patch, &edit_request));
    ASSERT_EQ(1u, bus.messages);
    ASSERT_EQ(2 + ZPM_EDIT_SIZE, sent_length);
    ASSERT_EQ(mask, sent[2 + ZPM_EDIT_CODE_OFFSET + 2]);
    ASSERT_EQ(0, sent[2 + ZPM_EDIT_CODE_OFFSET + 3]);
    ASSERT(fw_find_module(0, 22) == &added && added_node.next == &osc_node);
    ASSERT_EQ(mask ? 0 : 1, added.opt[0]);
    ASSERT_EQ(1u, undo_clears);
    PASS();
}

TEST existing_cable_gain_is_guarded(void)
{
    uint32_t old, rev;
    ASSERT_RC(ZOIB_OK, patch_graph_ops.graph(NULL, NULL, &old));
    ASSERT_RC(ZOIB_OK, sdk_edit(old, &cases[0]));
    ASSERT_RC(ZOIB_OK, zoib_patch_revision(patch, &rev));
    ASSERT(rev != old);
    struct zoib_address addr = {.first = {0,24,3}, .second = {0,12,0}, .cable = 1};
    ASSERT_RC(ZOIB_EINVAL, zoib_patch_set_at(patch, &addr, 11201, 10000, rev));
    ASSERT_EQ(2u, bus.messages);
    uint8_t raw[ZL_MAX_PAYLOAD] = {ZPM_PROTO, GUARDED_SET, 0,24,3, 0,12,0};
    zput_le(raw + 8, 11201, 2);
    zput_le(raw + 10, 10000, 2);
    zput_le(raw + 12, rev, 4);
    unsigned size;
    ASSERT_RC(ZOIB_EINVAL, command(raw, 16, &size));
    ASSERT_RC(ZOIB_EREVISION, zoib_patch_set_at(patch, &addr, 11200, 10000, old));
    ASSERT_RC(ZOIB_ECONFLICT, zoib_patch_set_at(patch, &addr, 11200, 9999, rev));
    ASSERT_EQ(4u, bus.messages);
    ASSERT_EQ(1u, strength_writes);
    ASSERT_EQ(10000u, connection.strength);
    ASSERT_RC(ZOIB_OK, zoib_patch_set_at(patch, &addr, 11200, 10000, rev));
    ASSERT_EQ(11200u, connection.strength);
    ASSERT_EQ(2u, strength_writes);
    ASSERT_RC(ZOIB_OK, zoib_patch_set_at(patch, &addr, 0, 11200, rev));
    ASSERT_EQ(0u, connection.strength);
    ASSERT_EQ(3u, strength_writes);
    ASSERT_EQ(6u, bus.messages);
    ASSERT_EQ(1u, wire_inserts);
    ASSERT(connected && connection.gain);
    PASS();
}

TEST changed_file_jack_is_resolved_again(void)
{
    struct zpatch_port port;
    ASSERT(patch_port(&output, &port) && port.jack == 3);
    swap_lfo_jacks = 1;
    ASSERT(patch_port(&output, &port) && port.jack == 1);
    uint32_t rev;
    ASSERT_RC(ZOIB_OK, zoib_patch_revision(patch, &rev));
    struct zoib_wire wire = {{0,24,3}, {0,12,0}, 1234};
    ASSERT_RC(ZOIB_EWIRING, zoib_patch_connect_at(patch, &wire, rev));
    ASSERT_EQ(2u, bus.messages);
    ASSERT(!connected && !wire_inserts && !strength_writes && !undo_clears);
    wire.source.jack = port.jack;
    ASSERT_RC(ZOIB_OK, zoib_patch_connect_at(patch, &wire, rev));
    ASSERT_EQ(3u, bus.messages);
    ASSERT_EQ(1u, sent[2 + 7]);
    ASSERT(connection.source == &output && connection.target == &frequency);
    ASSERT_EQ(1u, wire_inserts);
    ASSERT_EQ(1u, strength_writes);
    struct zoib_address addr = {.first = wire.source, .second = wire.target, .cable = 1};
    struct zoib_parameter value;
    ASSERT_RC(ZOIB_OK, zoib_patch_read(patch, &addr, &value));
    ASSERT_EQ(1u, value.address.first.jack);
    ASSERT_EQ(1234u, value.value);
    PASS();
}

TEST stale_revision_rejects_color_and_cable(void)
{
    uint32_t old, current, after;
    ASSERT_RC(ZOIB_OK, zoib_patch_revision(patch, &old));
    struct zoib_edit color = {.revision = old, .operation = ZOIB_CONFIGURE,
                              .first = {0,12,0}, .color = 3};
    ASSERT_RC(ZOIB_OK, zoib_patch_edit(patch, &color));
    ASSERT_RC(ZOIB_OK, zoib_patch_revision(patch, &current));
    ASSERT(old != current);
    color.color = 7;
    ASSERT_RC(ZOIB_EREVISION, zoib_patch_edit(patch, &color));
    struct zoib_wire wire = {{0,24,3}, {0,12,0}, 0};
    ASSERT_RC(ZOIB_EREVISION, zoib_patch_connect_at(patch, &wire, old));
    ASSERT_EQ(5u, bus.messages);
    ASSERT_EQ(3u, osc.color);
    ASSERT_EQ(1u, undo_clears);
    ASSERT(!connected && !wire_inserts && !strength_writes);
    ASSERT_RC(ZOIB_OK, zoib_patch_revision(patch, &after));
    ASSERT_EQ(current, after);
    ASSERT_RC(ZOIB_OK, zoib_patch_connect_at(patch, &wire, after));
    ASSERT_EQ(7u, bus.messages);
    ASSERT_EQ(1u, wire_inserts);
    ASSERT_EQ(1u, strength_writes);
    ASSERT_EQ(0u, connection.strength);
    PASS();
}

SUITE(edit_contract)
{
    SET_SETUP(setup, NULL);
    SET_TEARDOWN(teardown, NULL);
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        RUN_TESTp(edit_agreement, &cases[i], 0);
        RUN_TESTp(edit_agreement, &cases[i], 1);
    }
    RUN_TEST(snapshot_fingerprint);
    RUN_TESTp(insert_option_omitted_or_explicit_zero, 0);
    RUN_TESTp(insert_option_omitted_or_explicit_zero, 1);
    RUN_TEST(existing_cable_gain_is_guarded);
    RUN_TEST(changed_file_jack_is_resolved_again);
    RUN_TEST(stale_revision_rejects_color_and_cable);
}

GREATEST_MAIN_DEFS();
int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(edit_contract);
    GREATEST_MAIN_END();
}
