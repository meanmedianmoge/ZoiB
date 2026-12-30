/* Stock 5.41 fw_connections (0x2d3d4) masks interrupts around 0x2b73c,
 * which allocates one node per cable. Keep the exact same prepend order
 * for revision and value fingerprints without blocking audio interrupts.
 *
 * As in fw_find_wire (0x2cacc), borrow only during a readable foreground
 * graph. Stock maintenance unlinks drained wires in fw_graph_tick (0x2d5e4).
 * Never keep a cursor across a tick, even while a cable is ramping. */
#include "live.h"

struct fw_wire_graph {
    const zlist_t *groups; /* +0 */
};

struct wire_group {
    const void *owner;
    const zlist_t *wires; /* +4 */
};

/* Each cable uses five words in the 8192-word native image. The scratch
 * nodes live in package RAM. Every call rebuilds the list from scratch. */
static zlist_t nodes[ZPATCH_WORDS / 5] = { 0 };

zoib_result patch_connections(zlist_t **out)
{
    const struct fw_wire_graph *graph = fw_wire_graph;
    zlist_t *head = 0;
    word count = 0;
    *out = 0;

    for (const zlist_t *g = graph ? graph->groups : 0; g; g = g->next) {
        const struct wire_group *group = g->item;
        if (!group) {
            return ZOIB_ECAPTURE;
        }
        for (const zlist_t *n = group->wires; n; n = n->next) {
            if (!n->item) {
                return ZOIB_ECAPTURE;
            }
            if (count == sizeof nodes / sizeof *nodes) {
                return ZOIB_ELIMIT;
            }
            nodes[count].item = n->item;
            nodes[count].next = head;
            head = &nodes[count++];
        }
    }
    *out = head;
    return ZOIB_OK;
}
