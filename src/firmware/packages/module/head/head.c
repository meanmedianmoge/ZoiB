/* A Head never keeps a pointer into Buffer state across callbacks. */
#include "zdiv.h"
#include "zhistory.h"
#include "zmod_io.h"
#include "ztime_grid.h"

enum { BUFFER, MODE, COUNT, TRANSPORT, NOTE, MUL, DIV };
enum { DELAY, SYNC };
enum { TIME, SPREAD, OUT, GAIN_SHAPE };

/* Signed Q20.11 samples: 16 seconds and both interpolation neighbours fit. */
enum { ONE = 2048, MIN_DELAY = ZOIA_BLOCK * ONE, MAX_HEADS = 8 };
struct head {
    struct ztime_cursor cursor;
    unsigned owner;
    int mode;
    int count;
    unsigned shape;
    int previous[MAX_HEADS];
};

/* Store only the Q15 blend for each additional tap. Mixing tap i with
 * gain[i] / sum(gain[0..i]) gives a normalized weighted mean without a
 * wide audio accumulator. No exponentiation or division in the mixer. */
struct gain_shape {
    char name[16];
    uint16_t blend[MAX_HEADS * (MAX_HEADS - 1) / 2];
};

/* Rows for 2 through 8 heads, rounded to Q15. For each tap i > 0
 * store round(32768 * gain[i] / sum(gain[0..i])). */
static const struct gain_shape shapes[] = {
    {"flat", {
        16384, 16384, 10923, 16384, 10923, 8192, 16384, 10923, 8192, 6554,
        16384, 10923, 8192, 6554, 5461, 16384, 10923, 8192, 6554, 5461, 4681,
        16384, 10923, 8192, 6554, 5461, 4681, 4096,
    }},
    {"linear down", {
        10923, 13107, 5461, 14043, 7282, 3277, 14564, 8192, 4681, 2185,
        14895, 8738, 5461, 3277, 1560, 15124, 9102, 5958, 3932, 2427, 1170,
        15292, 9362, 6302, 4369, 2979, 1872, 910,
    }},
    {"-3 dB/tap", {
        13582, 13582, 7434, 13582, 7434, 4535, 13582, 7434, 4535, 2924,
        13582, 7434, 4535, 2924, 1947, 13582, 7434, 4535, 2924, 1947, 1323,
        13582, 7434, 4535, 2924, 1947, 1323, 910,
    }},
    {"-6 dB/tap", {
        10940, 10940, 4697, 10940, 4697, 2196, 10940, 4697, 2196, 1065,
        10940, 4697, 2196, 1065, 525, 10940, 4697, 2196, 1065, 525, 261,
        10940, 4697, 2196, 1065, 525, 261, 130,
    }},
    {"linear up", {
        21845, 21845, 16384, 21845, 16384, 13107, 21845, 16384, 13107, 10923,
        21845, 16384, 13107, 10923, 9362, 21845, 16384, 13107, 10923, 9362, 8192,
        21845, 16384, 13107, 10923, 9362, 8192, 7282,
    }},
    {"+3 dB/tap", {
        19186, 19186, 14833, 19186, 14833, 12780, 19186, 14833, 12780, 11640,
        19186, 14833, 12780, 11640, 10948, 19186, 14833, 12780, 11640, 10948, 10506,
        19186, 14833, 12780, 11640, 10948, 10506, 10215,
    }},
    {"+6 dB/tap", {
        21828, 21828, 18699, 21828, 18699, 17446, 21828, 18699, 17446, 16879,
        21828, 18699, 17446, 16879, 16608, 21828, 18699, 17446, 16879, 16608, 16476,
        21828, 18699, 17446, 16879, 16608, 16476, 16410,
    }},
    {"center", {
        16384, 21845, 8192, 21845, 13107, 5461, 21845, 16384, 8192, 3641,
        21845, 16384, 10923, 5958, 2731, 21845, 16384, 13107, 7562, 4369, 2048,
        21845, 16384, 13107, 9362, 5783, 3449, 1638,
    }},
    {"edges", {
        16384, 10923, 13107, 10923, 8192, 10923, 13107, 5461, 8192, 8937,
        13107, 5461, 4681, 7282, 8192, 14043, 7282, 3277, 5461, 6554, 6899,
        14043, 7282, 3277, 2979, 5041, 6144, 6554,
    }},
};

/* Nine stops at 0, 1/8, ... 1. The panel passes unsigned Q0.32. */
static unsigned shape_index(uint32_t value)
{
    return ((value >> 28) + 1) >> 1;
}

static void shape_fmt(zjack_t *jack, int32_t value, char *buf)
{
    (void)jack;
    ztime_text(buf, shapes[shape_index((uint32_t)value)].name);
}

static int shape_turn(zjack_t *jack, int detents, int fine)
{
    (void)fine;
    int index = shape_index((uint32_t)jack->knob << 16);
    index = zf_clamp(index + detents, 0, 8);
    jack->knob = index == 8 ? 65535 : index << 13;
    return 1;
}

static void init(zinst_t *inst, const uint8_t *opts)
{
    zmod_alloc_state(inst, ZALLOC_FAST, sizeof(struct head));
    if (opts[COUNT]) {
        zjack_t *shape = zmod_jack_at(inst, GAIN_SHAPE);
        shape->fmt = shape_fmt;
        shape->turn = shape_turn;
    }
    if (opts[MODE] == DELAY)
        zmod_jack_at(inst, TIME)->knob = 16384;
}

/* Make the upper endpoint reachable with the 16-bit knob alone. */
static int scale(zinst_t *inst, int jack, int range)
{
    int cv = zmod_control(inst, (int)jack);
    if (cv <= 0) return 0;
    if (cv >= 65535 << 15) return range;
    return zf_mul_rnd(cv, range);
}

/* Same ratio as Sync LFO: mul cycles in div notes. BPM sets duration,
 * independent of transport running, phase and reset. Zero means unavailable. */
static int synced(const uint8_t *opts, unsigned capacity)
{
    struct ztime_sample sample;
    enum ztime_status status;
    if (zmod_time_read(opts[TRANSPORT], &status, &sample) != ZOIB_OK ||
        status != ZTIME_MATCH || !sample.position.bpm) return 0;
    unsigned note = opts[NOTE];
    unsigned ticks = ztime_note_position(&sample.position, note, 1).width;
    unsigned n = ticks * ZOIA_BLOCK * (1 + opts[DIV]);
    unsigned d = sample.position.bpm * (1 + opts[MUL]);
    if (n > capacity * d) return 0;
    unsigned whole = zudiv(n, d);
    return whole * ONE + zudiv((n - whole * d) * ONE + d / 2, d);
}

static int32_t ago(const struct zhistory_view *v, unsigned age)
{
    if (age > v->valid) return 0;
    unsigned end = v->next < age ? v->next + v->capacity + ZOIA_BLOCK : v->next;
    return v->audio[end - age];
}

/* Slew a changed control over one block. Even the shortest tap's last
 * sample is at least one sample behind next. No per-sample division. */
static void delay(const struct zhistory_view *v, int from, int to, int32_t *out)
{
    if (from == to && !(to & (ONE - 1))) {
        unsigned age = to / ONE;
        for (unsigned i = 0; i < ZOIA_BLOCK; ++i) out[i] = ago(v, age - i);
        return;
    }
    int delta = to - from;
    int step = (delta >> 6) - ONE;
    int remainder = delta & (ZOIA_BLOCK - 1);
    int age = from;
    for (int i = 0; i < ZOIA_BLOCK; ++i) {
        unsigned whole = age / ONE;
        int frac = age & (ONE - 1);
        out[i] = zf_blend_q15(ago(v, whole), ago(v, whole + 1), frac << 4);
        age += step + (i < remainder);
    }
}

/* Slew the blend coefficients over one block without rendering any tap twice. */
static void mix(int32_t *out, const int32_t *tap, int from, int to)
{
    if (from == to) {
        for (int j = 0; j < ZOIA_BLOCK; ++j) out[j] = zf_blend_q15(out[j], tap[j], to);
    } else {
        for (int j = 0; j < ZOIA_BLOCK; ++j) {
            int weight = from + ((to - from) * (j + 1) >> 6);
            out[j] = zf_blend_q15(out[j], tap[j], weight);
        }
    }
}

static int render(zinst_t *inst, struct head *s, const struct zhistory_view *v, int32_t *out)
{
    int mode = inst->opt[MODE];
    int capacity = v->capacity * ONE;
    int target = mode == SYNC ? synced(inst->opt, v->capacity) : scale(inst, TIME, capacity);
    if (!target && mode == SYNC) return 0;
    if (target < MIN_DELAY) target = MIN_DELAY;

    int count = 1 + inst->opt[COUNT];
    int reset = s->owner != v->owner || s->mode != mode || s->count != count;
    s->owner = v->owner;
    s->mode = mode;
    s->count = count;
    delay(v, reset ? target : s->previous[0], target, out);
    s->previous[0] = target;
    if (count == 1) return 1;

    int cv = zmod_control(inst, GAIN_SHAPE);
    unsigned shape = cv > 0 ? shape_index((uint32_t)cv << 1) : 0;
    if (count > MAX_HEADS) return 0;
    unsigned row = (count - 1) * (count - 2) / 2;
    const uint16_t *from = shapes[reset ? shape : s->shape].blend + row;
    const uint16_t *to = shapes[shape].blend + row;
    s->shape = shape;
    int spread = scale(inst, SPREAD, capacity - target);
    int spacing = zudiv(spread, count - 1);
    int32_t scratch[ZOIA_BLOCK];
    for (int i = 1; i < count; ++i) {
        int time = target + (i == count - 1 ? spread : i * spacing);
        delay(v, reset ? time : s->previous[i], time, scratch);
        s->previous[i] = time;
        mix(out, scratch, from[i - 1], to[i - 1]);
    }
    return 1;
}

static void process(zinst_t *inst)
{
    struct head *s = inst->state;
    int32_t *out = zmod_audio_out(inst, OUT);
    enum ztime_dispatch dispatch;
    if (s && zmod_time_enter(&s->cursor, &dispatch) == ZOIB_OK) {
        if (dispatch == ZTIME_SKIP) return;
        const struct zhistory_view *v = zhistory_read(inst->opt[BUFFER]);
        if (v && render(inst, s, v, out)) return;
    }
    if (s) s->owner = 0;
    for (int i = 0; i < ZOIA_BLOCK; ++i) out[i] = 0;
}


#define RATIOS "1", "2", "3", "4", "5", "6", "7", "8"

static const struct zmod_spec head = {
    .fid = ZOIB_FID_HEAD,
    .quality = ZOIB_UGLY,
    .name = "Head",
    .category = ZMOD_AUDIO,
    .help = "Play one to eight delay taps from a named Buffer.",
    .options = ZMOD_OPTIONS(
        [BUFFER] = ZHISTORY_OPTION,
        [MODE] = { .name = "mode", .values = ZMOD_VALUES("delay", "sync") },
        [COUNT] = { .name = "heads", .values = ZMOD_VALUES(RATIOS) },
        [TRANSPORT] = ZTIME_TRANSPORT_OPTION,
        [NOTE] = { .name = "note", .values = ZMOD_VALUES("1/4", "bar", "1/1", "1/2", "1/8", "1/16", "1/32") },
        [MUL] = { .name = "mul", .values = ZMOD_VALUES(RATIOS) },
        [DIV] = { .name = "div", .values = ZMOD_VALUES(RATIOS) },
    ),
    .jacks = ZMOD_JACKS(
        [TIME] = ZMOD_CV_IN(.when = MODE, .mask = 1, .name = "time"),
        [SPREAD] = ZMOD_CV_IN(.when = COUNT, .mask = 0xfe, .name = "spread"),
        [OUT] = ZMOD_AUDIO_OUT(.name = "audio out"),
        [GAIN_SHAPE] = ZMOD_CV_IN(.when = COUNT, .mask = 0xfe, .name = "gain shape"),
    ),
    .callbacks = { .init = init, .process = process },
};
ZMOD_REGISTER(head);
