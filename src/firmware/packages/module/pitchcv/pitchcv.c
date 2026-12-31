/* Poly Pitch. One audio stream, up to six independently tracked pitch CVs. */
#include "zfft.h"

enum { POLYPHONY, LOWEST, GATES, GATE_MODE, RESOLUTION, DETECTION };
enum { POSITIVE, MUTE };
enum { FAST, PRECISE };
/* Append Auto to preserve detection indices in existing patches. */
enum { FUNDAMENTAL, DIRECT, PHASE, AUTO };

enum { VOICES = 6, MAX_N = 1024, HISTORY = 2*MAX_N, PEAKS = 6 + 2*VOICES };
enum { AUDIO_IN, FIRST_PITCH, FIRST_GATE = FIRST_PITCH + VOICES };
enum { WINDOW, TRANSFORM, SPECTRUM, PICK, WAIT };
enum { MATCH = 11000000 }; /* ~61 cents in Q31 CV */
enum { OCTAVE_CV = 214748365 }; /* 0.1 in Q31 CV */
enum { HIGH = 550*256, STRUM_TOP = 800*256, LAST_PARTIAL = 18 };

struct range {
    int minimum;    /* Hz Q8 */
    int log_n;      /* base FFT size */
};
static const struct range ranges[] = {
    { 7040, 10 }, { 40*256, 9 }, { 55*256, 9 },
    { 75*256, 8 }, { 110*256, 8 }, { 150*256, 7 },
};

struct peak {
    int bin, level, hz, phase_hz, cv;
    uint8_t continuing, supported, independent, ringing;
    unsigned harmonics;
};

struct voice {
    /* Store CV + 1 internally so A0 (zero CV) can occupy a voice. */
    int cv, held, pending, pending_level, confirmations, misses;
    int hz, chord, partials[LAST_PARTIAL+1];
    int settled, lower, tail_cv, tail_level;
    wide previous_band;
};

struct detector {
    uint32_t integrator[4], comb[4];
    int dc, history[HISTORY];
    unsigned write, start;
    wide fft[MAX_N];
    packed w[MAX_N];
    uint16_t reverse[MAX_N];
    int window[MAX_N];
    int level[MAX_N/4 + 2];
    uint16_t phase[MAX_N/4 + 1];
    unsigned seen[MAX_N/4 + 1], frame;

    int voices, lowest, resolution, detection, log_n, n;
    int stage, index, half, blocks, hop, phase_scale;
    struct peak peaks[PEAKS+1]; /* one extra for a missing fundamental */
    int count, total, strongest;
    int previous_total, attack, chord;
    unsigned shared, loud;
    struct peak *notes[VOICES];
    int found;
    struct voice voice[VOICES];
};

/* Four cascaded eight-sample moving averages. Integrators and combs
 * deliberately wrap modulo 2^32. Gain 8^4 restores the input shift. */
static void record(struct detector *s, const int32_t *input)
{
    for (int i = 0; i < ZOIA_BLOCK; i += 8) {
        for (int j = 0; j < 8; ++j) {
            s->integrator[0] += (uint32_t)(input[i+j] >> 12);
            for (int k = 1; k < 4; ++k)
                s->integrator[k] += s->integrator[k-1];
        }
        uint32_t x = s->integrator[3];
        for (int k = 0; k < 4; ++k) {
            uint32_t prev = s->comb[k];
            s->comb[k] = x;
            x -= prev;
        }
        /* 6 kHz, ~7.5 Hz DC blocker. Leave headroom for the unscaled FFT. */
        int ac = ((int32_t)x >> 12) - s->dc;
        s->dc += ac >> 7;
        s->history[s->write++ & (HISTORY-1)] = ac;
    }
}

/* Slice the transform across callbacks. The ring holds a second window so
 * the input can keep advancing during the bit-reversed copy. */
static void window_block(struct detector *s)
{
    if (!s->index)
        s->start = s->write - s->n;
    int shift = 10 - s->log_n;
    int end = zf_clamp(s->index + 256, 0, s->n);
    for (int k = s->index; k < end; ++k) {
        int x = s->history[(s->start + k) & (HISTORY-1)];
        int r = s->reverse[k] >> shift;
        int gain = s->window[k << shift];
#ifdef ZOIB_HOST
        int sample = zf_mul_trn(x, gain);
#else
        /* Nonnegative Hann coefficients avoid negative-rail saturation. */
        int sample = __builtin_bfin_mult_fr1x32x32(x, gain);
#endif
        s->fft[r] = (wide){sample, 0};
    }
    s->index = end;
    if (end == s->n) {
        s->index = 0;
        s->half = 1;
        s->stage = TRANSFORM;
    }
}

static void transform_block(struct detector *s)
{
    /* Up to 512 butterflies. Each chunk contains complete stages. */
    for (int work = 0; work < 512; work += s->n/2) {
        butterflies(s->fft, s->n/2, s->half, s->w);
        s->half *= 2;
        if (s->half == s->n) {
            s->stage = SPECTRUM;
            s->count = s->total = 0;
            ++s->frame;
            break;
        }
    }
}

static int magnitude(wide x, int shift)
{
    int a = zf_abs(x.r) >> shift, b = zf_abs(x.i) >> shift;
    return a > b ? a + ((3*b) >> 3) : b + ((3*a) >> 3);
}

/* Hann interpolation, offset = 2(R-L)/(L+2C+R). Compute the fractional
 * bin in Q12 without a compiler division helper, then convert to Hz Q8. */
static int frequency(const struct detector *s, int k)
{
    int l = s->level[k-1], r = s->level[k+1];
    int den = l + 2*s->level[k] + r;
    int rem = 2*zf_abs(r-l), fraction = 0;
    for (int i = 0; i < 12; ++i) {
        rem *= 2;
        fraction *= 2;
        if (rem >= den) {
            rem -= den;
            ++fraction;
        }
    }
    int bin = k*4096 + (r < l ? -fraction : fraction);
    return (bin*375) >> s->log_n;
}

/* Phase advance refines repeated peaks when adjacent Hann lobes overlap.
 * Vectoring CORDIC, one turn = 65536. The Hann sum bounds each component
 * below 2^29 before rotation. */
static int phase(wide v)
{
    static const int angles[] = {8192, 4836, 2555, 1297, 651, 326, 163, 81, 41, 20, 10, 5};
    int a = 0;
    if (v.r < 0) {
        a = 32768;
        v.r = -v.r;
        v.i = -v.i;
    }
    for (int i = 0; i < 12; ++i) {
        int x = v.r >> i, y = v.i >> i;
        if (v.i < 0) {
            v.r -= y;
            v.i += x;
            a -= angles[i];
        } else {
            v.r += y;
            v.i -= x;
            a += angles[i];
        }
    }
    return a;
}

static int estimate(struct detector *s, struct peak *p)
{
    int k = p->bin;
    int a = phase(s->fft[k]);
    int hz = frequency(s, k);
    if (s->frame > 1 && s->seen[k] == s->frame - 1) {
        int advance = (k * s->hop * 8) << (16 - s->log_n);
        int error = (int16_t)(a - s->phase[k] - advance);
        int refined = ((k * 6000 * 256) >> s->log_n) +
                      ((error * s->phase_scale) >> 16);
        if (zf_abs(refined - hz) < ((6000*128) >> s->log_n)) {
            p->phase_hz = refined;
            hz = refined;
        }
    }
    s->phase[k] = a;
    s->seen[k] = s->frame;
    return hz;
}

static int pitch_cv(unsigned hz);

static void spectrum_block(struct detector *s)
{
    int last = s->n/4 + 1; /* through 1500 Hz plus a neighbour */
    int end = zf_clamp(s->index + 64, 0, last);
    int limit = 6 + 2*s->voices;
    /* Keep the short hop's classification work within the previous
     * four-voice peak budget, including at five and six voices. */
    if (s->n == 512 && limit > 14)
        limit = 14;
    for (int k = s->index; k <= end; ++k) {
        int level = magnitude(s->fft[k], s->log_n);
        s->level[k] = level;
        s->total += level;
        if (k < 2)
            continue;
        int center = s->level[k-1];
        /* A sustained Hann peak has a neighbour sum of 1..1.2 times
         * its height. Reject broad attacks and short fret noise. */
        if (center < 128 || center <= s->level[k-2] || center < level ||
            10*(s->level[k-2] + level) > (s->voices == 1 ? 14 : 17)*center)
            continue;
        /* Keep the strongest local maxima. Store bin indices until the
         * shortlist is complete to bound the number of interpolations. */
        int j = s->count;
        while (j && s->peaks[j-1].level < center) {
            if (j < limit)
                s->peaks[j] = s->peaks[j-1];
            --j;
        }
        if (j < limit) {
            s->peaks[j] = (struct peak){.bin = k-1, .level = center};
            if (s->count < limit)
                ++s->count;
        }
    }
    s->index = end + 1;
    if (end == last) {
        int strongest = s->count ? s->peaks[0].level : 0;
        s->strongest = strongest;
        /* A sharp rise in the summed magnitudes starts a short window
         * for staggered string attacks. Reuse the existing spectrum.
         * A level rise alone never changes the legato rules. */
        if (s->attack)
            --s->attack;
        if (!s->attack)
            s->chord = 0;
        if (s->voices > 1 && s->total >= 1024 && 3*s->total > 4*s->previous_total)
            s->attack = s->n == 512 ? 8 : 4;
        s->previous_total = s->total;
        uint8_t order[PEAKS];
        int valid = 0;
        s->loud = 0;
        for (int i = 0; i < s->count; ++i) {
            struct peak *p = &s->peaks[i];
            if (64*p->level < strongest || p->level*s->n < s->total) {
                p->level = 0;
                continue;
            }
            p->hz = estimate(s, p);
            /* Allow small interpolation errors at the lower boundary. */
            int floor = ranges[s->lowest].minimum;
            if (p->hz < floor && floor - p->hz <= floor/128)
                p->hz = floor;
            if (p->hz < floor || p->hz > 1500*256) {
                p->level = 0;
                continue;
            }
            /* Refine higher partials before using them to tune a lower
             * note, regardless of which peak happens to be loudest. */
            int j = valid++;
            while (j && s->peaks[order[j-1]].hz < p->hz) {
                order[j] = order[j-1];
                --j;
            }
            order[j] = i;
        }
        for (int i = 0; i < valid; ++i) {
            struct peak *p = &s->peaks[order[i]];
            /* At a pluck the lowest peak can be several Hz off. When
             * two higher partials agree, use their common fundamental. */
            int second = 0, third = 0;
            int margin = ((6000*128) >> s->log_n) + p->hz/64;
            for (int j = 0; j < s->count; ++j) {
                struct peak *q = &s->peaks[j];
                if (!q->level || q->hz <= p->hz)
                    continue;
                if (!second && zf_abs(q->hz - 2*p->hz) < 2*margin)
                    second = q->hz/2;
                if (!third && zf_abs(q->hz - 3*p->hz) < 3*margin)
                    third = (q->hz * 5461u + 8192) >> 14;
            }
            if (second && third && zf_abs(second - third) < p->hz/64) {
                int root = (second + third)/2;
                if (root >= ranges[s->lowest].minimum)
                    p->hz = root;
            }
            p->cv = pitch_cv(p->hz) + 1;
            if (3*p->level >= strongest)
                s->loud |= 1u << order[i];
            /* A quieter sustaining string can survive a louder attack.
             * Apply a higher threshold to opening a new voice. */
            for (int j = 0; j < s->voices; ++j) {
                int cv = s->voice[j].cv;
                if (cv && zf_abs(cv - p->cv) < MATCH) {
                    p->continuing = 1;
                    p->ringing |= s->voice[j].chord;
                }
            }
            /* Once locked, follow a quieter string under a louder bass.
             * Still require a measured peak above the spectral floor. */
            p->independent = p->ringing
                ? 24*p->level >= strongest && p->level*(s->n/4) >= s->total
                : p->continuing
                ? 12*p->level >= strongest && p->level*(s->n/4) >= 3*s->total
                : 6*p->level >= strongest && p->level*(s->n/4) >= 4*s->total;
        }
        s->shared = 0;
        s->found = s->index = 0;
        s->stage = PICK;
    }
}

/* log2(f / 27.5) in Q16 by repeated squaring. In [1,2) the unsigned
 * Q15 square fits a word. One octave is 0.1 of the Q31 CV range. */
static int pitch_cv(unsigned hz)
{
    int oct = 145401; /* log2(128 / 27.5) */
    while (hz < 32768) {
        hz *= 2;
        oct -= 65536;
    }
    while (hz >= 65536) {
        hz >>= 1;
        oct += 65536;
    }
    for (int bit = 32768; bit; bit >>= 1) {
        hz = (hz*hz) >> 15;
        if (hz >= 65536) {
            hz >>= 1;
            oct += bit;
        }
    }
    return oct > 0 ? oct*3277 - ((oct*13) >> 6) : 0;
}

static int harmonic(int root, int hz, int tolerance)
{
    for (int h = 2; h <= LAST_PARTIAL; ++h) {
        int error = hz - h*root;
        if (zf_abs(error) <= hz/64 + tolerance)
            return h;
        if (error < 0)
            break;
    }
    return 0;
}

/* A plucked string can lose its fundamental long before its overtones.
 * Keep following a previously observed family when its lower peak fades.
 * A lone partial can sustain that note only if it was already present and
 * has not been struck again. A newly played octave must be able to take over. */
static void follow_decay(struct detector *s)
{
    int tolerance = (6000*64) >> s->log_n;
    for (int i = 0; i < s->voices; ++i) {
        struct voice *v = &s->voice[i];
        if (!v->cv)
            continue;

        int root = -1, tail = -1;
        for (int j = 0; j < s->count; ++j) {
            struct peak *p = &s->peaks[j];
            if (!p->level)
                continue;
            if (zf_abs(p->cv - v->cv) < MATCH) {
                root = j;
                break;
            }
            if (p->ringing)
                continue;
            int h = harmonic(v->hz, p->hz, tolerance);
            /* The last raw estimate can drift at release. Check the
             * octave against the smoothed pitch as well. */
            if (!h && s->voices > 1 && zf_abs(p->cv - v->cv - OCTAVE_CV) < MATCH)
                h = 2;
            /* Octaves and upper partials can swell as the fundamental dies away.
             * Require a clearer re-attack to promote one to a new note. */
            int swell = s->voices > 1 && (h == 2 || p->hz >= HIGH);
            if (h && p->independent &&
                p->level <= v->partials[h] + (swell ? v->partials[h] : v->partials[h]/2))
                tail = j;
        }
        if (root >= 0)
            continue;
        if (tail >= 0) {
            /* Leave the spectrum intact for the strength and attack tests. */
            struct peak *p = &s->peaks[tail];
            p->hz = v->hz;
            p->cv = v->cv;
            p->continuing = 1;
            p->supported = 1;
        }
    }
}

/* Try the second and third partials of the strongest peaks as anchors.
 * A fifth by itself (2:3) is ambiguous. Without a measured fundamental,
 * require three distinct partials including evidence outside both the
 * octave and the third harmonic's own series. */
static void missing_root(struct detector *s)
{
    if (s->count < 3)
        return;
    int best = 0, score = 0;
    int tolerance = (6000*32) >> s->log_n;
    for (int i = 0; i < s->count && i < 6; ++i) {
        struct peak *a = &s->peaks[i];
        if (!a->independent)
            continue;
        for (int h = 2; h <= 3; ++h) {
            int root = h == 2 ? a->hz/2 : (int)((a->hz * 5461u + 8192) >> 14);
            if (root < ranges[s->lowest].minimum)
                continue;
            unsigned mask = 0;
            int count = 0, sum = 0, reject = 0;
            for (int j = 0; j < s->count; ++j) {
                struct peak *q = &s->peaks[j];
                if (!q->level)
                    continue;
                if (zf_abs(q->hz - root) <= tolerance + root/32) {
                    reject = 1; /* the fundamental was measured directly */
                    break;
                }
                if (q->level*10 < s->peaks[0].level)
                    continue;
                int n = q->hz > root ? harmonic(root, q->hz, tolerance) : 0;
                if (n && q->ringing) {
                    reject = 1;
                    break;
                }
                /* Strong unrelated peaks mean several strings may be
                 * sharing partials. Prefer their measured notes over
                 * inventing a common bass note under the chord. */
                if (!n && s->voices > 1 && 3*q->level >= s->strongest) {
                    reject = 1;
                    break;
                }
                if (n && !(mask & (1u << n))) {
                    mask |= 1u << n;
                    ++count;
                    sum += q->level;
                }
            }
            /* Orders coprime to both 2 and 3, up to the search limit. */
            unsigned distinct = (1u<<5) | (1u<<7) | (1u<<11) | (1u<<13) | (1u<<17);
            /* A high major voicing can look like partials 3, 4 and 5
             * of a nonexistent bass note. Favor the measured pitches
             * on attack when there is no second partial. */
            unsigned major = (1u<<3) | (1u<<4) | (1u<<5);
            if (s->attack && !(mask & (1u<<2)) && (mask & major) == major)
                continue;
            if (!reject && count >= 3 && (mask & distinct) && sum > score) {
                score = sum;
                best = root;
            }
        }
    }
    if (best)
        s->peaks[s->count++] = (struct peak){
            .hz = best, .cv = pitch_cv(best) + 1, .level = score/4,
            .independent = 1, .supported = 1,
        };
}

/* The complex FFT already supplies a narrow-band I/Q pair per peak.
 * Use magnitudes during an attack. Once phase history is available,
 * veto a low root if a strong partial rotates independently of the
 * dominant peak. A ringing treble voice also takes priority. */
static void phase_family(struct detector *s)
{
    const struct peak *lead = s->peaks;
    if (s->voices < 2 || s->count < 3 || !lead->independent ||
        lead->hz > 480*256)
        return;
    int anchor = lead->hz;
    int tolerance = (6000*32) >> s->log_n;
    /* Try orders 2..4 of the loudest peak. Q14 reciprocal for 1/3. */
    for (int h = 2; h <= 4; ++h) {
        int root = h == 2 ? anchor/2 : h == 4 ? anchor/4 :
                   (int)((anchor * 5461u + 8192) >> 14);
        if (root < ranges[s->lowest].minimum || root > 120*256)
            continue;
        unsigned mask = 0;
        int index = -1, count = 0, conflict = 0, odd = 0, even = 0;
        for (int j = 0; j < s->count; ++j) {
            const struct peak *p = &s->peaks[j];
            if (!p->level)
                continue;
            if (p->ringing) {
                conflict = 1;
                break;
            }
            int hz = p->hz;
            int order = zf_abs(hz - root) < root/32 ? 1 : harmonic(root, hz, tolerance);
            if (!order) {
                if (p->independent || 5*p->level >= lead->level)
                    conflict = 1;
                continue;
            }
            if (mask & (1u << order))
                continue;
            if (order == 1) {
                index = j;
            } else {
                if (12*p->level < lead->level)
                    continue;
                ++count;
                if (order & 1)
                    odd = 1;
                else
                    even = 1;
            }
            mask |= 1u << order;
            /* Compare the two raw phase advances before magnitude-based
             * tuning. Cross multiplication avoids a division. Allow 0.78%
             * plus 0.375 Hz in Q8 for vibrato and string inharmonicity. */
            if (order >= 2 && p->phase_hz && lead->phase_hz && 3*p->level >= lead->level &&
                zf_abs(h*p->phase_hz - order*lead->phase_hz) > h*(hz/128 + 96)) {
                conflict = 1;
                break;
            }
        }
        /* A major chord can supply partials 2..6. Without a measured
         * root, require an additional high odd partial outside that set. */
        unsigned rare = (1u<<7) | (1u<<11) | (1u<<13) | (1u<<17);
        int measured = index >= 0 && odd && even &&
                       36*s->peaks[index].level >= lead->level;
        if (conflict || (!measured && (count < 3 || !(mask & rare))))
            continue;
        if (index >= 0 && s->peaks[index].independent)
            return;
        if (index < 0)
            index = s->count++;
        /* Explicit stores keep the DSP independent of stock memset. */
        struct peak *bass = &s->peaks[index];
        bass->level = lead->level/2;
        bass->hz = root;
        bass->cv = pitch_cv(root) + 1;
        bass->phase_hz = bass->bin = 0;
        bass->independent = bass->supported = 1;
        bass->continuing = bass->ringing = 0;
        bass->harmonics = 0;
        return;
    }
}

static void classify(struct detector *s)
{
    if (s->detection == FUNDAMENTAL)
        missing_root(s);
    else if (s->detection == PHASE)
        phase_family(s);
    follow_decay(s);
    /* Reuse the harmonic relationships across voice passes. */
    int tolerance = (6000*64) >> s->log_n;
    for (int i = 0; i < s->count; ++i) {
        struct peak *root = &s->peaks[i];
        if (!root->level)
            continue;
        for (int j = 0; j < s->count; ++j) {
            struct peak *q = &s->peaks[j];
            if (q->level && q->hz > root->hz && harmonic(root->hz, q->hz, tolerance))
                root->harmonics |= 1u << j;
        }
    }
}

/* One pass per requested voice. Credit a fundamental for its overtones,
 * then remove that family before looking for another independent note. */
static int pick(struct detector *s)
{
    int best = -1, score = 0;
    for (int i = 0; i < s->count; ++i) {
        const struct peak *p = &s->peaks[i];
        if (!p->level)
            continue;
        int weight = p->level, support = 0;
        unsigned mask = p->harmonics;
        for (int j = 0; mask; ++j, mask >>= 1) {
            if ((mask & 1) && s->peaks[j].level && !s->peaks[j].ringing) {
                weight += s->peaks[j].level;
                if (s->peaks[j].independent)
                    ++support;
            }
        }
        /* In Direct, a weak peak cannot borrow the strength of louder
         * strings to become their root. Fundamental allows this unless
         * other loud peaks contradict that family during a strum. */
        if (!p->independent && support && (s->detection != FUNDAMENTAL ||
            (s->chord && !p->continuing && (s->loud & ~p->harmonics))))
            continue;
        /* A weak measured root can explain multiple strong partials even
         * if it could not open a gate on its own. */
        if (!p->independent && support < (p->continuing ? 1 : 2)) {
            /* Admit quieter strings only after two ordinary picks.
             * Leave the first two passes unchanged for legato. */
            if (!s->attack || s->found < 2 || support || p->continuing ||
                p->hz >= STRUM_TOP || 8*p->level < s->strongest ||
                p->level*(s->n/4) < 3*s->total)
                continue;
        }
        if (p->continuing)
            weight += weight/4;
        if (weight > score) {
            best = i;
            score = weight;
        }
    }
    if (best < 0)
        return 0;
    s->notes[s->found++] = &s->peaks[best];
    s->peaks[best].level = 0;
    for (int i = 0; i < s->count; ++i) {
        struct peak *q = &s->peaks[i];
        if (q->level && (s->peaks[best].harmonics & (1u << i))) {
            /* A later bass string must not consume an established
             * treble voice. Save strong shared peaks until we know
             * whether the rest of this attack qualifies as a chord. */
            if (q->ringing)
                continue;
            if (s->attack && s->peaks[best].bin && q->bin && q->hz < STRUM_TOP &&
                q->hz <= 4*s->peaks[best].hz + q->hz/32 &&
                3*q->level >= 2*s->strongest)
                s->shared |= 1u << i;
            if (q->independent)
                s->peaks[best].supported = 1;
            q->level = 0;
        }
    }
    return 1;
}

/* Bin step in Q14. 1398 approximates 2^24 / 12000. */
static int bin_step(const struct detector *s, int hz)
{
    return (hz * 1398) >> (17 - s->log_n);
}

/* Compare one cycle of the isolated fundamental with the previous
 * frame, using Repitch's sum of absolute differences / total amplitude.
 * The real and imaginary FFT components give the waveform at quarter
 * periods (the other half is their negation). Advance the reference by
 * the expected phase over the hop, so other strings need not repeat.
 * Called only for an established chord voice with no assigned peak. */
static int still_ringing(const struct detector *s, const struct voice *v, int step, int k)
{
    int level = s->level[k];
    /* Reject silence, spectral leakage and the flank of a louder peak. */
    if (level < 128 || 64*level < s->strongest || level*(s->n/2) < s->total ||
        4*s->level[k-1] > 5*level || 4*s->level[k+1] > 5*level)
        return 0;

    /* Both polyphonic hops span 3/16 of the window. Convert Q14 bins
     * to a 1024-step turn and conjugate the FFT's negative rotation. */
    int turn = (3*step + 128) >> 8;
    packed w = s->w[512 + (turn & 511)];
    /* Keep enough precision for quiet tails. Reject a large previous
     * peak before the two Q15 products to keep their sum in range. */
    int a = v->previous_band.r >> 12, b = v->previous_band.i >> 12;
    if (zf_abs(a) > 16383 || zf_abs(b) > 16383)
        return 0;
    int r = (a*w.r + b*w.i) >> 15;
    int i = (b*w.r - a*w.i) >> 15;
    if (turn & 512) {
        r = -r;
        i = -i;
    }
    int x = s->fft[k].r >> 12, y = s->fft[k].i >> 12;
    /* A plucked string can lose much of its amplitude within one
     * Precise hop. Allow a falling envelope at the predicted phase. */
    int current = zf_abs(x) + zf_abs(y);
    int predicted = zf_abs(r) + zf_abs(i);
    if (4*current < 3*predicted) {
        r = (3*r) >> 2;
        i = (3*i) >> 2;
        predicted = zf_abs(r) + zf_abs(i);
    }
    int error = zf_abs(r-x) + zf_abs(i-y);
    return 5*error < predicted + current;
}

static int possible_partials(const struct detector *s, int a, int b)
{
    int lo = a < b ? a : b, hi = a < b ? b : a;
    return lo >= 2*ranges[s->lowest].minimum && zf_abs(3*lo - 2*hi) < lo/16;
}

/* The FFT extends to 3 kHz even though the pitch search stops at 1.5 kHz.
 * Check the nearest octave bin for evidence of a separately played high
 * string. This costs one magnitude per candidate, no second transform. */
static int octave_present(const struct detector *s, const struct peak *p)
{
    int k = (bin_step(s, p->hz) + 4096) >> 13;
    if (k >= s->n/2)
        return 0;
    int level = magnitude(s->fft[k], s->log_n);
    return level >= 128 && 10*level >= s->level[p->bin];
}

static void screen_new(struct detector *s, int playing)
{
    /* A legato transition can briefly show both the departing and
     * arriving peak. Require two new notes beyond a ringing string.
     * After qualification allow the rest of the strum to follow. */
    if (s->found < 2)
        s->chord = 0;
    if (s->attack && !s->chord && s->found >= (playing ? 3 : 2)) {
        int fresh = 0;
        for (int i = 0; i < s->found; ++i)
            fresh += !s->notes[i]->continuing && s->notes[i]->hz < STRUM_TOP;
        s->chord = fresh >= 2;
    }
    unsigned reject = 0;
    for (int i = 0; i < s->found; ++i) {
        struct peak *p = s->notes[i];
        if (p->continuing || p->supported)
            continue;
        /* After the leading note, require a stronger isolated peak.
         * Rank is by evidence this frame, independent of jack number. */
        if (p->hz < HIGH || (s->chord && p->hz < STRUM_TOP)) {
            if (i && !s->chord && (!p->independent || 4*s->level[p->bin] < s->strongest))
                reject |= 1u << i;
            continue;
        }
        /* A simultaneous high fifth can be the second and third
         * partials of one fading string, even during a strum. */
        if (octave_present(s, p)) {
            p->supported = 1;
            continue;
        }
        if (3*s->level[p->bin] < s->strongest)
            reject |= 1u << i;
        for (int j = 0; j < s->found; ++j) {
            int hz = s->notes[j]->hz;
            if (j != i && hz >= HIGH && possible_partials(s, p->hz, hz))
                reject |= 1u << i;
        }
    }
    int keep = 0;
    for (int i = 0; i < s->found; ++i)
        if (!(reject & (1u << i)))
            s->notes[keep++] = s->notes[i];
    /* Independent strings get first choice. Fill only spare voices
     * with octave-related candidates, still subject to confirmation. */
    if (s->chord) {
        unsigned mask = s->shared;
        for (int i = 0; mask && keep < s->voices; ++i, mask >>= 1)
            if (mask & 1)
                s->notes[keep++] = &s->peaks[i];
    }
    s->found = keep;
}

/* The returning fundamental may be detuned by a few Hz as the window
 * crosses a transition. Widen the match only after a suspected octave. */
static int match_limit(const struct voice *v)
{
    if (v->cv && v->pending && zf_abs(v->pending - v->cv - OCTAVE_CV) < MATCH)
        return MATCH + MATCH/2;
    return MATCH;
}

/* Follow decay immediately, but retain the pre-attack reference across
 * the several overlapping windows of a pluck. */
static int decay_level(int previous, int level)
{
    return level > previous ? previous + (level - previous)/8 : level;
}

/* A fading string can expose a previously quiet octave as the rest of
 * the chord dies away. Compare its absolute level with its own history,
 * before assigning it to a gate. Leave already sounding octaves alone. */
static void screen_octaves(struct detector *s, int active)
{
    unsigned reject = 0;
    /* Steady chords usually have no new candidates. */
    int first = 0;
    while (first < s->found && s->notes[first]->continuing)
        ++first;
    for (int i = 0; i < s->voices; ++i) {
        struct voice *v = &s->voice[i];
        int tail = v->tail_cv;
        v->tail_cv = 0;
        if (first == s->found || s->chord)
            continue;
        int protect = v->cv && v->settled >= 4 && (v->chord || active >= 3);
        if (!protect && !tail)
            continue;
        for (int j = first; j < s->found; ++j) {
            const struct peak *p = s->notes[j];
            if (p->continuing)
                continue;
            int previous;
            if (tail && zf_abs(p->cv - tail) < MATCH)
                previous = v->tail_level;
            else if (protect && zf_abs(zf_abs(p->cv - v->cv) - OCTAVE_CV) < MATCH)
                previous = p->cv < v->cv ? v->lower : v->partials[2];
            else
                continue;
            /* An actual pluck can be local to one string. Let it
             * finish normal confirmation even as the attack subsides. */
            int level = p->bin ? s->level[p->bin] : 0;
            if (level > 2*previous || (v->pending && zf_abs(p->cv - v->pending) < MATCH))
                continue;
            reject |= 1u << j;
            /* Remember a continuous tail across the old gate's release
             * so it cannot immediately reopen on a spare voice. */
            v->tail_cv = p->cv;
            v->tail_level = decay_level(previous, level);
        }
    }
    if (reject) {
        int keep = 0;
        for (int i = 0; i < s->found; ++i)
            if (!(reject & (1u << i)))
                s->notes[keep++] = s->notes[i];
        s->found = keep;
    }
}

/* Reserve continuing notes first, even when their relative levels swap.
 * Confirm new pitches before opening gates. Bridge short dropouts. */
static void track(struct detector *s)
{
    enum { CONTINUING, OCTAVE, PENDING, LEGATO, EMPTY, REPLACE };
    struct peak *assigned[VOICES] = {0};
    int playing = 0;
    int short_hop = s->n == 512 && s->voices > 1;
    for (int i = 0; i < s->voices; ++i)
        playing += !!s->voice[i].cv;
    if (s->voices > 1) {
        screen_new(s, playing);
        screen_octaves(s, playing);
    }
    /* A pair at 2:3 could be a fifth or the start of one string.
     * Give a faint root one more hop to emerge before sounding both. */
    int ambiguous = !playing && s->found == 2 && s->n == 512 &&
                    possible_partials(s, s->notes[0]->hz, s->notes[1]->hz);
    for (int pass = CONTINUING; pass <= REPLACE; ++pass) {
        /* An octave candidate belongs to the disappearing note until
         * confirmed. For a single legato change reuse its gate too, so
         * release hysteresis cannot leave two VCAs sounding together. */
        if (pass == LEGATO) {
            int old = 0, fresh = 0;
            for (int i = 0; i < s->voices; ++i)
                old += !assigned[i] && s->voice[i].cv;
            for (int j = 0; j < s->found; ++j)
                fresh += !!s->notes[j];
            if (old != 1 || fresh != 1)
                continue;
        }
        for (int j = 0; j < s->found; ++j) {
            if (!s->notes[j])
                continue;
            int note = s->notes[j]->cv;
            int best = -1, distance = 2*MATCH;
            for (int i = 0; i < s->voices; ++i) {
                struct voice *v = &s->voice[i];
                if (assigned[i])
                    continue;
                if (pass >= LEGATO) {
                    if (pass == REPLACE || (pass == LEGATO ? !!v->cv : !v->cv)) {
                        best = i;
                        break;
                    }
                } else {
                    int target = pass == PENDING ? v->pending : v->cv;
                    int d = zf_abs(target - note);
                    if (pass == OCTAVE)
                        d = zf_abs(d - OCTAVE_CV);
                    int limit = pass == CONTINUING ? match_limit(v) : MATCH;
                    if (target && d < limit && d < distance) {
                        distance = d;
                        best = i;
                    }
                }
            }
            if (best >= 0) {
                assigned[best] = s->notes[j];
                s->notes[j] = 0;
            }
        }
    }
    for (int i = 0; i < s->voices; ++i) {
        struct voice *v = &s->voice[i];
        int note = assigned[i] ? assigned[i]->cv : 0;
        int was_active = v->cv;
        if (note && v->cv && zf_abs(v->cv - note) < match_limit(v)) {
            int delta = note - v->cv;
            /* Ignore sub-cent wobble. Smooth small corrections more than bends. */
            if (zf_abs(delta) > 175000)
                v->cv += zf_abs(delta) < 2700000 ? delta / 4 : delta / 2;
            v->pending = v->confirmations = v->misses = 0;
        } else {
            int bare = note && !assigned[i]->supported;
            int high = bare && s->voices > 1 && assigned[i]->hz >= HIGH;
            int octave = note && v->cv && s->voices > 1 &&
                         zf_abs(note - v->cv - OCTAVE_CV) < MATCH;
            int added = playing && !v->cv;
            int level = bare ? s->level[assigned[i]->bin] : 0;
            int strum = s->chord && note && !v->cv && assigned[i]->hz < STRUM_TOP;
            /* Demand tighter tuning of quiet additions. Loud low
             * strings can be a few Hz sharp during a chord attack. */
            int tight = high || octave || (added && !strum && bare && 2*level < s->strongest);
            /* A short touch can span several overlapping windows. Don't
             * open a gate on its falling edge. */
            if (!note || !v->pending ||
                zf_abs(v->pending - note) >= (tight ? MATCH/2 : MATCH) ||
                (bare && (added || octave) && 4*level < 3*v->pending_level))
                v->confirmations = 0;
            v->pending = note;
            v->pending_level = level;
            int extra = ambiguous || added || (short_hop && playing && bare);
            if (octave || high || (added && bare))
                extra = short_hop ? 2 : 1;
            if (strum)
                extra = ambiguous || (short_hop && bare && (high || 4*level < s->strongest));
            /* Keep the old gate through the octave decision, including
             * a falling partial. Silence retains the normal release. */
            int release = 2 + short_hop, sustain = 0;
            if (octave)
                release += 1 + short_hop;
            else if (high && v->confirmations)
                ++release;
            else if (v->cv && v->chord && !note) {
                int step = bin_step(s, v->hz);
                int k = (step + 8192) >> 14;
                /* Similarity can maintain this gate, never open a new
                 * one, move the pitch or override an assigned note. */
                sustain = still_ringing(s, v, step, k);
                /* Allow a short dropout if there is still energy here. */
                if (s->level[k] >= 128 && 32*s->level[k] >= s->strongest &&
                    s->level[k]*(s->n/4) >= s->total)
                    release += short_hop ? 3 : 1;
            } else if (short_hop && v->cv && !s->found && v->misses == 2) {
                /* Overlapping peaks can briefly fail the shape test.
                 * Bridge one hop only with energy at this voice's pitch. */
                int k = (bin_step(s, v->hz) + 8192) >> 14;
                if (s->level[k] >= 128 && 12*s->level[k] >= s->total)
                    ++release;
            }
            if (sustain) {
                v->misses = 0;
            } else if (note && ++v->confirmations >= 2 + extra) {
                v->cv = note;
                v->pending = v->confirmations = v->misses = 0;
            } else if (v->cv && ++v->misses >= release) {
                v->cv = 0;
            }
        }
        if (v->cv) {
            v->held = v->cv - 1;
            if (!v->misses && assigned[i]) {
                v->hz = assigned[i]->hz;
                int step = bin_step(s, v->hz);
                int same = was_active && zf_abs(was_active - v->cv) < MATCH;
                /* Require about 64 ms of tracked pitch before guarding
                 * a chord member. Follow rises slowly as for partials. */
                if (!same)
                    v->settled = 0;
                if (v->settled < 4)
                    v->settled += short_hop ? 1 : 2;
                int lower = s->level[(step + 16384) >> 15];
                v->lower = same ? decay_level(v->lower, lower) : lower;
                /* A transient overtone can pass confirmation before
                 * its root resolves. Protect quieter notes only after
                 * they survive another independent analysis frame. */
                int strong = 3*s->level[assigned[i]->bin] >= 2*s->strongest;
                /* A later string misses the strum window. Require a
                 * settled, independent peak alongside another voice.
                 * A partial remapped by follow_decay is not a new root. */
                int late = !s->chord && playing >= 2 && s->found >= 2 &&
                           v->settled >= 4 && assigned[i]->independent &&
                           assigned[i]->bin == ((step + 8192) >> 14);
                v->chord = (same && v->chord) ||
                           late ||
                           (s->chord && s->found >= 3 && assigned[i]->bin &&
                            assigned[i]->hz < STRUM_TOP && (same || strong));
                for (int h = 2; h <= LAST_PARTIAL; ++h) {
                    int k = (step*h + 8192) >> 14;
                    int level = k <= s->n/4 ? s->level[k] : 0;
                    /* A small error in the fading root can move its
                     * predicted octave across an FFT bin boundary. */
                    if (h == 2 && s->voices > 1 && k > 0 && k < s->n/4) {
                        if (s->level[k-1] > level)
                            level = s->level[k-1];
                        if (s->level[k+1] > level)
                            level = s->level[k+1];
                    }
                    v->partials[h] = same ? decay_level(v->partials[h], level) : level;
                }
            }
            if (v->chord)
                v->previous_band = s->fft[(bin_step(s, v->hz) + 8192) >> 14];
        }
    }
}

static int16_t twiddle(unsigned phase)
{
    return zf_add(zmod_sine((uint16_t)phase), 32768) >> 16;
}

static void pitch_init(zinst_t *inst, const uint8_t *opts)
{
    (void)opts;
    struct detector *s = zmod_alloc_state(inst, ZALLOC_SDRAM, sizeof *s);
    if (!s)
        return;
    for (int h = 1, step = 32768; h < MAX_N; h *= 2, step >>= 1)
        for (int k = 0; k < h; ++k)
            s->w[h+k] = (packed){twiddle(16384-k*step), twiddle(-k*step)};
    for (int k = 0; k < MAX_N; ++k) {
        s->reverse[k] = (s->reverse[k/2] >> 1) + (k & 1)*(MAX_N/2);
        s->window[k] = 0x3fffffff - (zmod_sine(16384 + k*64) >> 1);
    }
}

static void pitch_process(zinst_t *inst)
{
    struct detector *s = inst->state;
    int voices = inst->opt[POLYPHONY] + 1, lowest = inst->opt[LOWEST];
    int resolution = inst->opt[RESOLUTION];
    int detection = inst->opt[DETECTION];
    if (detection == AUTO)
        detection = voices == 1 ? FUNDAMENTAL : PHASE;
    if (s) {
        if (s->voices != voices || s->lowest != lowest || s->resolution != resolution ||
            s->detection != detection) {
            s->voices = voices;
            s->lowest = lowest;
            s->resolution = resolution;
            s->detection = detection;
            s->previous_total = s->attack = s->chord = 0;
            /* Preserve the adaptive mono path in Fast. All polyphonic
             * voice counts share the same window at each resolution. */
            s->log_n = resolution == PRECISE ? 10 :
                       voices == 1 ? ranges[lowest].log_n : 9;
            s->blocks = 0;
            s->frame += 2; /* invalidate phase matches */
            s->n = 1 << s->log_n;
            /* Hop in audio blocks and phase-to-Hz Q8 factor in Q16.
             * 6000 Hz * 256 / (65536 phase steps * 8 samples * hop). */
            static const struct { int hop, scale; } plan[] = {
                {10, 192000/10}, {12, 192000/12}, {12, 192000/12}, {24, 192000/24},
            };
            s->hop = plan[s->log_n-7].hop;
            s->phase_scale = plan[s->log_n-7].scale;
            s->stage = WINDOW;
            s->index = 0;
            for (int i = 0; i < VOICES; ++i) {
                struct voice *v = &s->voice[i];
                /* A newly confirmed note initializes its spectral history.
                 * Clearing the whole struct would import stock memset. */
                v->cv = v->held = 0;
                v->pending = v->pending_level = v->confirmations = v->misses = 0;
                v->chord = v->tail_cv = 0;
            }
        }
        record(s, zmod_audio_in(inst, AUDIO_IN));
        ++s->blocks;
        if (s->stage == WINDOW)
            window_block(s);
        else if (s->stage == TRANSFORM)
            transform_block(s);
        else if (s->stage == SPECTRUM)
            spectrum_block(s);
        else if (s->stage == PICK) {
            if (!s->found)
                classify(s);
            /* A 512-point frame leaves three of twelve blocks for up
             * to six passes. A 1024-point frame leaves six of 24. */
            int budget = s->n == 512 ? 2 : 1;
            while (budget--) {
                if (!pick(s) || s->found == voices) {
                    track(s);
                    s->stage = WAIT;
                    break;
                }
            }
        }
        /* Fixed hop per FFT size. Unused voice passes save work instead
         * of triggering extra transforms when fewer notes are playing. */
        if (s->stage == WAIT && s->blocks >= s->hop) {
            s->blocks = 0;
            s->stage = WINDOW;
        }
    }
    int gates = inst->opt[GATES];
    for (int i = 0; i < voices; ++i) {
        /* Hold through a gated release so an envelope tail stays in tune. */
        int held = s && (i < gates || s->voice[i].cv);
        zmod_cv_out(inst, FIRST_PITCH+i, held ? s->voice[i].held : 0);
    }
    for (int i = 0; i < gates; ++i) {
        int on = s && i < voices && s->voice[i].cv;
        int mute = inst->opt[GATE_MODE] == MUTE;
        int gate = mute ? (on ? 0 : -0x7fffffff) : (on ? 0x7fffffff : 0);
        zmod_cv_out(inst, FIRST_GATE+i, gate);
    }
}

static const struct zmod_spec poly_pitch = {
    .fid = ZOIB_FID_PITCHCV,
    .quality = ZOIB_UGLY,
    .name = "Poly Pitch",
    .category = ZMOD_ANALYSIS,
    .help = "Track independent notes from one audio input. Optional gates hold pitch on release.",
    .options = ZMOD_OPTIONS(
        [POLYPHONY] = {
            .name = "polyphony",
            .help = "One pitch CV per voice. Use fewer voices to save DSP.",
            .values = ZMOD_VALUES("1", "2", "3", "4", "5", "6"),
            .def = 0,
        },
        [LOWEST] = {
            .name = "lowest freq",
            .help = "Set just below the lowest expected note. Bass needs a longer window.",
            .values = ZMOD_VALUES("27.5 Hz", "40 Hz", "55 Hz", "75 Hz", "110 Hz", "150 Hz"),
            .def = 3,
        },
        [GATES] = {
            .name = "gate outputs",
            .help = "Match polyphony for one gate per pitch. Extra gates stay inactive.",
            .values = ZMOD_VALUES("off", "1", "2", "3", "4", "5", "6"),
            .def = 0,
        },
        [GATE_MODE] = {
            .name = "gate mode",
            .help = "Gate is 0 to 1. Mute adds -1 to an existing VCA envelope when idle.",
            .values = ZMOD_VALUES("gate", "mute"),
            .def = POSITIVE,
        },
        [RESOLUTION] = {
            .name = "resolution",
            .help = "Fast for responsive chords. Precise for bass or close notes, with more delay.",
            .values = ZMOD_VALUES("Fast", "Precise"),
            .def = FAST,
        },
        [DETECTION] = {
            .name = "detection",
            .help = "Auto uses Fundamental for one voice and Phase for two to six voices.",
            .values = ZMOD_VALUES("Fundamental", "Direct", "Phase", "Auto"),
            .def = AUTO,
        },
    ),
    .jacks = ZMOD_JACKS(
        [AUDIO_IN] = ZMOD_AUDIO_IN(.name = "audio in"),
        [FIRST_PITCH] = ZMOD_CV_OUT(.name = "pitch 1"),
        ZMOD_CV_OUT(.name = "pitch 2", .when = POLYPHONY, .mask = 0x3e),
        ZMOD_CV_OUT(.name = "pitch 3", .when = POLYPHONY, .mask = 0x3c),
        ZMOD_CV_OUT(.name = "pitch 4", .when = POLYPHONY, .mask = 0x38),
        ZMOD_CV_OUT(.name = "pitch 5", .when = POLYPHONY, .mask = 0x30),
        ZMOD_CV_OUT(.name = "pitch 6", .when = POLYPHONY, .mask = 0x20),
        [FIRST_GATE] = ZMOD_CV_OUT(.name = "gate 1", .when = GATES, .mask = 0x7e),
        ZMOD_CV_OUT(.name = "gate 2", .when = GATES, .mask = 0x7c),
        ZMOD_CV_OUT(.name = "gate 3", .when = GATES, .mask = 0x78),
        ZMOD_CV_OUT(.name = "gate 4", .when = GATES, .mask = 0x70),
        ZMOD_CV_OUT(.name = "gate 5", .when = GATES, .mask = 0x60),
        ZMOD_CV_OUT(.name = "gate 6", .when = GATES, .mask = 0x40),
    ),
    .callbacks = { .init = pitch_init, .process = pitch_process },
};

ZMOD_REGISTER(poly_pitch);
