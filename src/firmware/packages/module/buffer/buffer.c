#include "zbuffer.h"
#include "zhistory.h"
#include "zmod_io.h"

enum { ID, CAPACITY };
enum { IN };
static const unsigned capacities[] = {4800, 48000, 96000, 192000, 384000, 768000};

struct buffer {
    struct zsched_work work; /* first member for refresh */
    zinst_t *inst;
    struct zhistory_writer writer;
    struct ztime_cursor cursor;
    unsigned selection, next, valid;
    volatile unsigned capacity;
    int32_t *audio;
};

/* The foreground can be interrupted by the graph, never the reverse.
 * Disable writes and unlink both views before returning storage. */
static void drop(struct buffer *s)
{
    s->capacity = 0;
    __asm__ volatile("" ::: "memory");
    if (s->audio) {
        zhistory_detach(&s->writer);
        fw_free(s->audio);
        s->audio = 0;
    }
}

/* PATCHMID merges options and jacks into the live instance but retains
 * its state. Observe committed changes here, never allocate in process. */
static void refresh(struct zsched_work *work)
{
    struct buffer *s = (struct buffer *)work;
    unsigned selection = s->inst->opt[CAPACITY];
    if (selection != s->selection && selection < sizeof capacities / sizeof *capacities) {
        drop(s);
        s->selection = selection;
        s->next = s->valid = 0;
        unsigned capacity = capacities[selection];
        s->audio = fw_alloc(ZALLOC_SDRAM, (capacity + ZOIA_BLOCK) * sizeof(int32_t));
        if (s->audio) {
            if (zhistory_attach(&s->writer, s->audio, capacity) == ZOIB_OK) {
                __asm__ volatile("" ::: "memory");
                s->capacity = capacity;
            } else {
                fw_free(s->audio);
                s->audio = 0;
            }
        }
    }
    zbuffer_schedule(work);
}

static void init(zinst_t *inst, const uint8_t *opts)
{
    (void)opts;
    struct buffer *s = zmod_alloc_state(inst, ZALLOC_SDRAM, sizeof *s);
    if (!s) return;
    s->inst = inst;
    s->selection = ~0u;
    s->work.run = refresh;
    zbuffer_schedule(&s->work);
}

static void release(zinst_t *inst)
{
    struct buffer *s = inst->state;
    if (!s) return;
    zbuffer_cancel(&s->work);
    drop(s);
}

static void process(zinst_t *inst)
{
    struct buffer *s = inst->state;
    enum ztime_dispatch dispatch;
    if (!s || !s->capacity || s->selection != inst->opt[CAPACITY] ||
        zmod_time_enter(&s->cursor, &dispatch) != ZOIB_OK ||
        dispatch != ZTIME_READY) return;

    /* The spare block keeps the previous publication readable in either callback order. */
    const int32_t *in = zmod_audio_in(inst, IN);
    for (unsigned i = 0; i < ZOIA_BLOCK; ++i) s->audio[s->next + i] = in[i];
    s->next += ZOIA_BLOCK;
    if (s->next == s->capacity + ZOIA_BLOCK) s->next = 0;
    if (s->valid < s->capacity) s->valid += ZOIA_BLOCK;
    zhistory_publish(&s->writer, inst->opt[ID], s->next, s->valid);
}

static const struct zmod_spec buffer = {
    .fid = ZOIB_FID_BUFFER,
    .quality = ZOIB_UGLY,
    .name = "Buffer",
    .category = ZMOD_AUDIO,
    .help = "Record mono audio for one or more Head modules.",
    .options = ZMOD_OPTIONS(
        [ID] = ZHISTORY_OPTION,
        [CAPACITY] = {
            .name = "max time", .help = "Longer buffers use more SDRAM.",
            .values = ZMOD_VALUES("100 ms", "1 s", "2 s", "4 s", "8 s", "16 s"),
            .def = 1,
        },
    ),
    .jacks = ZMOD_JACKS([IN] = ZMOD_AUDIO_IN(.name = "audio in")),
    .callbacks = { .init = init, .process = process, .free = release },
};
ZMOD_REGISTER(buffer);
