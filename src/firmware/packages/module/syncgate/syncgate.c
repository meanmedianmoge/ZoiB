/* Sync Gate: sample a level on the grid, or schedule a single timed gate. */
#include "zgate.h"
#include "ztime_grid.h"

enum { TRANSPORT, QUANTIZE, NOTE, COUNT };
enum { REQUEST, GATE, START, END };
enum { IMMEDIATE = ZTIME_32ND + 1 };
enum { NONE = 0, LOST = 1, RESET = 2, STOP = 4, DONE = 8, EDGE = 16, TICK = 32 };
enum gate_state { IDLE, ARMED, ACTIVE };
static const uint8_t counts[] = {0, 1, 2, 3, 4, 6, 8, 12, 16, 32};

struct sync_gate {
    struct ztime_track track;
    struct zgate_trigger request;
    enum gate_state state;
    uint8_t quantize;
    uint8_t note;
    uint8_t count;
    uint8_t previous_tick;
    uint32_t origin, length;
};

static int request_turn(zjack_t *jack, int detents, int push)
{
    struct sync_gate *s = jack->inst->state;
    if (!jack->inst->opt[COUNT]) return zgate_toggle_turn(jack, detents, push);
    return !s || zgate_trigger_turn(&s->request, detents, push);
}

static void gate_init(zinst_t *inst, const uint8_t *opts)
{
    (void)opts;
    zmod_alloc_state(inst, ZALLOC_FAST, sizeof(struct sync_gate));
    zmod_jack_at(inst, REQUEST)->turn = request_turn;
}

/* The only place that changes state. A falling transition consumes the
 * block; otherwise EDGE and TICK both apply, in that order. Level mode
 * has no EDGE and never arms. */
static enum gate_state next_state(enum gate_state state, unsigned events, int level, int high)
{
    switch (state) {
    case IDLE:
        if (level) return (events & TICK) && high ? ACTIVE : IDLE;
        if (!(events & EDGE)) return IDLE;
        return (events & TICK) ? ACTIVE : ARMED;
    case ARMED:
        if (events & LOST) return IDLE;
        return (events & TICK) ? ACTIVE : ARMED; /* survives RESET and STOP */
    case ACTIVE:
        if (events & (LOST | RESET | STOP | DONE))
            return IDLE;
        return level && (events & TICK) && !high ? IDLE : ACTIVE;
    }
    return IDLE;
}

/* Downbeat-to-downbeat gates count bars and follow meter changes. Other
 * starts get full relative units, never a partial first bar. Unsigned
 * elapsed ticks work across wrap: even 32 bars of 8/2 are only 23,040,000
 * ticks. */
static int bar_gate(const struct sync_gate *s)
{
    return s->quantize == (int)ZTIME_BAR && s->note == ZTIME_BAR;
}

static uint32_t gate_now(const struct sync_gate *s, const struct ztime_position *p)
{
    return bar_gate(s) ? p->bar : p->quarter * ZTIME_QUARTER + p->quarter_tick;
}

static void gate_process(zinst_t *inst)
{
    struct sync_gate *s = inst->state;
    if (!s) return;
    enum ztime_dispatch dispatch;
    zoib_result rv = zmod_time_enter(&s->track.cursor, &dispatch);
    if (rv == ZOIB_OK && dispatch == ZTIME_SKIP) return;

    unsigned id = ZTIME_ID(inst->opt[TRANSPORT]);
    unsigned quantize = inst->opt[QUANTIZE];
    unsigned note = inst->opt[NOTE];
    unsigned index = inst->opt[COUNT];
    unsigned count = index < sizeof counts ? counts[index] : 0;
    if (note > ZTIME_32ND) note = ZTIME_4TH;
    struct ztime_sample sample = {0};
    const struct ztime_position *p = &sample.position;
    struct ztime_block previous_block = s->track.previous;
    struct ztime_grid_sample grid = ztime_grid_read(&s->track, id, rv, quantize == IMMEDIATE ? ZTIME_4TH : quantize,
                                1, 1, 0, &sample);
    int high = zgate_high(inst, REQUEST);
    int cv_rise = !s->request.high && zmod_cv_in(inst, REQUEST) >= 0x40000000;
    int edge = zgate_trigger_read(&s->request, high);
    int changed = s->quantize != quantize || s->count != count || (count && s->note != note);
    s->quantize = quantize;
    s->note = note;
    s->count = count;

    unsigned events = count && edge ? EDGE : NONE;
    uint32_t now = 0;
    if (grid.status != ZTIME_MATCH || grid.lost || changed) {
        events |= LOST;
    } else {
        now = gate_now(s, p);
        if (grid.reset) events |= RESET;
        if (!p->running) events |= STOP;
        else if (quantize == IMMEDIATE || grid.fire) events |= TICK;
        /* A cable can deliver a Sync LFO edge one block after the crossing.
         * Accept it only on the adjacent running block. Keep grid.tick so
         * the gate ends at the original musical boundary. */
        else if (count && s->state == IDLE && cv_rise && s->previous_tick &&
                 !grid.reset && ztime_equal(ztime_prev(sample.block), previous_block))
            events |= TICK;
        if (count && s->state == ACTIVE && now - s->origin >= s->length)
            events |= DONE;
    }

    s->previous_tick = grid.fire && !(events & LOST);

    enum gate_state previous = s->state;
    s->state = next_state(previous, events, !count, high);
    int active = s->state == ACTIVE, started = active && previous != ACTIVE;
    if (started && count) {
        /* Subtract crossing overshoot so the end lands on the actual grid,
         * not one block late when the period is a fractional block count. */
        int bars = bar_gate(s);
        s->origin = now - (bars || quantize == IMMEDIATE ? 0 : grid.tick);
        s->length = count * (bars ? 1u : ztime_note_position(p, note, 1).width);
    }
    zmod_cv_out(inst, GATE, active ? 0x7fffffff : 0);
    zmod_cv_out(inst, START, started ? 0x7fffffff : 0);
    zmod_cv_out(inst, END, !active && previous == ACTIVE ? 0x7fffffff : 0);
}

#define NOTES "1/4", "bar", "1/1", "1/2", "1/8", "1/16", "1/32"
static const struct zmod_spec syncgate = {
    .fid = ZOIB_FID_SYNCGATE,
    .quality = ZOIB_UGLY,
    .name = "Sync Gate",
    .category = ZMOD_CV,
    .help = "Quantize a gate to Transport time.",
    .options = ZMOD_OPTIONS(
        [TRANSPORT] = ZTIME_TRANSPORT_OPTION,
        [QUANTIZE] = { .name = "quantize", .help = "Start grid.", .values = ZMOD_VALUES(NOTES, "immediate") },
        [NOTE] = { .name = "duration note", .help = "Length unit.", .values = ZMOD_VALUES(NOTES) },
        [COUNT] = { .name = "duration count", .help = "Unlimited follows the request level.",
                    .values = ZMOD_VALUES("unlimited", "1", "2", "3", "4", "6", "8", "12", "16", "32") },
    ),
    .jacks = ZMOD_JACKS(
        [REQUEST] = ZMOD_CV_IN(.name = "request", .help = "Gate or trigger input."),
        [GATE] = ZMOD_CV_OUT(.name = "gate", .help = "Quantized gate."),
        [START] = ZMOD_CV_OUT(.name = "start", .help = "Pulse on gate start."),
        [END] = ZMOD_CV_OUT(.name = "end", .help = "Pulse on gate end."),
    ),
    .callbacks = { .init = gate_init, .process = gate_process },
};
ZMOD_REGISTER(syncgate);
