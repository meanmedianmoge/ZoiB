/* Single-page stock graph for the PATCH host tests. A delete takes two
 * maintenance ticks, so the test can turn the encoder during teardown. */
#ifndef TEST_STOCK_PATCH_H
#define TEST_STOCK_PATCH_H
#include <assert.h>
#include <stdlib.h>
#include <zlib.h>
#include "../../src/firmware/packages/service/patchmid/live.h"

static zdesc_t oscillator = {.id = 14, .name = "oscillator"};
static const zdesc_t lfo = {.id = 5, .name = "lfo"};
static zinst_t osc, added;
static cable connection;
static int connected;
static zjack_t frequency, *fw_selected_jack;
static zlist_t jack_node, osc_node, added_node, *modules, *fw_sort_index;
static const struct fw_wire_graph *fw_wire_graph;
static const struct fw_wire_graph *wire_fixture(void);
static zinst_t modulator;
static zjack_t output_jack;
static zlist_t mod_node, ports[4];
static unsigned live_slot, clears, published, discarded;
static unsigned lfo_state[2];
static uint8_t osc_state;
static char live_name[16];
static void (*clear_done)(void);
static unsigned fw_load_state, fw_dsp_meter, fw_dsp_cycles;
static unsigned ticks_left, undo_clears, grid_turns, jack_turns, list_turns;
static int option_editor;
static void (*fw_screen_turn)(void), (*fw_ui_handlers[4])(void);

static unsigned fw_current_slot(void) { return live_slot; }
static int fw_edit_active(void) { return option_editor; }
static int fw_ui_blocked(void) { return 0; }
static int fw_ui_page(void) { return 0; }
static int fw_ui_color_get(void) { return 1; }
static unsigned fw_page_count(void) { return 1; }
static unsigned fw_star_count(void) { return 0; }
static int fw_graph_busy(void) { return ticks_left != 0; }
static void fw_clear_undo(void) { ++undo_clears; }
static void fw_ui_key_press(unsigned key, int down) { (void)key; (void)down; }
static void grid_turn(void) { ++grid_turns; }
static void fw_page_list_turn(void) { ++list_turns; }
static void fw_patch_list_turn(void) { ++list_turns; }
static void fw_jack_turn(void)
{
    assert(modules && fw_selected_jack == &frequency);
    ++fw_selected_jack->knob;
    ++jack_turns;
}

static void fw_screen_set(void *turn, void *push, void *button, void *shift, void *leds, void *x)
{
    assert(!turn && !push && !button && !shift && !leds && !x);
    fw_screen_turn = NULL;
    fw_ui_handlers[0] = NULL;
}

static void fw_show_patch(unsigned slot, unsigned mode)
{
    assert(slot == fw_current_slot() && !mode && !fw_graph_busy());
    fw_screen_turn = grid_turn;
    fw_ui_handlers[0] = (void (*)(void))fw_ui_key_press;
    fw_selected_jack = NULL;
}

static zlist_t *fw_modules(void) { return modules; }
static zinst_t *fw_find_module(unsigned page, unsigned key)
{
    for (zlist_t *n = modules; n; n = n->next) {
        zinst_t *m = n->item;
        if (m->page == page && m->key == key) return m;
    }
    return NULL;
}

int fw_list_count(const zlist_t *head)
{
    int count = 0;
    for (; head; head = head->next) ++count;
    return count;
}
static int fw_list_index(const zlist_t *head, const void *item)
{
    int i = 0;
    for (; head; head = head->next, ++i) if (head->item == item) return i;
    return -1;
}

/* The file and live indices can differ. This swap is its own inverse. */
static unsigned swap_lfo_jacks, strength_writes, wire_inserts, published_strength;
static int fw_file_jack(const zdesc_t *d, unsigned i)
{
    assert(d == &oscillator || d == &lfo);
    if (swap_lfo_jacks && d == &lfo && (i == 1 || i == 3)) return 4 - i;
    return i;
}
static int fw_jack_index(const zdesc_t *d, unsigned i) { return fw_file_jack(d, i); }
static const zdesc_t *fw_template_by_id(unsigned id)
{
    if (id == lfo.id) return &lfo;
    return id == oscillator.id ? &oscillator : NULL;
}
static int fw_template_listed(const zdesc_t *d) { return d == &oscillator; }
static zinst_t *fw_inst_new(const zdesc_t *d, const uint8_t *opts, int page, int color,
                            unsigned key, int flag)
{
    added = (zinst_t){.desc = d, .page = page, .color = color, .key = key, .flag = flag};
    memcpy(added.opt, opts, sizeof added.opt);
    return &added;
}
static void fw_insert_module(zinst_t *m)
{
    if (m == &osc || m == &modulator) {
        assert(clears && (m == &modulator ? !modules : modules == &mod_node));
        zlist_t *node = m == &osc ? &osc_node : &mod_node;
        *node = (zlist_t){.item = m};
        if (!modules) modules = node;
        else modules->next = node;
        return;
    }
    assert(m == &added && modules == &osc_node);
    added_node = (zlist_t){.item = m, .next = modules};
    modules = &added_node;
}
static void *fw_find_wire(zjack_t *a, zjack_t *b)
{
    return connected && connection.source == a && connection.target == b ? &connection : NULL;
}
static void *fw_wire_new(zjack_t *a, zjack_t *b)
{
    assert(!connected);
    connection = (cable){.source = a, .target = b};
    return &connection;
}
static void fw_set_strength(void *wire, unsigned value)
{
    assert(wire == &connection);
    ++strength_writes;
    if (connection.strength == value) return; /* stock setter skips equal values */
    connection.strength = value;
    connection.gain = 1;
}
static void fw_insert_wire(void *wire)
{
    assert(wire == &connection && !connected);
    published_strength = connection.strength;
    ++wire_inserts;
    connected = 1;
    fw_wire_graph = wire_fixture();
}
static void fw_remove_module(zinst_t *m)
{
    assert(m == &osc && modules == &osc_node && !ticks_left);
    ticks_left = 2;
}
static void fw_inst_free_orig(zinst_t *m)
{
    if (clear_done) {
        assert(m == &osc || m == &modulator);
        return;
    }
    assert(m == &osc && fw_screen_turn != fw_jack_turn);
    modules = NULL;
    fw_selected_jack = NULL;
}
void patch_free(zinst_t *m);
static void fw_graph_tick_orig(void)
{
    if (ticks_left && !--ticks_left) patch_free(&osc);
    if (clear_done) {
        for (zlist_t *n = modules; n; n = n->next) patch_free(n->item);
        modules = NULL;
        connected = 0;
        fw_wire_graph = NULL;
        memset(lfo_state, 0, sizeof lfo_state);
        osc_state = frequency.knob = 0;
        clear_done();
        clear_done = NULL;
    }
}

/* Unexpected firmware calls fail the test, including any attempt to start
 * a whole-patch transfer while browsing. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#define UNEXPECTED(result, name, args) static result name args { abort(); }
UNEXPECTED(void, fw_move_module, (zinst_t *m, unsigned key, unsigned page))
UNEXPECTED(void, fw_jack_delete, (zjack_t *j))
UNEXPECTED(void, fw_disconnect, (void *w))
UNEXPECTED(const zdesc_t *, fw_template_by_index, (unsigned i))
UNEXPECTED(int, fw_module_before, (const void *a, const void *b))
UNEXPECTED(int, fw_connection_before, (const void *a, const void *b))
#undef UNEXPECTED
#pragma GCC diagnostic pop
void fw_free(void *p) { (void)p; abort(); }
#include "patch_image.h"
#endif
