/* Exercise PATCH through its internal API with stock panel/graph doubles.
 * The scanner, revision checks, edit, free hook and deferred drain are real. */
#include "test.h"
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

static void setup(void *ctx)
{
    (void)ctx;
    memset(&job, 0, sizeof job);
    used = serial = 0;
    ticks_left = undo_clears = grid_turns = jack_turns = list_turns = 0;
    option_editor = connected = 0;
    osc = (zinst_t){.desc = &oscillator, .jacks = &jack_node, .key = 12, .color = 1};
    frequency = (zjack_t){.inst = &osc, .dir = ZJACK_IN, .type = ZJACK_CV,
                          .name = "frequency", .u04 = 1};
    jack_node = (zlist_t){.item = &frequency};
    osc_node = (zlist_t){.item = &osc};
    modules = &osc_node;
    fw_show_patch(fw_current_slot(), 0);
}

static void focus_jack(void)
{
    fw_selected_jack = &frequency;
    fw_screen_turn = fw_jack_turn;
}

static void turn_encoder(void)
{
    if (fw_screen_turn) fw_screen_turn();
}

static struct zpatch_edit request(enum zpatch_operation op)
{
    struct zpatch_edit e = {.op = op, .first = {.key = osc.key}};
    assert(patch_graph_ops.graph(NULL, NULL, &e.revision) == ZOIB_OK);
    if (op == ZPATCH_INSERT) {
        e.first.key = 22;
        e.code = oscillator.id;
    }
    return e;
}

TEST live_edits_off_grid(void)
{
    focus_jack();
    turn_encoder();
    ASSERT_EQ(1, frequency.knob);
    struct zpatch_observation obs;
    ASSERT_RC(ZOIB_OK, patch_graph_ops.observe(&obs));
    ASSERT(obs.selected && obs.focus.key == osc.key);
    struct zpatch_edit e = request(ZPATCH_DELETE);
    int pending = 0;
    ASSERT_RC(ZOIB_OK, patch_graph_ops.edit(&e, &pending));
    ASSERT(pending && !fw_screen_turn);
    ASSERT_EQ(1u, undo_clears);
    ASSERT_RC(ZOIB_EBUSY, patch_graph_ops.observe(&obs));
    turn_encoder();
    patch_tick();
    ASSERT_RC(ZOIB_OK, patch_graph_ops.status(&pending));
    ASSERT(pending && !fw_screen_turn);
    turn_encoder();
    patch_tick();
    ASSERT_RC(ZOIB_OK, patch_graph_ops.status(&pending));
    ASSERT(!pending && !fw_find_module(0, osc.key));
    ASSERT_RC(ZOIB_OK, patch_graph_ops.observe(&obs));
    ASSERT_FALSE(obs.selected);
    turn_encoder();
    ASSERT_EQ(1u, jack_turns);
    ASSERT_EQ(1u, grid_turns);
    PASS();
}

TEST insert_preserves_focused_jack(void)
{
    focus_jack();
    struct zpatch_edit e = request(ZPATCH_INSERT);
    int pending = 1;
    ASSERT_RC(ZOIB_OK, patch_graph_ops.edit(&e, &pending));
    ASSERT(!pending && fw_find_module(0, e.first.key) == &added);
    turn_encoder();
    ASSERT_EQ(1, frequency.knob);
    PASS();
}

TEST connection_preserves_focused_jack(void)
{
    /* The LFO output occupies file jack 3. Leave the other slots empty. */
    zlist_t ports[4] = {0};
    zinst_t source = {.desc = &lfo, .key = 24, .jacks = ports};
    zjack_t output = {.inst = &source, .dir = ZJACK_OUT, .type = ZJACK_CV};
    for (int i = 0; i < 3; ++i) ports[i].next = &ports[i+1];
    ports[3].item = &output;
    zlist_t node = {.item = &source, .next = modules};
    modules = &node;
    focus_jack();
    struct zpatch_edit e = request(ZPATCH_CONNECT);
    e.second = e.first;
    e.first = (struct zpatch_port){.key = source.key, .jack = 3};
    e.strength = 10000;
    int pending = 1;
    ASSERT_RC(ZOIB_OK, patch_graph_ops.edit(&e, &pending));
    ASSERT(!pending && fw_find_wire(&output, &frequency) == &connection);
    ASSERT_EQ(10000u, connection.strength);
    turn_encoder();
    ASSERT_EQ(1, frequency.knob);
    PASS();
}

TEST reconfigure_returns_to_grid(void)
{
    focus_jack();
    struct zpatch_edit e = request(ZPATCH_CONFIGURE);
    e.color = 3;
    int pending = 1;
    ASSERT_RC(ZOIB_OK, patch_graph_ops.edit(&e, &pending));
    ASSERT(!pending && osc.color == 3);
    turn_encoder();
    ASSERT_EQ(1u, grid_turns);
    ASSERT_EQ(0u, jack_turns);
    PASS();
}

TEST list_allows_edits_but_blocks_transfer(void (*list)(void))
{
    fw_screen_turn = list;
    fw_ui_handlers[0] = NULL;
    unsigned image[ZPATCH_WORDS];
    ASSERT_RC(ZOIB_EBUSY, patch_graph_ops.capture(image));
    struct zpatch_edit e = request(ZPATCH_INSERT);
    int pending = 1;
    ASSERT_RC(ZOIB_OK, patch_graph_ops.edit(&e, &pending));
    ASSERT(!pending && fw_screen_turn == list);
    turn_encoder();
    ASSERT_EQ(1u, list_turns);
    PASS();
}

TEST option_editor_and_stale_revision_protect_focus(void)
{
    focus_jack();
    struct zpatch_edit e = request(ZPATCH_DELETE);
    int pending;
    option_editor = 1;
    ASSERT_RC(ZOIB_EBUSY, patch_graph_ops.edit(&e, &pending));
    option_editor = 0;
    e.revision ^= 1;
    ASSERT_RC(ZOIB_EREVISION, patch_graph_ops.edit(&e, &pending));
    ASSERT(!undo_clears && !ticks_left);
    turn_encoder();
    ASSERT_EQ(1, frequency.knob);
    PASS();
}

TEST knob_write_keeps_focus_and_grid_only_capture(void)
{
    focus_jack();
    unsigned image[ZPATCH_WORDS];
    ASSERT_RC(ZOIB_EBUSY, patch_graph_ops.capture(image));
    struct zpatch_address address = {.first = {.key = osc.key}};
    struct zpatch_change change = {.value = 500};
    struct zpatch_param out;
    ASSERT_RC(ZOIB_OK, patch_graph_ops.param(&address, &change, &out));
    ASSERT_EQ(500u, out.value);
    turn_encoder();
    ASSERT_EQ(501, frequency.knob);
    PASS();
}

SUITE(submenu)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(live_edits_off_grid);
    RUN_TEST(insert_preserves_focused_jack);
    RUN_TEST(connection_preserves_focused_jack);
    RUN_TEST(reconfigure_returns_to_grid);
    RUN_TESTp(list_allows_edits_but_blocks_transfer, fw_patch_list_turn);
    RUN_TESTp(list_allows_edits_but_blocks_transfer, fw_page_list_turn);
    RUN_TEST(option_editor_and_stale_revision_protect_focus);
    RUN_TEST(knob_write_keeps_focus_and_grid_only_capture);
}

GREATEST_MAIN_DEFS();
int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(submenu);
    GREATEST_MAIN_END();
}
