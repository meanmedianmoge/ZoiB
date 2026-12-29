/* Exercise the pedal pool selection and unwind paths with native pointers. */
#define ZNAM_TEST_POOLS 1
#include "nam.h"
#include <assert.h>
#include <stdlib.h>

static unsigned calls, fail_at, live;

void *fw_alloc(int kind, unsigned size)
{
    assert(kind == ZALLOC_FAST);
    if (++calls == fail_at) return NULL;
    if (calls == 1) assert(size == sizeof(struct work) + COPY_PAD);
    else if (calls == 2) assert(size == sizeof(struct aux));
    else assert(size == (unsigned)nam_fast[calls - 3].bytes + COPY_PAD);
    ++live;
    return calloc(1, size);
}

void fw_free(void *p)
{
    assert(p && live);
    --live;
    free(p);
}

int main(void)
{
    struct model m = {0};
    struct history history = {0};
    assert(nam_schedule(&m) == ZOIB_OK);
    for (fail_at = 1; fail_at <= FAST_RINGS + 2; ++fail_at) {
        calls = 0;
        assert(!nam_fast_alloc(&history) && calls == fail_at && !live);
    }
    calls = fail_at = 0;
    struct work *w = nam_fast_alloc(&history);
    assert(w && live == FAST_RINGS + 2 && w->pool[SDRAM] == history.ring);
    for (unsigned k = 0; k < FAST_RINGS; ++k) {
        struct plan *p = &m.plan[nam_fast[k].layer];
        assert(p->pool == FAST+k && !p->ring && p->bytes == nam_fast[k].bytes);
        memset(w->pool[p->pool], 1, p->bytes + COPY_PAD);
    }
    history.ring[0] = 42;
    nam_fast_clear(w);
    for (unsigned k = 0; k < FAST_RINGS; ++k) {
        unsigned n = nam_fast[k].bytes;
        assert(!w->pool[FAST+k][n-1] && w->pool[FAST+k][n] == 1);
    }
    assert(history.ring[0] == 42);
    nam_fast_free(w);
    assert(!live);
}
