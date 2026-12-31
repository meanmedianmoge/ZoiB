/* Run from the ZoiB root.
 * cc -std=c11 -O2 -DZOIB_HOST -Isrc/firmware/include -Isrc/firmware/native \
 *    -Isrc/firmware/lib -Isrc/shared test/pitchcv.c src/firmware/native/firmware.c \
 *    src/firmware/packages/system/zbase/proxy.c -lm -o /tmp/zoib-pitchcv-test \
 *    && /tmp/zoib-pitchcv-test
 */
#if !defined(ZOIB_HOST) || defined(NDEBUG)
#error This test requires the native host with assertions enabled.
#endif
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "zoia.h"
#include "zbase_private.h"

#ifdef __APPLE__
#undef ZMOD_SECTION
#define ZMOD_SECTION "__DATA,zmods"
#endif
#include "../src/firmware/packages/module/pitchcv/pitchcv.c"

static zinst_t inst;
static int sample;

static void start_gated(int voices, int lowest, int gates, int mode)
{
    uint8_t opts[ZOIA_NOPTS];
    zmod_defaults(&zmod_rec_poly_pitch, opts);
    assert(opts[POLYPHONY] == 0 && opts[LOWEST] == 3 && opts[7] == ZOIB_FID_PITCHCV);
    assert(RESOLUTION == 4 && FAST == 0 && opts[RESOLUTION] == FAST);
    assert(DETECTION == 5 && opts[DETECTION] == AUTO);
    opts[POLYPHONY] = voices-1;
    opts[LOWEST] = lowest;
    assert(!opts[GATES] && !opts[GATE_MODE]);
    opts[GATES] = gates;
    opts[GATE_MODE] = mode;
    inst = (zinst_t){.desc = zmod_proxy_desc()};
    assert(inst.desc->init(&inst, opts) == 2*VOICES + 1);
    for (int i = 1; i <= VOICES; ++i)
        assert(!!zmod_jack_at(&inst, i) == (i <= voices));
    for (int i = 0; i < VOICES; ++i)
        assert(!!zmod_jack_at(&inst, FIRST_GATE+i) == (i < gates));
    sample = 0;
}

static void start(int voices, int lowest)
{
    start_gated(voices, lowest, 0, POSITIVE);
}

static void stop(void)
{
    while (inst.jacks) {
        zlist_t *node = inst.jacks;
        inst.jacks = node->next;
        fw_jack_free(node->item);
        fw_free(node);
    }
    zmod_free(&inst);
    fw_free(inst.state);
    assert(!zmod_bad_blocks);
}

struct tone { double hz, level; };

static void feed(int blocks, const struct tone *tones, int count)
{
    while (blocks--) {
        for (int i = 0; i < ZOIA_BLOCK; ++i, ++sample) {
            double x = 0;
            for (int j = 0; j < count; ++j)
                x += tones[j].level * sin(6.283185307179586 * tones[j].hz * sample / 48000);
            assert(fabs(x) < 1);
            zmod_jack_at(&inst, 0)->buf[i] = (int32_t)(x * INT32_MAX);
        }
        inst.desc->process(&inst);
    }
}

#define PLAY(n, ...) feed(n, (const struct tone[]){__VA_ARGS__}, \
    sizeof((const struct tone[]){__VA_ARGS__}) / sizeof(struct tone))

static double hz(int output)
{
    int cv = zmod_jack_at(&inst, output)->cv;
    return cv ? 27.5 * exp2(cv / 214748364.8) : 0;
}

static int near(double actual, double expected, double cents)
{
    return actual > 0 && fabs(1200 * log2(actual/expected)) < cents;
}

static void check_mono(double note, int lowest)
{
    start(1, lowest);
    int lock = 0;
    for (int i = 1; i <= 375; ++i) {
        PLAY(1, {note, .2});
        if (!lock && near(hz(1), note, 10))
            lock = i;
        if (i >= 240)
            assert(near(hz(1), note, 5));
    }
    printf("%7.2f Hz first within 10 cents at %.1f ms\n", note, lock*4./3);
    feed(250, NULL, 0);
    assert(!hz(1));
    stop();
}

static void check_chord(const struct tone *notes, int count)
{
    start(count, 3);
    feed(260, notes, count);
    int outputs[VOICES] = {0};
    for (int i = 0; i < count; ++i) {
        for (int j = 1; j <= count; ++j)
            if (near(hz(j), notes[i].hz, 10))
                outputs[i] = j;
        assert(outputs[i]);
    }
    for (int b = 0; b < 150; ++b) {
        feed(1, notes, count);
        for (int i = 0; i < count; ++i)
            assert(near(hz(outputs[i]), notes[i].hz, 10));
    }
    stop();
}

static int gate(int output)
{
    return zmod_jack_at(&inst, FIRST_GATE + output - 1)->cv;
}

static void check_resolution(const struct tone *chord)
{
    for (int mode = FAST; mode <= PRECISE; ++mode) {
        int hop = mode == FAST ? 12 : 24;
        start_gated(6, 3, 6, POSITIVE);
        inst.opt[RESOLUTION] = mode;
        struct detector *s = inst.state;
        int first = 0;
        for (int b = 1; b <= 240; ++b) {
            PLAY(1, {82.41, .15}, {164.82, .25}, {247.23, .14}, {329.64, .07});
            assert(s->blocks == b % hop);
            if (!first && gate(1))
                first = b;
            if (first)
                assert(gate(1) == INT32_MAX && near(hz(1), 82.41, 10));
            for (int j = 2; j <= 6; ++j)
                assert(!gate(j));
        }
        assert(first && first <= 5*hop);
        stop();

        start_gated(6, 3, 6, POSITIVE);
        inst.opt[RESOLUTION] = mode;
        s = inst.state;
        int full = 0;
        for (int b = 1; b <= 300; ++b) {
            feed(1, chord, 6);
            /* Six simultaneous picks must still fit the scheduled hop. */
            assert(s->blocks == b % hop);
            int active = 0;
            for (int j = 1; j <= 6; ++j)
                active += gate(j) == INT32_MAX;
            if (!full && active == 6)
                full = b;
            if (full)
                assert(active == 6);
        }
        assert(full && full <= (mode == FAST ? 110 : 160));
        for (int i = 0; i < 6; ++i) {
            int matches = 0;
            for (int j = 1; j <= 6; ++j)
                matches += near(hz(j), chord[i].hz, 10);
            assert(matches == 1);
        }
        printf("Six voices, %s, first low E gate %.1f ms, full chord %.1f ms\n",
               mode == FAST ? "Fast" : "Precise", first*4./3, full*4./3);
        stop();

        /* A weak isolated second string must not open a full-level VCA.
         * A clear attack at the same frequency should bring it in. */
        start_gated(6, 3, 6, POSITIVE);
        inst.opt[RESOLUTION] = mode;
        PLAY(165, {110, .25});
        for (int b = 0; b < 240; ++b) {
            PLAY(1, {110, .25}, {196, .05});
            assert(gate(1) && near(hz(1), 110, 10));
            for (int j = 2; j <= 6; ++j)
                assert(!gate(j));
        }
        PLAY(210, {110, .25}, {196, .16});
        assert(gate(1) && gate(2) && near(hz(2), 196, 10));
        stop();
    }
}

static void check_sounding(const struct tone *notes, int count)
{
    int active = 0;
    for (int j = 1; j <= VOICES; ++j)
        active += gate(j) == INT32_MAX;
    assert(active == count);
    for (int i = 0; i < count; ++i) {
        int matches = 0;
        for (int j = 1; j <= VOICES; ++j)
            matches += gate(j) && near(hz(j), notes[i].hz, 35);
        assert(matches == 1);
    }
}

static void check_strums(void)
{
    /* The three quieter strings are below the normal extra-voice
     * threshold. Sweep the onset across the whole Fast hop. */
    const struct tone strings[] = {
        {110, .22}, {146.83, .17}, {196, .14},
        {261.63, .046}, {349.23, .05}, {466.16, .044},
    };
    const int onset[] = {0, 9, 17, 25, 34, 43};
    for (int off = 0; off < 12; ++off) {
        start_gated(6, 3, 6, POSITIVE);
        feed(off, NULL, 0);
        for (int i = 0; i < 5; ++i)
            feed(onset[i+1] - onset[i], strings, i+1);
        feed(100, strings, 6);
        check_sounding(strings, 6);
        feed(200, strings, 6);
        check_sounding(strings, 6);
        struct detector *s = inst.state;
        assert(!s->attack && !s->chord);
        stop();

        /* Overtones shared between strings of an A major triad must
         * not turn the 165 Hz E into a missing 82 Hz fundamental. */
        const struct tone triad[] = {{110, .105}, {138.59, .096}, {164.81, .087}};
        struct tone tones[12];
        start_gated(6, 3, 6, POSITIVE);
        feed(off, NULL, 0);
        for (int i = 0; i < 3; ++i) {
            for (int h = 1; h <= 4; ++h)
                tones[4*i+h-1] = (struct tone){
                    triad[i].hz*h, triad[i].level*(h == 1 ? 1 : .75/h)
                };
            feed(i == 2 ? 140 : 9, tones, 4*(i+1));
        }
        check_sounding(triad, 3);
        feed(180, tones, 12);
        check_sounding(triad, 3);
        stop();
    }

    /* A strum can begin over an already ringing note. Once the
     * window expires a quiet unrelated touch must not get a gate. */
    const struct tone over[] = {{110, .12}, {146.83, .21}, {196, .04}, {370, .04}};
    start_gated(6, 3, 6, POSITIVE);
    feed(155, over, 1);
    feed(9, over, 2);
    feed(200, over, 3);
    check_sounding(over, 3);
    for (int b = 0; b < 140; ++b) {
        feed(1, over, 4);
        check_sounding(over, 3);
    }
    stop();
}

static void check_strum_sustain(void)
{
    /* The low A shares harmonics with two later strings on the
     * downstroke. On the upstroke those two strings arrive first. */
    const struct tone down[] = {
        {110, .18}, {146.83, .155}, {220, .16}, {277.18, .12}, {329.63, .13},
    };
    const struct tone up[] = {
        {329.63, .18}, {277.18, .155}, {220, .16}, {146.83, .12}, {110, .13},
    };
    /* A high A major inversion can masquerade as a single low A. */
    const struct tone high[] = {
        {659.25, .12}, {554.37, .15}, {440, .21}, {329.63, .16},
    };
    const struct tone *strums[] = {down, up, high};
    for (int off = 0; off < 12; ++off) {
        for (int direction = 0; direction < 3; ++direction) {
            const struct tone *notes = strums[direction];
            int count = notes == high ? 4 : 5;
            start_gated(6, 3, 6, POSITIVE);
            feed(off, NULL, 0);
            for (int i = 1; i < count; ++i)
                feed(11, notes, i);
            feed(150, notes, count);
            for (int b = 0; b < 210; ++b) {
                feed(1, notes, count);
                check_sounding(notes, count);
            }
            stop();
        }

        /* Fade the highest string below 1/12 of the leading peak,
         * then mute it while the other two strings keep ringing. */
        struct tone notes[] = {{659.25, .05}, {554.37, .075}, {440, .22}};
        start_gated(6, 3, 6, POSITIVE);
        feed(off, NULL, 0);
        feed(11, notes, 1);
        feed(11, notes, 2);
        feed(150, notes, 3);
        for (int b = 0; b < 450; ++b) {
            if (b < 200)
                notes[0].level -= .00018;
            feed(1, notes, 3);
            check_sounding(notes, 3);
        }
        feed(140, notes+1, 2);
        check_sounding(notes+1, 2);
        feed(120, NULL, 0);
        check_sounding(NULL, 0);
        stop();
    }
}

static void check_quiet_chord(void)
{
    for (int mode = FAST; mode <= PRECISE; ++mode) {
        int hop = mode == FAST ? 12 : 24;
        for (int off = 0; off < hop; ++off) {
            struct tone notes[] = {
                {110, .22}, {146.83, .12}, {196, .12},
                {261.63, .12}, {349.23, .12}, {466.16, .12},
            };
            start_gated(6, 3, 6, POSITIVE);
            inst.opt[RESOLUTION] = mode;
            feed(off, NULL, 0);
            feed(192, notes, 6);
            check_sounding(notes, 6);
            int outputs[6] = {0};
            for (int j = 0; j < 6; ++j)
                for (int k = 1; k <= 6; ++k)
                    if (near(hz(k), notes[j].hz, 35))
                        outputs[j] = k;

            /* Four upper notes fade to 1/37 of the bass. Check every
             * block for gate dropouts and swaps between oscillators. */
            for (int b = 0; b < 804; ++b) {
                if (b < 180)
                    for (int j = 2; j < 6; ++j)
                        notes[j].level -= .114/180;
                feed(1, notes, 6);
                for (int j = 0; j < 6; ++j) {
                    assert(outputs[j] && gate(outputs[j]) == INT32_MAX);
                    assert(near(hz(outputs[j]), notes[j].hz, 35));
                }
            }

            /* Same FFT bin, same level, different phase advance. It
             * must not sustain the old note or start a new one. */
            notes[5].hz = 471.5;
            feed(10*hop, notes, 6);
            check_sounding(notes, 5);
            assert(!gate(outputs[5]));
            feed(10*hop, notes, 2);
            check_sounding(notes, 2);
            feed(10*hop, NULL, 0);
            check_sounding(NULL, 0);
            stop();
        }
    }
}

static void check_octave_decay(int rising)
{
    /* Model the 522 -> 261 Hz drop from the guitar trace and the
     * reverse case where a fading root leaves its second harmonic. */
    double from = rising ? 261 : 522, to = rising ? 522 : 261;
    for (int mode = FAST; mode <= PRECISE; ++mode) {
        int hop = mode == FAST ? 12 : 24;
        for (int off = 0; off < hop; ++off) {
            start_gated(6, 3, 6, POSITIVE);
            inst.opt[RESOLUTION] = mode;
            feed(off, NULL, 0);
            struct tone chord[] = {
                {110, .18}, {164.81, .16}, {from, .17}, {to, .022},
            };
            feed(220, chord, 4);
            check_sounding(chord, 3);
            int treble = 0;
            for (int j = 1; j <= 6; ++j)
                if (gate(j) && near(hz(j), from, 35))
                    treble = j;
            assert(treble);
            for (int b = 0; b < 400; ++b) {
                if (b < 96) {
                    chord[0].level -= .12/96;
                    chord[1].level -= .11/96;
                    chord[2].level -= .17/96;
                }
                feed(1, chord, 4);
                assert(near(hz(treble), from, 35));
                for (int j = 1; j <= 6; ++j)
                    assert(!gate(j) || !near(hz(j), to, 65));
            }
            /* A known overtone can sustain its original fundamental.
             * The lower octave cannot sustain a vanished upper note. */
            check_sounding(chord, rising ? 3 : 2);

            /* A local re-attack must escape the octave guard. */
            chord[2] = (struct tone){to, .14};
            feed(180, chord, 3);
            check_sounding(chord, 3);
            feed(10*hop, NULL, 0);
            check_sounding(NULL, 0);
            stop();
        }
    }
}

static void check_auto_detection(void)
{
    /* Saved explicit choices keep their original meanings. */
    assert(FUNDAMENTAL == 0 && DIRECT == 1 && PHASE == 2 && AUTO == 3);
    start(VOICES, 3);
    assert(inst.opt[DETECTION] == AUTO);
    struct detector *s = inst.state;
    for (int voices = VOICES; voices >= 1; --voices) {
        inst.opt[POLYPHONY] = voices - 1;
        feed(1, NULL, 0);
        assert(s->detection == (voices == 1 ? FUNDAMENTAL : PHASE));
    }
    for (int mode = FUNDAMENTAL; mode <= PHASE; ++mode) {
        inst.opt[DETECTION] = mode;
        for (int voices = 1; voices <= VOICES; ++voices) {
            inst.opt[POLYPHONY] = voices - 1;
            feed(1, NULL, 0);
            assert(s->detection == mode);
        }
    }
    stop();
}

static void check_detection(void)
{
    /* A high E voicing resembles partials 2, 3 and 5 of a missing
     * low E. The A chord also contains the fourth partial. */
    const struct tone high[] = {{329.63, .16}, {493.88, .14}, {830.61, .12}};
    const struct tone major[] = {
        {220, .19}, {329.63, .14}, {440, .16}, {554.37, .13},
    };
    for (int mode = FAST; mode <= PRECISE; ++mode) {
        int hop = mode == FAST ? 12 : 24;
        for (int off = 0; off < hop; ++off) {
            for (int count = 3; count <= 4; ++count) {
                const struct tone *notes = count == 3 ? high : major;
                start_gated(6, 3, 6, POSITIVE);
                inst.opt[RESOLUTION] = mode;
                inst.opt[DETECTION] = DIRECT;
                feed(off, NULL, 0);
                for (int j = 1; j < count; ++j)
                    feed(count == 3 ? 11 : 10, notes, j);
                feed(220, notes, count);
                check_sounding(notes, count);
                feed(200, notes, count);
                check_sounding(notes, count);
                stop();
            }
            /* A faint suboctave should not capture a prominent note
             * and its harmonic, even with five spare voices. */
            start_gated(6, 3, 6, POSITIVE);
            inst.opt[RESOLUTION] = mode;
            inst.opt[DETECTION] = DIRECT;
            feed(off, NULL, 0);
            PLAY(300, {522, .17}, {1044, .055}, {261, .01});
            check_sounding((struct tone[]){{522, .17}}, 1);
            stop();
        }
    }

    /* Switch the algorithm on a ringing chord without recreating jacks. */
    start_gated(6, 3, 6, POSITIVE);
    for (int change = 0; change < 3; ++change) {
        inst.opt[DETECTION] = change == 1 ? DIRECT : FUNDAMENTAL;
        feed(1, high, 3);
        check_sounding(NULL, 0);
        feed(260, high, 3);
        if (change == 1)
            check_sounding(high, 3);
        else
            check_sounding((struct tone[]){{164.81, .1}}, 1);
    }
    stop();
}

static void check_late_sustain(void)
{
    for (int detection = FUNDAMENTAL; detection <= DIRECT; ++detection) {
        for (int mode = FAST; mode <= PRECISE; ++mode) {
            struct tone notes[] = {{196, .22}, {293.66, .11}, {440, .10}, {830.61, .12}};
            start_gated(6, 3, 6, POSITIVE);
            inst.opt[DETECTION] = detection;
            inst.opt[RESOLUTION] = mode;
            feed(310, notes, 3);
            check_sounding(notes, 3);
            struct detector *s = inst.state;
            assert(!s->attack && !s->chord);
            feed(244, notes, 4);
            check_sounding(notes, 4);
            int treble = 0;
            for (int i = 1; i <= 6; ++i)
                if (gate(i) && near(hz(i), notes[3].hz, 35))
                    treble = i;
            assert(treble);
            for (int b = 0; b < 804; ++b) {
                if (b < 180)
                    notes[3].level -= .114/180;
                feed(1, notes, 4);
                assert(gate(treble) && near(hz(treble), notes[3].hz, 35));
            }
            check_sounding(notes, 4);
            feed(240, notes, 3);
            check_sounding(notes, 3);
            feed(240, NULL, 0);
            check_sounding(NULL, 0);
            stop();
        }
    }
}

static void check_gates(void)
{
    for (int n = 0; n <= VOICES; ++n) {
        start_gated(4, 2, n, POSITIVE);
        feed(2, NULL, 0);
        for (int j = 1; j <= n; ++j)
            assert(!gate(j));
        stop();
    }
    start_gated(4, 2, 4, POSITIVE);
    int lock = 0;
    for (int b = 1; b <= 200; ++b) {
        /* A guitar-like low E with a stronger octave and a brief high touch. */
        PLAY(1, {82.41, .15}, {164.82, .25}, {247.23, .14}, {329.64, .07},
             {440, b >= 120 && b < 130 ? .12 : 0});
        assert(!gate(2) && !gate(3) && !gate(4));
        if (!lock && gate(1))
            lock = b;
        if (lock)
            assert(gate(1) == INT32_MAX && near(hz(1), 82.41, 10));
    }
    assert(lock && lock <= 65);
    printf("4 voices, 55 Hz floor, low E gate within 10 cents at %.1f ms\n", lock*4./3);
    inst.opt[GATE_MODE] = MUTE;
    PLAY(1, {82.41, .15});
    assert(!gate(1) && gate(2) == -INT32_MAX);
    feed(200, NULL, 0);
    assert(gate(1) == -INT32_MAX && near(hz(1), 82.41, 40));
    stop();

    start_gated(4, 2, 6, POSITIVE);
    PLAY(240, {110, .15}, {146.83, .15}, {196, .15}, {246.94, .15});
    int survivor = 0;
    for (int i = 1; i <= 4; ++i) {
        assert(gate(i) == INT32_MAX);
        if (near(hz(i), 196, 10))
            survivor = i;
    }
    assert(survivor && !gate(5) && !gate(6));
    PLAY(200, {196, .15});
    for (int i = 1; i <= 4; ++i) {
        assert(gate(i) == (i == survivor ? INT32_MAX : 0));
        assert(hz(i) > 0);
    }
    inst.opt[GATES] = 0;
    PLAY(1, {196, .15});
    for (int i = 1; i <= 4; ++i)
        assert((hz(i) > 0) == (i == survivor));
    stop();
}

/* Four oscillators sharing a follower in mute mode, as in the guitar patch.
 * Count only sounding voices. A closed gate intentionally retains its CV. */
static void check_single(double expected)
{
    int active = 0;
    for (int i = 1; i <= 4; ++i) {
        if (gate(i) == 0) {
            ++active;
            assert(near(hz(i), expected, 35));
        }
    }
    assert(active == 1);
}

static void check_overtones(void)
{
    start_gated(4, 3, 4, MUTE);
    /* Third, seventh and tenth partials with no audible fundamental. */
    PLAY(180, {247, .24}, {578, .18}, {827, .13});
    check_single(82.4);
    stop();

    start_gated(4, 3, 4, MUTE);
    PLAY(170, {82.4, .15}, {164.8, .12}, {247.2, .12});
    for (int b = 0; b < 150; ++b) {
        PLAY(1, {164.8, .12}, {247.2, .12});
        check_single(82.4);
    }
    PLAY(120, {164.8, .1});
    check_single(82.4);
    /* A fresh attack on the octave should break the old association. */
    PLAY(180, {164.8, .32});
    check_single(164.8);
    stop();

    start_gated(4, 3, 4, MUTE);
    /* Two independent notes a fifth apart don't establish a lower root. */
    PLAY(200, {220, .2}, {330, .2});
    int low = 0, high = 0;
    for (int i = 1; i <= 4; ++i) {
        if (gate(i) == 0) {
            low += near(hz(i), 220, 10);
            high += near(hz(i), 330, 10);
        }
    }
    assert(low == 1 && high == 1);
    stop();
}

static void check_high_voices(void)
{
    /* Recreate the pitch clusters from the guitar CV trace. Sweep all
     * twelve possible alignments of the attack with the analysis hop. */
    for (int offset = 0; offset < 12; ++offset) {
        start_gated(4, 3, 4, MUTE);
        PLAY(130 + offset, {329, .21});
        for (int b = 0; b < 270; ++b) {
            PLAY(1, {329, .21}, {825, b < 210 ? .15 : 0}, {1240, b < 210 ? .12 : 0});
            check_single(329);
        }
        stop();

        start_gated(4, 3, 4, MUTE);
        PLAY(140 + offset, {110, .2}, {146.83, .2});
        for (int b = 0; b < 180; ++b) {
            if (b < 28)
                PLAY(1, {1240, .14});
            else if (b < 52)
                PLAY(1, {868, .2});
            else
                PLAY(1, {82.4, .2}, {123.5, .2});
            for (int i = 1; i <= 4; ++i)
                assert(gate(i) || hz(i) < 200);
        }
        stop();
    }

    /* A swelling octave and a lingering fifteenth partial should each
     * keep their original voice. A strong octave re-attack must escape. */
    start_gated(4, 3, 4, MUTE);
    PLAY(140, {328.5, .23}, {657, .10});
    for (int b = 0; b < 150; ++b) {
        PLAY(1, {657, .18});
        check_single(328.5);
    }
    PLAY(160, {657, .52});
    check_single(657);
    stop();

    start_gated(4, 3, 4, MUTE);
    PLAY(140, {82.4, .22}, {1239.5, .12});
    PLAY(150, {1239.5, .12});
    check_single(82.4);
    stop();

    /* A weak, bare high peak should stay muted. A strong sustained
     * high note can still sound even without its own upper partials. */
    start_gated(4, 3, 4, MUTE);
    PLAY(160, {329, .24}, {868, .06});
    check_single(329);
    PLAY(160, {868, .24});
    check_single(868);
    stop();

    /* Both members of a high fifth with their own octaves should pass. */
    start_gated(4, 3, 4, MUTE);
    PLAY(150, {825, .16}, {1240, .14}, {1650, .05}, {2480, .05});
    int a = 0, b = 0;
    for (int i = 1; i <= 4; ++i) {
        if (!gate(i)) {
            a += near(hz(i), 825, 10);
            b += near(hz(i), 1240, 10);
        }
    }
    assert(a == 1 && b == 1);
    stop();
}

/* With the follower removed, even a brief high gate can fully open a VCA.
 * Check every audio block, including the frames between pitch decisions. */
static void check_direct_gate(void)
{
    for (int off = 0; off < 12; ++off) {
        start_gated(4, 3, 4, POSITIVE);
        PLAY(150 + off, {123.2, .18});
        for (int b = 0; b < 150; ++b) {
            if (b < 35)
                PLAY(1, {246.4, .13});
            else
                PLAY(1, {123.2, .18});
            assert(gate(1) == INT32_MAX && near(hz(1), 123.2, 60));
            assert(!gate(2) && !gate(3) && !gate(4));
        }
        /* A sustained change in either direction uses the same VCA. */
        for (int b = 0; b < 300; ++b) {
            double f = b < 150 ? 246.4 : 123.2;
            PLAY(1, {f, .22});
            assert(gate(1) == INT32_MAX && !gate(2) && !gate(3) && !gate(4));
            if (b%150 >= 110)
                assert(near(hz(1), f, 10));
        }
        feed(120, NULL, 0);
        assert(!gate(1) && near(hz(1), 123.2, 60));
        stop();

        start_gated(4, 3, 4, POSITIVE);
        PLAY(150 + off, {123, .22});
        for (int b = 0; b < 150; ++b) {
            PLAY(1, {123, .22}, {213, b < 33 ? .11 : 0});
            assert(gate(1) == INT32_MAX && !gate(2) && !gate(3) && !gate(4));
        }
        PLAY(150, {123, .22}, {196, .18});
        assert(gate(1) == INT32_MAX && near(hz(1), 123, 10));
        assert(gate(2) == INT32_MAX && near(hz(2), 196, 10));
        assert(!gate(3) && !gate(4));
        stop();

        start_gated(4, 3, 4, POSITIVE);
        PLAY(150 + off, {123, .22}, {246, .12});
        for (int b = 0; b < 150; ++b) {
            PLAY(1, {246, .21});
            assert(gate(1) == INT32_MAX && near(hz(1), 123, 60));
            assert(!gate(2) && !gate(3) && !gate(4));
        }
        stop();
    }

    /* Two close low peaks can merge. Keep the first gate through a
     * momentary failure to resolve either peak. */
    start_gated(4, 3, 4, POSITIVE);
    PLAY(161, {123.2, .18});
    for (int b = 0; b < 235; ++b) {
        PLAY(1, {123.2, .18}, {146.8, .18});
        assert(gate(1) == INT32_MAX && near(hz(1), 123.2, 60));
    }
    stop();
}

/* Uneven decay, slight string inharmonicity, pick noise, and six different
 * fundamental strengths. Vary pluck phase and alignment to the FFT hop. */
static void check_plucks(const double notes[8], uint32_t seed, double phase, double offset, int shared_phase)
{
    static const double levels[] = {.24, .14, .05, .02, .008, .003};
    start_gated(4, 3, 4, MUTE);
    /* This sweep requires missing-root inference above Phase's 120 Hz limit. */
    inst.opt[DETECTION] = FUNDAMENTAL;
    int32_t *input = zmod_jack_at(&inst, 0)->buf;
    for (int run = 0; run < 48; ++run) {
        double f = notes[run%8];
        for (int b = 0; b < 710; ++b) {
            for (int j = 0; j < ZOIA_BLOCK; ++j) {
                double t = (b*ZOIA_BLOCK+j)/48000.0;
                seed = 1664525u*seed + 1013904223u;
                double noise = (int32_t)seed * 0x1p-31;
                double x = .0004*noise;
                if (t < .735) {
                    double a = 6.283185307179586*f*(t + .00036*(1-exp(-35*t)));
                    for (int k = 1; k <= 10; ++k) {
                        double level = k == 1 ? levels[run/8]*(.56 + .44*cos(17*t)) :
                                       k == 3 ? .1 : .23/k;
                        double angle = a*k*sqrt(1 + .000035*k*k) + run*phase*(shared_phase ? 1 : k) + offset*k;
                        x += level*exp(-t*(3 + .3*k))*sin(angle);
                    }
                    x += .05*noise*exp(-150*t);
                }
                input[j] = (int32_t)(x*0x1p31);
            }
            inst.desc->process(&inst);
            int active = 0;
            for (int i = 1; i <= 4; ++i) {
                if (gate(i) == 0) {
                    ++active;
                    assert(near(hz(i), f, 60));
                }
            }
            assert(active <= 1);
            if (b > 90 && b < 540)
                assert(active == 1);
            if (b == 709)
                assert(!active);
        }
    }
    stop();
}

/* Hold magnitudes and fitted peak frequencies constant. A detuned
 * phase advance or an established voice must veto the missing root. */
static void check_phase(void)
{
    struct detector d = {.voices = 6, .lowest = 3, .log_n = 9, .count = 3};
    d.peaks[0] = (struct peak){.hz = 220*256, .level = 1000, .independent = 1};
    d.peaks[1] = (struct peak){.hz = 330*256, .level = 800};
    d.peaks[2] = (struct peak){.hz = 770*256, .level = 200};
    d.peaks[0].phase_hz = 220*256;
    d.peaks[1].phase_hz = 334*256;
    phase_family(&d);
    assert(d.count == 3);
    d.peaks[1].phase_hz = 330*256;
    d.peaks[1].ringing = 1;
    phase_family(&d);
    assert(d.count == 3);
    d.peaks[1].ringing = 0;
    phase_family(&d);
    assert(d.count == 4 && d.peaks[3].hz == 110*256);

    for (int mode = FAST; mode <= PRECISE; ++mode) {
        for (int i = 0; i < 2; ++i) {
            double f = i ? 110 : 82.41;
            start_gated(6, 3, 6, POSITIVE);
            inst.opt[DETECTION] = PHASE;
            inst.opt[RESOLUTION] = mode;
            PLAY(300, {f,.008}, {2*f,.092}, {3*f,.075}, {4*f,.037},
                      {5*f,.027}, {6*f,.019}, {7*f,.021});
            check_sounding((struct tone[]){{f,.008}}, 1);
            feed(220, NULL, 0);
            check_sounding(NULL, 0);
            stop();
        }
        /* The same partials without the bass or seventh are also an
         * intentional upper voicing. Do not invent the low E. */
        start_gated(6, 3, 6, POSITIVE);
        inst.opt[DETECTION] = PHASE;
        inst.opt[RESOLUTION] = mode;
        const struct tone chord[] = {{164.81,.15}, {246.94,.13}, {329.63,.14}};
        feed(320, chord, 3);
        check_sounding(chord, 3);
        inst.opt[DETECTION] = DIRECT;
        feed(1, chord, 3);
        check_sounding(NULL, 0);
        stop();
    }
}

#ifdef PITCHCV_BENCH
/* Reproduce the open-string comparison with -DPITCHCV_BENCH. Sweep the
 * attack across all twelve Fast hop offsets and vary pickup and pluck
 * positions, partial strength, phase, pick noise and decay. */
static void bench_strings(int detection)
{
    const double strength[] = {.14,.05,.018,.006,.02,.01,.009,.014};
    int frames = 0, hits = 0, multiple = 0;
    for (int run = 0; run < 2*8*12; ++run) {
        int off = run%12, shape = (run/12)%8;
        double f = run < 96 ? 82.41 : 110;
        uint32_t seed = 555 + off;
        start_gated(6, 3, 6, POSITIVE);
        inst.opt[DETECTION] = detection;
        int32_t *input = zmod_jack_at(&inst, 0)->buf;
        for (int b = 0; b < 600 + off; ++b) {
            for (int i = 0; i < ZOIA_BLOCK; ++i) {
                double t = ((b-off)*ZOIA_BLOCK+i)/48000.;
                double x = 0;
                if (t >= 0) {
                    double a = 6.283185307179586*f*(t+.00036*(1-exp(-35*t)));
                    seed = 1664525u*seed + 1013904223u;
                    x = .045*(int32_t)seed*0x1p-31*exp(-175*t);
                    for (int k = 1; k <= 12; ++k) {
                        double level = strength[shape]*(.57+.43*cos(17*t));
                        if (k > 1) {
                            double pluck = .085+.038*(off%7), pickup = .085+.047*(off%5);
                            level = (k == 3 ? .10 : .23/k) * sin(3.14159265*pluck*k)
                                  * sin(3.14159265*pickup*k);
                            if (shape >= 4 && k > 9-(shape-4)*2)
                                level *= .035;
                        }
                        double angle = a*k*sqrt(1+.000035*k*k) + off*.4*(off%2 ? k : 1) + .13*k;
                        x += level*exp(-t*(2+.22*k))*sin(angle);
                    }
                }
                assert(fabs(x) < 1);
                input[i] = (int32_t)(x*0x1p31);
            }
            inst.desc->process(&inst);
            if ((b+1)%12 || b-off < 90)
                continue;
            int active = 0, hit = 0;
            for (int k = 1; k <= VOICES; ++k) {
                if (gate(k)) {
                    ++active;
                    hit |= near(hz(k), f, 50);
                }
            }
            ++frames;
            hits += hit;
            multiple += active > 1;
        }
        stop();
    }
    printf("%s: %d frames, %.2f%% root present, %.2f%% multiple gates\n",
           detection == DIRECT ? "Direct" : "Phase", frames, 100.*hits/frames, 100.*multiple/frames);
}
#endif

int main(void)
{
    struct zreg registry = {0};
    assert(zbase_init(&registry) == ZOIB_OK);
    assert(zmod_register(&zmod_rec_poly_pitch, NULL) == ZOIB_OK);
    assert(zf_abs(pitch_cv(440*256) - 858993459) < 20000);
    check_gates();
    check_overtones();
    check_high_voices();
    check_direct_gate();
    check_strums();
    check_strum_sustain();
    check_quiet_chord();
    check_octave_decay(0);
    check_octave_decay(1);
    check_auto_detection();
    check_detection();
    check_phase();
#ifdef PITCHCV_BENCH
    bench_strings(DIRECT);
    bench_strings(PHASE);
#endif
    check_late_sustain();
    check_plucks((double[]){82.4, 110, 146.83, 196, 246.94, 329.63, 392, 493.88}, 356, .43, 0, 0);
    check_plucks((double[]){87.31, 103.83, 130.81, 155.56, 220, 277.18, 349.23, 440}, 8533, .29, 1.2, 1);
    check_mono(30.87, 0);
    check_mono(41.20, 1);
    check_mono(55, 2);
    check_mono(82.41, 3);
    check_mono(110, 4);
    check_mono(1318.51, 5);

    /* Low B with a much louder octave must not stick on the octave. */
    start(1, 0);
    for (int i = 0; i < 400; ++i) {
        PLAY(1, {30.87, .1}, {61.74, .25}, {92.61, .2});
        if (i >= 220)
            assert(near(hz(1), 30.87, 10));
    }
    stop();

    /* A prominent second and third harmonic should resolve to one bass note. */
    start(3, 1);
    PLAY(300, {41.2, .12}, {82.4, .25}, {123.6, .17});
    int active = 0;
    for (int i = 1; i <= 3; ++i) {
        if (hz(i)) {
            assert(near(hz(i), 41.2, 10));
            ++active;
        }
    }
    assert(active == 1);
    stop();

    /* Reject a 13 ms upper-string touch, then follow an intentional change. */
    for (int n = 1; n <= 2; ++n) {
        start(n, 3);
        PLAY(180, {82.41, .2});
        for (int i = 0; i < 110; ++i) {
            PLAY(1, {82.41, .2}, {440, i < 10 ? .1 : 0});
            assert(near(hz(1), 82.41, 10));
            if (n == 2)
                assert(!hz(2));
        }
        PLAY(180, {329.63, .2});
        assert(near(hz(1), 329.63, 10) || (n == 2 && near(hz(2), 329.63, 10)));
        stop();
    }

    start(2, 3);
    PLAY(200, {82.41, .25}, {220, .1});
    int low = hz(1) < hz(2) ? 1 : 2;
    for (int i = 0; i < 200; ++i) {
        PLAY(1, {82.41, .1}, {220, .25});
        assert(near(hz(low), 82.41, 10) && near(hz(3-low), 220, 10));
    }
    /* A live edit can leave the old jack in place until Done. */
    inst.opt[POLYPHONY] = 0;
    inst.opt[LOWEST] = 5;
    PLAY(180, {82.41, .2});
    assert(!hz(1));
    inst.opt[LOWEST] = 3;
    PLAY(180, {82.41, .2});
    assert(near(hz(1), 82.41, 5));
    stop();

    check_chord((struct tone[]){{110, .2}, {138.59, .18}, {164.81, .2}}, 3);
    const struct tone six[] = {
        {82.41, .1}, {116.54, .1}, {146.83, .1}, {196, .1}, {261.63, .1}, {311.13, .1},
    };
    for (int n = 4; n <= 6; ++n)
        check_chord(six, n);
    check_resolution(six);
    /* Exercise all 144 configurations, including live changes mid-frame.
     * Check the hop used by phase refinement on full-scale input. */
    start(6, 3);
    uint32_t noise = 1;
    for (int voices = 1; voices <= VOICES; ++voices) {
        for (int config = 0; config < 24; ++config) {
            int lowest = config/4, resolution = (config/2)%2;
            inst.opt[DETECTION] = config%2;
            inst.opt[POLYPHONY] = voices-1;
            inst.opt[LOWEST] = lowest;
            inst.opt[RESOLUTION] = resolution;
            struct detector *s = inst.state;
            for (int b = 0; b < 171; ++b) {
                for (int k = 0; k < ZOIA_BLOCK; ++k) {
                    noise = 1664525u*noise + 1013904223u;
                    zmod_jack_at(&inst, 0)->buf[k] = b < 30 ? INT32_MIN :
                        b < 60 ? INT32_MAX : (int32_t)noise;
                }
                inst.desc->process(&inst);
                if (resolution == PRECISE)
                    assert(s->n == 1024 && s->hop == 24);
                else if (voices > 1)
                    assert(s->n == 512 && s->hop == 12);
                assert(s->blocks == (b+1) % s->hop);
            }
        }
    }
    stop();
    assert(!registry.live);
    puts("Poly Pitch checks passed");
    return 0;
}
