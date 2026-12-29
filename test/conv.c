/* IR Room engine, both tiers: a 4 s stereo IR against a float reference,
 * and SDRAM line fills per callback from the cache model in conv-cache.c.
 */
#include "buffers.h"
#include "znam_l1.h"
#include <assert.h>
#include "test.h"
#include "noise.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

extern int cache_on;
void cache_watch(const void *p, size_t size);
unsigned long cache_fills(void);

/* Compare whole windows after the IR covers the input. Count the fills
 * over the last 256 callbacks, two full tail hops. */
enum { LENGTH = 5 * ROOM_RATE, WINDOW = 512, WINDOWS = 8, SETTLED = 256 };
static int32_t ir[2 * ROOM_FRAMES], in[LENGTH], out[2][LENGTH];

/* Native counterpart of the firmware sine table, as in the native host. */
int32_t zhost_sine_sample(uint16_t index)
{
    double s = sin(index * (0x1.921fb54442d18p2 / 65536.0)) * 0x1p31;
    return s >= INT32_MAX ? INT32_MAX : s <= INT32_MIN ? INT32_MIN : (int32_t)s;
}

/* Independent noise per channel, 60 dB decay over 4 s, peak channel L2
 * norm 0.25. Input is noise with RMS 0.1. */
static void signals(void)
{
    static double d[2 * ROOM_FRAMES];
    double norm[2] = {0, 0};
    for (int k = 0; k < 2 * ROOM_FRAMES; ++k) {
        d[k] = noise() * exp(-6.9 * (k / 2) / ROOM_FRAMES);
        norm[k & 1] += d[k] * d[k];
    }
    double g = 0.25 / sqrt(fmax(norm[0], norm[1])) * 0x1p31;
    for (int k = 0; k < 2 * ROOM_FRAMES; ++k)
        ir[k] = (int32_t)lround(d[k] * g);
    for (int n = 0; n < LENGTH; ++n)
        in[n] = (int32_t)lround(noise() * 0.1 * sqrt(3) * 0x1p31);
}

/* Model the 5.41 heaps for this allocation order only. The free list
 * (0x86400) coalesces returned blocks, but heap_malloc (0x86b48) needs
 * the entire next request to fit below the break or in the unused tail.
 * The addresses are tokens. Only the numerical test uses real buffers. */
struct heap { uintptr_t start; unsigned size, used, committed; };
static struct heap scratch, data;
static struct { void *ptr; struct heap *heap; unsigned bytes; } live[3];
static unsigned count;
static unsigned fail_at;

void *fw_alloc(int kind, unsigned size)
{
    if (fail_at == count + 1) return NULL;
    unsigned bytes = (size + 15u) & ~7u; /* header and alignment */
    struct heap *h = NULL;
    if (kind == ZALLOC_FAST) {
        struct heap *heaps[] = {&scratch, &data};
        for (int i = 0; i < 2; ++i) {
            h = heaps[i];
            if (bytes <= h->committed - h->used) break;
            if (bytes <= h->size - h->committed) {
                h->committed += bytes;
                break;
            }
            h = NULL;
        }
    }
    assert(count < 3);
    void *ptr = (void *)(h ? h->start + h->used + 8 : (uintptr_t)(0x100000 + count * 8192));
    if (h) h->used += bytes;
    live[count].ptr = ptr;
    live[count].heap = h;
    live[count++].bytes = bytes;
    return ptr;
}

void fw_free(void *p)
{
    assert(count && p && live[count-1].ptr == p);
    --count;
    if (live[count].heap) live[count].heap->used -= live[count].bytes;
}

TEST swap_modules(void)
{
    struct room room = {0};
    scratch = (struct heap){0xffb00000u, 0xfb0u, 0, 0};
    data = (struct heap){0xff8013b4u, 0x2bfcu, 0, 0};
    void *cold = fw_alloc(ZALLOC_FAST, 6144);
    assert(cold);
    fw_free(cold);

    /* Reuse the padded NAM work block with varying scratchpad space. */
    for (int small = 0; small < 2; ++small) {
        scratch = (struct heap){0xffb00000u, small ? 1536u : 0xfb0u, 0, 0};
        data = (struct heap){0xff8013b4u, 0x2bfcu, 0, 0};
        for (int i = 0; i < 100; ++i) {
            void *work = fw_alloc(ZALLOC_FAST, NAM_WORK + 8);
            void *aux = fw_alloc(ZALLOC_FAST, 1260);
            assert(live[0].heap == &data && live[1].heap == &scratch);
            fw_free(aux);
            fw_free(work);
            if (!i) {
                void *combined = fw_alloc(ZALLOC_FAST, 6144);
                assert(combined && !live[0].heap);
                fw_free(combined);
            }
            assert(room_alloc_buffers(&room));
            assert(live[0].heap == &data && live[1].heap == (small ? &data : &scratch));
            room_free_buffers(&room);
            assert(!count && !scratch.used && !data.used);
        }
    }
    /* Failure at each stage must also leave teardown safe. */
    for (fail_at = 1; fail_at <= 3; ++fail_at) {
        assert(!room_alloc_buffers(&room) && !count);
        assert(!room.tile && !room.twiddles && !room.dsp);
    }
    fail_at = 0;
    scratch = (struct heap){0};
    data = (struct heap){0xff901180u, 4608, 0, 0};
    assert(room_alloc_buffers(&room) && live[0].heap == &data && !live[1].heap);
    room_free_buffers(&room);
    data = (struct heap){0};
    assert(room_alloc_buffers(&room) && !live[0].heap && !live[1].heap);
    room_free_buffers(&room);
    assert(!count);
    PASS();
}

/* The engine runs once per runner; the tests only read its results. */
static struct engine *e;
static int head_count, tail_count, rendered;
static unsigned long sum, peak;
static enum greatest_test_res run;

static enum greatest_test_res render_all(void)
{
    noise_reset();
    signals();
    e = calloc(1, sizeof *e);
    ASSERT(e);
    e->tile = calloc(TILE, sizeof *e->tile);
    e->twiddles = calloc(TILE, sizeof *e->twiddles);
    ASSERT(e->tile && e->twiddles);
    struct room_ir room = { ir, ROOM_FRAMES, 0 };
    while (!prepare(e, &room));
    head_count = e->head.count;
    tail_count = e->tail.count;

    cache_watch(e, sizeof *e);
    for (int n = 0; n < LENGTH; n += ZOIA_BLOCK) {
        cache_on = 1;
        render(e, in + n, out[0] + n, out[1] + n);
        cache_on = 0;
        unsigned long f = cache_fills();
        if (n >= LENGTH - SETTLED * ZOIA_BLOCK) {
            sum += f;
            peak = f > peak ? f : peak;
        }
    }
    PASS();
}

static enum greatest_test_res engine(void)
{
    if (!rendered) {
        rendered = 1;
        run = render_all();
    }
    return run;
}

TEST prepare_splits_head_and_tail(void)
{
    CHECK_CALL(engine());
    ASSERT_EQ_FMT((int)EARLY, head_count, "%d");
    ASSERT_EQ_FMT((int)LATE, tail_count, "%d");
    PASS();
}

TEST output_matches_float_reference(void)
{
    CHECK_CALL(engine());
    double signal = 0, error = 0;
    for (int w = 0; w < WINDOWS; ++w) {
        int start = DELAY + ROOM_FRAMES + w * 5000;
        for (int n = start; n < start + WINDOW; ++n)
            for (int c = 0; c < 2; ++c) {
                double y = 0;
                for (int k = 0; k < ROOM_FRAMES; ++k)
                    y += (double)ir[2 * k + c] * in[n - DELAY - k];
                y /= 0x1p31;
                signal += y * y;
                error += (out[c][n] - y) * (out[c][n] - y);
            }
    }
    double snr = 10 * log10(signal / error);
    if (GREATEST_IS_VERBOSE())
        printf("conv: SNR %.1f dB, line fills per callback %.0f average, %lu peak\n",
               snr, (double)sum / SETTLED, peak);
    ASSERT_GTE(snr, 75);
    PASS();
}

SUITE(room)
{
    RUN_TEST(swap_modules);
    RUN_TEST(prepare_splits_head_and_tail);
    RUN_TEST(output_matches_float_reference);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(room);
    if (e) {
        free(e->twiddles);
        free(e->tile);
        free(e);
    }
    GREATEST_MAIN_END();
}
