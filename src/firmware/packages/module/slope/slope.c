/* Butterworth low/high-pass using cascaded topology-preserving SVFs at 48 kHz. */

#include "zmod_io.h"
#include "zdsp.h"

/* Save files address jacks by declaration index. Keep the original
 * output at index 2 in the old three-block layout. */
enum { AUDIO_IN, CUTOFF, LEGACY_OUT, RESONANCE, AUDIO_OUT };
enum { MODE, SLOPE, RESONANCE_BLOCK };
enum { LEGACY, WITH_RESONANCE };
enum { LOW_PASS, HIGH_PASS };
enum { STATE_SHIFT = 2, MAX_SECTIONS = 4, CUTOFF_DEFAULT = 36988 };

struct section {
    int32_t ic1, ic2;
    zq31_t a1, a2, a3, half_k;
};

struct slope_state {
    struct section sections[MAX_SECTIONS];
    int32_t cutoff, resonance;
    uint8_t count;
    uint8_t mode;
};

/* Q31 damping / 2 = sin((2i+1)π / (2*order)). Put the most
 * damped section first to limit internal peaks in the cascade. */
static const zq31_t damping[][MAX_SECTIONS] = {
    { 1518500250 },
    { 1984016189, 821806413 },
    { 2106220352, 1785567396, 1193077991, 418953276 },
};

static const uint8_t section_counts[] = { 1, 2, 4 };

/* Q16 2^(i/16), including the next octave for interpolation. */
static const uint32_t exp2_steps[] = {
    65536, 68438, 71468, 74632, 77936, 81386, 84990, 88752,
    92682, 96785, 101070, 105545, 110218, 115098, 120194, 125515, 131072,
};

static int32_t cutoff_hz_q16(int32_t control)
{
    uint32_t octaves = (uint32_t)control * 10;
    unsigned step = (octaves >> 12) & 15;
    unsigned fraction = octaves & 4095;
    unsigned gain = exp2_steps[step] +
        (((exp2_steps[step + 1] - exp2_steps[step]) * fraction + 2048) >> 12);
    return zf_clamp((20 * gain) << (octaves >> 16), 20 << 16, 20000 << 16);
}

static void cutoff_fmt(zjack_t *jack, int32_t value, char *buf)
{
    (void)jack;
    /* The firmware supplies the effective value as unsigned Q0.32 bits. */
    unsigned hz = (cutoff_hz_q16((uint32_t)value >> 16) + 32768) >> 16;
    static const unsigned places[] = { 10000, 1000, 100, 10, 1 };
    char *start = buf;

    for (unsigned i = 0; i < sizeof places / sizeof places[0]; ++i) {
        unsigned digit = 0;
        while (hz >= places[i]) {
            hz -= places[i];
            ++digit;
        }
        if (digit || buf != start || places[i] == 1)
            *buf++ = '0' + digit;
    }
    *buf++ = ' ';
    *buf++ = 'H';
    *buf++ = 'z';
    *buf = 0;
}

static zq31_t sine_q31(uint32_t phase)
{
    unsigned index = phase >> 16;
    zq31_t a = zmod_sine(index);
    zq31_t b = zmod_sine(index + 1);
    return a + zf_mul_rnd(b - a, (phase & 65535) << 15);
}

/* Unsigned division for a Q30 denominator in [1, 2).
 * Return 1/den in Q31. Every doubled remainder fits an unsigned word. */
static zq31_t reciprocal(uint32_t den)
{
    uint32_t rem = 1u << 30;
    uint32_t quotient = 0;
    if (den == rem)
        return 0x7fffffff;

    for (unsigned bit = 0; bit < 31; ++bit) {
        rem <<= 1;
        quotient <<= 1;
        if (rem >= den) {
            rem -= den;
            quotient |= 1;
        }
    }
    return quotient;
}

static void update_coefficients(struct slope_state *state, unsigned slope, unsigned first)
{
    /* Half-angle phase in Q16 table steps: Hz * 65536 / (2 * 48000). */
    uint32_t phase = zf_mul_rnd(cutoff_hz_q16(state->cutoff), 1466015504);
    zq31_t sine = sine_q31(phase);
    zq31_t cosine = sine_q31((1u << 30) + phase);
    zq31_t sc = zf_mul_rnd(sine, cosine);
    zq31_t ss = zf_mul_rnd(sine, sine);
    zq31_t cc = zf_mul_rnd(cosine, cosine);

    for (unsigned i = first; i < state->count; ++i) {
        struct section *s = &state->sections[i];
        s->half_k = damping[slope][i];
        /* Resonance raises Q in the last (least damped) section only.
         * Scale its damping from 1 to 1/4 for up to 12 dB at cutoff. */
        if (i + 1 == state->count) {
            zq31_t scale = 0x7fffffff - state->resonance * 24576;
            if (state->resonance)
                s->half_k = zf_mul_rnd(s->half_k, scale);
        }
        /* Equivalent to g = tan(π f/fs) and 1/(1 + g*(g+k)),
         * with cos² folded into the numerator to avoid a large tangent. */
        uint32_t den = (1u << 30) + zf_mul_rnd(sc, s->half_k);
        zq31_t inv = reciprocal(den);
        s->a1 = zf_mul_rnd(cc, inv);
        s->a2 = zf_mul_rnd(sc, inv);
        s->a3 = zf_mul_rnd(ss, inv);
    }
}

/* Coefficients are nonnegative, so the Blackfin fractional multiply
 * cannot saturate its signed high partial early. Recover the low bits
 * separately to keep round-to-nearest-even, including for feedback gain. */
static inline int32_t filter_mul(int32_t sample, zq31_t coeff, unsigned gain_shift)
{
#ifdef ZOIB_HOST
    int32_t whole = (int32_t)(((int64_t)sample * coeff) >> 31);
#else
    int32_t whole = __builtin_bfin_mult_fr1x32x32(sample, coeff);
#endif
    uint32_t fraction = ((uint32_t)sample * coeff) & 0x7fffffffu;

    if (!gain_shift) {
        unsigned round = (fraction + 0x3fffffffu + ((uint32_t)whole & 1)) >> 31;
        return whole + (int32_t)round;
    }

    /* Double before rounding: the Q31 fraction's top bit is now the
     * integer low bit, which also decides how to resolve a tie. */
    unsigned low_bit = fraction >> 30;
    unsigned round = ((fraction & 0x3fffffffu) + 0x1fffffffu + low_bit) >> 30;
    return zf_add(whole, zf_add(whole, low_bit + round));
}

static ZDSP_INLINE void filter_block(struct section *s, int32_t *buffer, int high_pass)
{
    const zq31_t a1 = s->a1;
    const zq31_t a2 = s->a2;
    const zq31_t a3 = s->a3;
    const zq31_t half_k = s->half_k;
    int32_t ic1 = s->ic1;
    int32_t ic2 = s->ic2;

    for (unsigned i = 0; i < ZOIA_BLOCK; ++i) {
        /* Two headroom bits through the cascade. Only the final output
         * is clipped to the audio rails. */
        int32_t x = buffer[i];
        int32_t v3 = zf_sub(x, ic2);
        int32_t v1 = zf_add(filter_mul(ic1, a1, 0), filter_mul(v3, a2, 0));
        int32_t v2 = zf_add(ic2, zf_add(filter_mul(ic1, a2, 0), filter_mul(v3, a3, 0)));
        ic1 = zf_add(v1, zf_sub(v1, ic1));
        ic2 = zf_add(v2, zf_sub(v2, ic2));
        buffer[i] = high_pass ? zf_sub(zf_sub(x, v2), filter_mul(v1, half_k, 1)) : v2;
    }
    s->ic1 = ic1;
    s->ic2 = ic2;
}

static void slope_init(zinst_t *inst, const uint8_t *opts)
{
    (void)opts;
    struct slope_state *state = zmod_alloc_state(inst, ZALLOC_FAST, sizeof *state);
    zjack_t *cutoff = zmod_jack_at(inst, CUTOFF);
    cutoff->knob = CUTOFF_DEFAULT;
    cutoff->fmt = cutoff_fmt;
    if (state)
        state->cutoff = -1;
}

static int32_t smooth(int32_t previous, int32_t value)
{
    if (previous < 0)
        return value;

    int32_t delta = value - previous;
    int32_t step = (zf_abs(delta) + 7) >> 3;
    return previous + (delta < 0 ? -step : step);
}

static void slope_process(zinst_t *inst)
{
    struct slope_state *state = inst->state;
    const int32_t *in = zmod_audio_in(inst, AUDIO_IN);
    int resonance_on = inst->opt[RESONANCE_BLOCK] == WITH_RESONANCE;
    int32_t *out = zmod_audio_out(inst, resonance_on ? AUDIO_OUT : LEGACY_OUT);

    if (!state) {
        for (unsigned i = 0; i < ZOIA_BLOCK; ++i)
            out[i] = in[i];
        return;
    }

    unsigned slope = inst->opt[SLOPE];
    unsigned mode = inst->opt[MODE];
    unsigned count = section_counts[slope];
    int32_t cutoff = zf_clamp(zmod_control(inst, CUTOFF) >> 15, 0, 65535);
    int32_t resonance = resonance_on ? zf_clamp(zmod_control(inst, RESONANCE) >> 15, 0, 65535) : 0;

    if (state->count != count || state->mode != mode) {
        for (unsigned i = 0; i < MAX_SECTIONS; ++i)
            state->sections[i].ic1 = state->sections[i].ic2 = 0;
        state->count = count;
        state->mode = mode;
        state->cutoff = -1;
        state->resonance = -1;
    }
    cutoff = smooth(state->cutoff, cutoff);
    resonance = smooth(state->resonance, resonance);
    if (state->cutoff != cutoff || state->resonance != resonance) {
        unsigned first = state->cutoff == cutoff ? count - 1 : 0;
        state->cutoff = cutoff;
        state->resonance = resonance;
        update_coefficients(state, slope, first);
    }

    for (unsigned i = 0; i < ZOIA_BLOCK; ++i)
        out[i] = in[i] >> STATE_SHIFT;
    /* Specialize each loop once per block so low-pass skips feedback gain
     * and neither mode branches on filter type for each sample. */
    if (mode == HIGH_PASS) {
        for (unsigned i = 0; i < count; ++i)
            filter_block(&state->sections[i], out, 1);
    } else {
        for (unsigned i = 0; i < count; ++i)
            filter_block(&state->sections[i], out, 0);
    }
    for (unsigned i = 0; i < ZOIA_BLOCK; ++i)
        out[i] = zf_shl(out[i], STATE_SHIFT);
}

static const struct zmod_spec slope_filter = {
    .fid = ZOIB_FID_SLOPE,
    .quality = ZOIB_BAD,
    .name = "Slope Filter",
    .category = ZMOD_AUDIO,
    .help = "Butterworth low-pass or high-pass at 12, 24 or 48 dB/oct.",

    .options = ZMOD_OPTIONS(
        [MODE] = {
            .name = "mode",
            .values = ZMOD_VALUES("low-pass", "high-pass"),
            .def = LOW_PASS,
        },
        [SLOPE] = {
            .name = "slope",
            .values = ZMOD_VALUES("12 dB/oct", "24 dB/oct", "48 dB/oct"),
            .def = 1,
        },
        [RESONANCE_BLOCK] = {
            .name = "resonance",
            .help = "Off preserves the original three-block layout.",
            .values = ZMOD_VALUES("off", "on"),
            .def = WITH_RESONANCE,
        },
    ),

    .jacks = ZMOD_JACKS(
        [AUDIO_IN] = ZMOD_AUDIO_IN(.name = "audio in"),
        [CUTOFF] = ZMOD_CV_IN(
            .name = "cutoff",
            .help = "20 Hz to 20 kHz. 0.1 CV shifts cutoff by about one octave.",
        ),
        [LEGACY_OUT] = ZMOD_AUDIO_OUT(
            .name = "audio out", .when = RESONANCE_BLOCK, .mask = 1 << LEGACY,
        ),
        [RESONANCE] = ZMOD_CV_IN(
            .name = "resonance", .when = RESONANCE_BLOCK, .mask = 1 << WITH_RESONANCE,
            .help = "Boosts the cutoff region by up to 12 dB. Zero is Butterworth.",
        ),
        [AUDIO_OUT] = ZMOD_AUDIO_OUT(
            .name = "audio out", .when = RESONANCE_BLOCK, .mask = 1 << WITH_RESONANCE,
        ),
    ),

    .callbacks = {
        .init = slope_init,
        .process = slope_process,
    },
};

ZMOD_REGISTER(slope_filter);
