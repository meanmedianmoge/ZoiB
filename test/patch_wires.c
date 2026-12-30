/* cc -std=c11 -Wall -Wextra -Werror -Isrc/shared -Isrc/firmware/include \
 *    -Isrc/firmware/native test/patch_wires.c -o /tmp/patch-wires && /tmp/patch-wires
 */
#define ZOIB_HOST
#include <assert.h>
#include <stddef.h>
static const struct fw_wire_graph *fw_wire_graph;
#include "../src/firmware/packages/service/patchmid/wires.c"

enum { LIMIT = ZPATCH_WORDS / 5 };
static cable cables[LIMIT + 1];
static zlist_t links[LIMIT + 1];

static void check_order(unsigned count)
{
    zlist_t *list;
    assert(patch_connections(&list) == ZOIB_OK);
    /* Stock 0x2b73c prepends each item, including draining cables. */
    while (count) {
        assert(list && list->item == &cables[--count]);
        assert(links[count].item == list->item);
        list = list->next;
    }
    assert(!list);
}

int main(void)
{
    check_order(0);
    struct fw_wire_graph graph = {0};
    fw_wire_graph = &graph;
    check_order(0);
    struct wire_group groups[] = {{0, links}, {0, NULL}, {0, links + 53}};
    zlist_t heads[] = {{groups, heads + 1}, {groups + 1, heads + 2}, {groups + 2, NULL}};
    graph.groups = heads;
    for (unsigned i = 0; i < LIMIT + 1; ++i) {
        links[i] = (zlist_t){&cables[i], links + i + 1};
    }
    links[52].next = links[106].next = NULL;
    check_order(107);
    assert(!links[52].next && !links[106].next);
    groups[2].wires = NULL;
    check_order(53);
    groups[2].wires = links + 53;
    links[106].next = links + 107;
    links[LIMIT - 1].next = NULL;
    check_order(LIMIT);
    links[LIMIT - 1].next = links + LIMIT;
    links[LIMIT].next = NULL;
    zlist_t *result = links;
    assert(patch_connections(&result) == ZOIB_ELIMIT && !result);
    links[1].item = NULL;
    assert(patch_connections(&result) == ZOIB_ECAPTURE && !result);
    links[1].item = &cables[1];
    heads[1].item = NULL;
    assert(patch_connections(&result) == ZOIB_ECAPTURE && !result);
    heads[1].item = groups + 1;
    groups[2].wires = NULL;
    check_order(53);
}
