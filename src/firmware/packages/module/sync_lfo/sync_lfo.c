/*
 * Sync LFO — one unipolar CV sample per audio block.
 *
 * The transport supplies the position. We shape its grid phase directly
 * rather than advancing a local oscillator. A stopped transport holds the
 * waveform in place; only a grid crossing, start or reset can fire a pulse.
 */

#include "zdiv.h"
#include "zmod_io.h"
#include "ztime_grid.h"


/* Panel */

/* Saved cables address out at index zero, even with both inputs active. */
enum { OUTPUT, PHASE, SWING };
enum { PHASE_INPUT = ZTIME_ID_OPT + 1, SWING_CONTROL };
#define KNOB_CENTER 32768

static void sync_fmt(zjack_t *jack, int32_t value, char *buf)
{
    const zinst_t *inst = jack->inst;
    const struct ztime_track *t = inst ? inst->state : 0;
    unsigned id = inst ? ZTIME_ID(inst->opt[ZTIME_ID_OPT]) : 0;
    int same_id = t && t->id == id;
    zoib_result rv = !t ? ZOIB_ENOMEM : same_id ? t->result : ZOIB_OK;
    enum ztime_status status = same_id ? t->status : ZTIME_NONE;
    (void)value;

    ztime_info(ztime_label(buf, id), rv, status, t ? t->bpm : 0);
}

static void sync_init(zinst_t *inst, const uint8_t *opts)
{
    if (opts[PHASE_INPUT])
        zmod_jack_at(inst, PHASE)->knob = KNOB_CENTER;
    if (opts[SWING_CONTROL])
        zmod_jack_at(inst, SWING)->knob = KNOB_CENTER;

    zmod_jack_at(inst, OUTPUT)->fmt = sync_fmt;
    zmod_alloc_state(inst, ZALLOC_FAST, sizeof(struct ztime_track));
}


/* Grid phase to waveform */

#define PHASE_HALF  0x40000000u    /* half a cycle in Q31 */
#define CV_HIGH     0x7fffffffu

/* The sine table takes a 16-bit phase and returns a bipolar sample. */
static uint32_t sine_cv(uint32_t phase)
{
    const int32_t sample = zmod_sine(phase >> 15);
    return ((uint32_t)sample ^ 0x80000000u) >> 1;
}

/* Two straight segments through (65535 - s, s) on the stock 16-bit
 * swing curve. Keep full phase precision at neutral, including the peak. */
static uint32_t swing_phase(uint32_t phase, int32_t control)
{
    unsigned s = control < 0 ? 0 : (unsigned)control >> 15;
    if (s == KNOB_CENTER)
        return phase;
    unsigned x = phase >> 15, k = 0xffff - s;
    unsigned w;
    if (x < k)
        w = zudiv(x * s, k);
    else
        w = s ? s + zudiv((x - k) * k, s) : 0xffff;
    return w << 15;
}

static void sync_process(zinst_t *inst)
{
    struct ztime_track *t = inst->state;

    if (!t) {
        return;
    }

    enum ztime_dispatch dispatch;
    zoib_result rv = zmod_time_enter(&t->cursor, &dispatch);
    if (rv == ZOIB_OK && dispatch == ZTIME_SKIP) {
        return;
    }

    unsigned id = ZTIME_ID(inst->opt[ZTIME_ID_OPT]);
    /* Two cycles across the knob range. The center wraps to zero. */
    uint32_t offset = inst->opt[PHASE_INPUT]
        ? ((uint32_t)zmod_control(inst, PHASE) << 1) & CV_HIGH : 0;
    struct ztime_sample sample;
    struct ztime_grid_sample grid = ztime_grid_read(t, id, rv, inst->opt[ZTIME_NOTE_OPT],
        (inst->opt[ZTIME_MUL_OPT] & 7u) + 1, (inst->opt[ZTIME_DIV_OPT] & 7u) + 1, offset, &sample);
    uint32_t cv = 0;

    if (grid.status == ZTIME_MATCH) {
        if (inst->opt[SWING_CONTROL] && inst->opt[ZTIME_WAVE_OPT] != ZTIME_TRIGGER)
            grid.phase = swing_phase(grid.phase, zmod_control(inst, SWING));
        switch (inst->opt[ZTIME_WAVE_OPT]) {
        case ZTIME_TRIANGLE:
            /* Doubling the exact peak would set the sign bit. */
            cv = grid.phase < PHASE_HALF ? grid.phase : 0x80000000u - grid.phase;
            cv = cv == PHASE_HALF ? CV_HIGH : cv << 1;
            break;
        case ZTIME_SQUARE:
            cv = grid.phase < PHASE_HALF ? CV_HIGH : 0;
            break;
        case ZTIME_TRIGGER:
            cv = grid.fire ? CV_HIGH : 0;
            break;
        case ZTIME_SINE:
            cv = sine_cv(grid.phase);
            break;
        case ZTIME_SAW:
        default:
            cv = grid.phase;
            break;
        }
    }

    zmod_cv_out(inst, OUTPUT, (int32_t)cv);
}

static const struct zmod_spec sync_lfo = {
    .fid = ZOIB_FID_SYNC_LFO,
    .quality = ZOIB_GOOD,
    .name = "Sync LFO",
    .category = ZMOD_CV,
    .help = "Transport-synced modulation and trigger pulses.",

    .options = ZMOD_OPTIONS(
        [ZTIME_NOTE_OPT] = {
            .name = "note",
            .help = "Bar follows meter; all note lengths follow quarter time.",
            .values = ZMOD_VALUES("1/4", "bar", "1/1", "1/2", "1/8", "1/16", "1/32"),
            .def = ZTIME_4TH,
        },

        [ZTIME_MUL_OPT] = {
            .name = "mul",
            .help = "Cycles per span of div selected notes.",
            .values = ZMOD_VALUES("1", "2", "3", "4", "5", "6", "7", "8"),
        },

        [ZTIME_DIV_OPT] = {
            .name = "div",
            .help = "Span in the selected note or bar units.",
            .values = ZMOD_VALUES("1", "2", "3", "4", "5", "6", "7", "8"),
        },

        [ZTIME_WAVE_OPT] = {
            .name = "wave",
            .help = "Unipolar saw, triangle, square (50% duty), one-block trigger, or sine.",
            .values = ZMOD_VALUES("saw", "triangle", "square", "trigger", "sine"),
            .def = ZTIME_SAW,
        },

        [ZTIME_ID_OPT] = ZTIME_TRANSPORT_OPTION,
        [PHASE_INPUT] = {
            .name = "phase input",
            .help = "Enable phase offset CV.",
            .values = ZMOD_VALUES("off", "on"),
        },
        [SWING_CONTROL] = {
            .name = "swing control",
            .help = "Enable swing CV.",
            .values = ZMOD_VALUES("off", "on"),
        },
    ),

    .jacks = ZMOD_JACKS(
        [OUTPUT] = ZMOD_CV_OUT(
            .name = "out",
            .help = "Unipolar CV. Continuous waves hold phase while stopped; trigger stays low. Zero without valid time.",
        ),
        [PHASE] = ZMOD_CV_IN(
            .when = PHASE_INPUT, .mask = 2, .name = "phase",
            .help = "Shift by -1 to +1 cycle. Center leaves timing unchanged.",
        ),
        [SWING] = ZMOD_CV_IN(
            .when = SWING_CONTROL, .mask = 2, .name = "swing",
            .help = "Bend the waveform within each cycle. Center is neutral.",
        ),
    ),

    .callbacks = {
        .init = sync_init,
        .process = sync_process,
    },
};

ZMOD_REGISTER(sync_lfo);
