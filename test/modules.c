/* Native DSP tests for Repitch, Transport, Sync LFO and Slope Filter. I/Q has its
 * own runner for the fork's FIDs and full-scale and quiet impulses. */
#include <inttypes.h>
#include <string.h>
#include "test.h"
#include "module.h"

/* Jack indices from the module sources. */
enum { REPITCH_IN, REPITCH_SHIFT, REPITCH_OUT };
enum { TRANSPORT_TEMPO, TRANSPORT_RUN, TRANSPORT_RESET,
       TRANSPORT_RUNNING, TRANSPORT_START, TRANSPORT_STOP, TRANSPORT_RESET_OUT };
enum { SYNC_LFO_OUT, SYNC_LFO_PHASE, SYNC_LFO_SWING };
enum { SLOPE_IN, SLOPE_CUTOFF, SLOPE_LEGACY_OUT, SLOPE_RESONANCE, SLOPE_OUT };

static zinst_t *pitch, *transport, *lfo, *gate, *filter;

static void setup(void *udata)
{
    (void)udata;
    pitch = transport = lfo = gate = filter = NULL;
}

static void teardown(void *udata)
{
    (void)udata;
    zhost_destroy(pitch);
    zhost_destroy(transport);
    zhost_destroy(lfo);
    zhost_destroy(gate);
    zhost_destroy(filter);
}

/* Repitch: one second of input, measured over its last half. */

enum { AMPLITUDE = 1 << 30 };
static int32_t in[SECOND], out[SECOND];

static enum greatest_test_res shift(int32_t cv)
{
    ASSERT_RC(ZOIB_OK, zhost_create(REPITCH, NULL, 0, &pitch));
    ASSERT_RC(ZOIB_OK, zhost_write_cv(pitch, REPITCH_SHIFT, cv));
    CHECK_CALL(process(pitch, SECOND, AUDIO({ REPITCH_IN, in }), AUDIO({ REPITCH_OUT, out })));
    PASS();
}

/* Rising zero crossings in the last half second. */
static unsigned crossings(const int32_t *x)
{
    unsigned k = 0;
    for (int n = SECOND / 2; n < SECOND; ++n) k += x[n - 1] < 0 && x[n] >= 0;
    return k;
}

/* Within the input level, plus the overshoot of the interpolation filter. */
static enum greatest_test_res bounded(void)
{
    for (int n = 0; n < SECOND; ++n) ASSERT_IN_RANGE(0, out[n], AMPLITUDE + AMPLITUDE / 64);
    PASS();
}

TEST repitch_keeps_silence(void)
{
    memset(in, 0, sizeof in);
    CHECK_CALL(shift(0));
    for (int n = 0; n < SECOND; ++n) ASSERT_EQ_FMT(0, out[n], "%" PRId32);
    PASS();
}

/* The center of the shift control is unity. */
TEST repitch_at_center_keeps_the_pitch(void)
{
    sine(in, SECOND, 441, AMPLITUDE);
    CHECK_CALL(shift(0));
    CHECK_CALL(bounded());
    ASSERT_IN_RANGE(crossings(in), crossings(out), 1);
    PASS();
}

/* 0.1 above the center is one octave up. */
TEST repitch_octave_up_doubles_the_frequency(void)
{
    sine(in, SECOND, 441, AMPLITUDE);
    CHECK_CALL(shift(0x0ccccccd));
    CHECK_CALL(bounded());
    ASSERT_IN_RANGE(2 * crossings(in), crossings(out), 4);
    PASS();
}

/* Transport and Sync LFO: blocks run in the order of the pedal, the
 * shared time first. Sync LFO reads the position that Transport publishes. */

static enum greatest_test_res run(unsigned blocks, int32_t *cv)
{
    for (unsigned b = 0; b < blocks; ++b) {
        ASSERT_RC(ZOIB_OK, zhost_time_begin_block());
        if (transport) ASSERT_RC(ZOIB_OK, zhost_process(transport));
        ASSERT_RC(ZOIB_OK, zhost_process(lfo));
        ASSERT_RC(ZOIB_OK, zhost_read_cv(lfo, SYNC_LFO_OUT, &cv[b]));
        ASSERT(cv[b] >= 0);
    }
    PASS();
}

static enum greatest_test_res create_timeline(void)
{
    ASSERT_RC(ZOIB_OK, zhost_create(TRANSPORT, NULL, 0, &transport));
    ASSERT_RC(ZOIB_OK, zhost_create(SYNC_LFO, NULL, 0, &lfo));
    PASS();
}

TEST sync_lfo_without_transport_is_zero(void)
{
    int32_t cv[100];
    ASSERT_RC(ZOIB_OK, zhost_create(SYNC_LFO, NULL, 0, &lfo));
    CHECK_CALL(run(100, cv));
    for (unsigned b = 0; b < 100; ++b) ASSERT_EQ_FMT(0, cv[b], "%" PRId32);
    PASS();
}

/* Default 66 BPM: a quarter note lasts 750 * 60 / 66 = 681.8 blocks. The
 * default saw rises through each quarter and falls once at its end. */
TEST saw_wraps_once_per_quarter_at_the_tempo(void)
{
    static int32_t cv[3 * BLOCKS_PER_SECOND];
    unsigned wraps[4], nwrap = 0;
    CHECK_CALL(create_timeline());
    CHECK_CALL(run(3 * BLOCKS_PER_SECOND, cv));
    for (unsigned b = 1; b < 3 * BLOCKS_PER_SECOND; ++b) {
        if (cv[b] >= cv[b - 1]) continue;
        ASSERT(nwrap < 4);
        wraps[nwrap++] = b;
    }
    ASSERT_EQ(3u, nwrap);
    ASSERT_IN_RANGE(682, wraps[1] - wraps[0], 1);
    ASSERT_IN_RANGE(682, wraps[2] - wraps[1], 1);
    PASS();
}

TEST stopped_transport_holds_the_wave(void)
{
    int32_t cv[100];
    CHECK_CALL(create_timeline());
    CHECK_CALL(run(100, cv));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, TRANSPORT_RUN, 0));
    CHECK_CALL(run(100, cv));
    for (unsigned b = 2; b < 100; ++b) ASSERT_EQ_FMT(cv[1], cv[b], "%" PRId32);
    ASSERT(cv[1] > 0);
    PASS();
}

TEST reset_returns_the_wave_to_zero(void)
{
    int32_t cv[300];
    CHECK_CALL(create_timeline());
    CHECK_CALL(run(300, cv));
    ASSERT(cv[299] > 0x10000000);
    ASSERT_RC(ZOIB_OK, zhost_write_cv(transport, TRANSPORT_RESET, 0x7fffffff));
    CHECK_CALL(run(3, cv));
    ASSERT_LT(cv[2], cv[0]);
    ASSERT_LT(cv[2], 0x01000000);
    PASS();
}

/* Slope Filter: the default cutoff is 1 kHz. Measure the last 50 ms
 * of each tone (whole cycles) after the filter has settled. */
static enum greatest_test_res gain_at(int jack, int hz, double *db)
{
    enum { SAMPLES = SECOND / 10 };
    sine(in, SAMPLES, hz, AMPLITUDE / 4);
    CHECK_CALL(process(filter, SAMPLES, AUDIO({ SLOPE_IN, in }), AUDIO({ jack, out })));
    double input = 0, output = 0;
    for (int n = SAMPLES / 2; n < SAMPLES; ++n) {
        input += (double)in[n] * in[n];
        output += (double)out[n] * out[n];
    }
    ASSERT(output > 0);
    *db = 10 * log10(output / input);
    PASS();
}

TEST slope_butterworth_response(int high_pass, int slope)
{
    int options[] = { high_pass, slope, 1 };
    ASSERT_RC(ZOIB_OK, zhost_create(SLOPE, options, 3, &filter));
    double pass, cutoff, stop;
    CHECK_CALL(gain_at(SLOPE_OUT, high_pass ? 2000 : 500, &pass));
    CHECK_CALL(gain_at(SLOPE_OUT, 1000, &cutoff));
    CHECK_CALL(gain_at(SLOPE_OUT, high_pass ? 500 : 2000, &stop));
    ASSERT_IN_RANGE(0., pass, 0.3);
    ASSERT_IN_RANGE(-3.01, cutoff, 0.1);
    /* One octave into the stop band, allowing for frequency warping. */
    ASSERT_IN_RANGE(-(12 << slope), stop, 0.5);
    PASS();
}

TEST slope_legacy_output_matches_zero_resonance(void)
{
    int legacy[] = { 0, 1, 0 };
    double old_gain, new_gain, boosted;
    ASSERT_RC(ZOIB_OK, zhost_create(SLOPE, legacy, 3, &filter));
    CHECK_CALL(gain_at(SLOPE_LEGACY_OUT, 1000, &old_gain));
    zhost_destroy(gate);
    zhost_destroy(filter);
    filter = NULL;
    ASSERT_RC(ZOIB_OK, zhost_create(SLOPE, NULL, 0, &filter));
    CHECK_CALL(gain_at(SLOPE_OUT, 1000, &new_gain));
    ASSERT_IN_RANGE(old_gain, new_gain, 0.01);
    ASSERT_RC(ZOIB_OK, zhost_write_knob(filter, SLOPE_RESONANCE, 65535));
    CHECK_CALL(gain_at(SLOPE_OUT, 1000, &boosted));
    ASSERT_IN_RANGE(12., boosted - new_gain, 0.2);
    PASS();
}

SUITE(repitch)
{
    SET_SETUP(setup, NULL);
    SET_TEARDOWN(teardown, NULL);
    RUN_TEST(repitch_keeps_silence);
    RUN_TEST(repitch_at_center_keeps_the_pitch);
    RUN_TEST(repitch_octave_up_doubles_the_frequency);
}

/* A fresh timeline: Sync LFO with the given options and one knob. */
static enum greatest_test_res lfo_run(const int *opts, size_t n, int jack, uint16_t knob,
                                      unsigned blocks, int32_t *cv)
{
    zhost_destroy(transport);
    zhost_destroy(lfo);
    transport = lfo = NULL;
    ASSERT_RC(ZOIB_OK, zhost_create(TRANSPORT, NULL, 0, &transport));
    ASSERT_RC(ZOIB_OK, zhost_create(SYNC_LFO, opts, n, &lfo));
    if (jack != SYNC_LFO_OUT) ASSERT_RC(ZOIB_OK, zhost_write_knob(lfo, jack, knob));
    CHECK_CALL(run(blocks, cv));
    PASS();
}

/* The phase knob at its center is no shift: the trigger fires as without
 * the option. At 0xa000 the offset is 2 (0.625 - 0.5) = a quarter cycle,
 * 0x20000000 on the saw. The trigger moves with the wrap of the shifted saw. */
TEST phase_offset_shifts_the_saw_and_the_trigger(void)
{
    static int32_t saw[1000], shifted[1000], centered[1000], trigger[1000];
    const int plain[] = {0, 0, 0, 0, 0, 0, 0};
    const int offset[] = {0, 0, 0, 0, 0, 1, 0};
    const int pulse[] = {0, 0, 0, 3, 0, 1, 0};
    CHECK_CALL(lfo_run(plain, 7, SYNC_LFO_OUT, 0, 1000, saw));
    CHECK_CALL(lfo_run(offset, 7, SYNC_LFO_PHASE, 0xa000, 1000, shifted));
    CHECK_CALL(lfo_run(pulse, 7, SYNC_LFO_OUT, 0, 1000, centered));
    CHECK_CALL(lfo_run(pulse, 7, SYNC_LFO_PHASE, 0xa000, 1000, trigger));
    unsigned centered_fires = 0, fires = 0;
    for (unsigned b = 1; b < 1000; ++b) {
        ASSERT_EQ_FMT(saw[b] < saw[b - 1] ? INT32_MAX : 0, centered[b], "%" PRId32);
        ASSERT_EQ_FMT((int32_t)(((uint32_t)saw[b] + 0x20000000u) & INT32_MAX), shifted[b], "%" PRId32);
        ASSERT_EQ_FMT(shifted[b] < shifted[b - 1] ? INT32_MAX : 0, trigger[b], "%" PRId32);
        centered_fires += centered[b] != 0;
        fires += trigger[b] != 0;
    }
    ASSERT_EQ(0, trigger[0]);
    ASSERT_EQ(1u, centered_fires);
    ASSERT_EQ(1u, fires);
    PASS();
}

/* Swing at the center is the identity. At 0xc000 the knee
 * is (0x3fff, 0xc000). */
TEST swing_follows_the_stock_curve(void)
{
    static int32_t saw[600], center[600], high[600];
    const int plain[] = {0, 0, 0, 0, 0, 0, 0};
    const int swing[] = {0, 0, 0, 0, 0, 0, 1};
    CHECK_CALL(lfo_run(plain, 7, SYNC_LFO_OUT, 0, 600, saw));
    CHECK_CALL(lfo_run(swing, 7, SYNC_LFO_OUT, 0, 600, center));
    CHECK_CALL(lfo_run(swing, 7, SYNC_LFO_SWING, 0xc000, 600, high));
    for (unsigned b = 0; b < 600; ++b) {
        uint32_t x = (uint32_t)saw[b] >> 15;
        uint32_t w = x < 0x3fff ? x * 0xc000 / 0x3fff : 0xc000 + (x - 0x3fff) * 0x3fff / 0xc000;
        ASSERT_EQ(saw[b], center[b]);
        ASSERT_EQ_FMT((int32_t)(w << 15), high[b], "%" PRId32);
    }
    PASS();
}

/* An offset change that wraps the shifted phase does not fire. The knob
 * goes from 0 (no shift) to 0xf000 (7/8 cycle) at about 0.15 cycle. */
TEST phase_offset_change_does_not_fire(void)
{
    int32_t cv[100];
    const int pulse[] = {0, 0, 0, 3, 0, 1, 0};
    CHECK_CALL(lfo_run(pulse, 7, SYNC_LFO_PHASE, 0, 100, cv));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(lfo, SYNC_LFO_PHASE, 0xf000));
    CHECK_CALL(run(100, cv));
    for (unsigned b = 0; b < 100; ++b) ASSERT_EQ_FMT(0, cv[b], "%" PRId32);
    PASS();
}

TEST centered_inputs_preserve_all_waveforms(void)
{
    static int32_t plain[800], both[800];
    for (int wave = 0; wave < 5; ++wave) {
        const int opts[] = {0, 0, 0, wave, 0, 1, 1};
        CHECK_CALL(lfo_run(opts, 5, SYNC_LFO_OUT, 0, 800, plain));
        CHECK_CALL(lfo_run(opts, 7, SYNC_LFO_OUT, 0, 800, both));
        ASSERT_MEM_EQ(plain, both, sizeof plain);
        /* First valid position after the publication delay. */
        if (wave == 1) ASSERT_EQ(0, plain[1]);
        if (wave == 4) ASSERT_IN_RANGE(0x40000000, plain[1], 1 << 16);
    }
    PASS();
}

TEST phase_cv_shifts_trigger_independently_of_swing(void)
{
    const int pulse[] = {0, 0, 0, 3, 0, 1, 1};
    int32_t expected[800], actual[800];
    CHECK_CALL(lfo_run(pulse, 7, SYNC_LFO_PHASE, 0xa000, 800, expected));
    CHECK_CALL(lfo_run(pulse, 7, SYNC_LFO_SWING, 0xc000, 0, actual));
    ASSERT_RC(ZOIB_OK, zhost_write_cv(lfo, SYNC_LFO_PHASE, 0x10000000));
    CHECK_CALL(run(800, actual));
    ASSERT_MEM_EQ(expected, actual, sizeof expected);
    PASS();
}

TEST swing_cv_with_phase_disabled(void)
{
    const int opts[] = {0, 0, 0, 0, 0, 0, 1};
    int32_t cv[4];
    CHECK_CALL(lfo_run(opts, 7, SYNC_LFO_OUT, 0, 4, cv));
    ASSERT_RC(ZOIB_OK, zhost_write_cv(lfo, SYNC_LFO_SWING, INT32_MAX));
    CHECK_CALL(run(4, cv));
    ASSERT_EQ(0x7fff8000, cv[3]);
    ASSERT_RC(ZOIB_OK, zhost_write_cv(lfo, SYNC_LFO_SWING, INT32_MIN));
    CHECK_CALL(run(4, cv));
    ASSERT_EQ(0, cv[3]);
    PASS();
}

SUITE(sync_lfo)
{
    SET_SETUP(setup, NULL);
    SET_TEARDOWN(teardown, NULL);
    RUN_TEST(sync_lfo_without_transport_is_zero);
    RUN_TEST(saw_wraps_once_per_quarter_at_the_tempo);
    RUN_TEST(stopped_transport_holds_the_wave);
    RUN_TEST(reset_returns_the_wave_to_zero);
    RUN_TEST(phase_offset_shifts_the_saw_and_the_trigger);
    RUN_TEST(swing_follows_the_stock_curve);
    RUN_TEST(phase_offset_change_does_not_fire);
    RUN_TEST(centered_inputs_preserve_all_waveforms);
    RUN_TEST(phase_cv_shifts_trigger_independently_of_swing);
    RUN_TEST(swing_cv_with_phase_disabled);
}

SUITE(slope_filter)
{
    SET_SETUP(setup, NULL);
    SET_TEARDOWN(teardown, NULL);
    static const char *const names[] = { "low12", "low24", "low48", "high12", "high24", "high48" };
    for (int mode = 0; mode < 2; ++mode) {
        for (int slope = 0; slope < 3; ++slope) {
            greatest_set_test_suffix(names[3 * mode + slope]);
            RUN_TESTp(slope_butterworth_response, mode, slope);
        }
    }
    RUN_TEST(slope_legacy_output_matches_zero_resonance);
}

/* Sync Gate. Run the readers on opposite sides of the Transport callback.
 * Check all three outputs on every block, including pulse width. */
enum TestNote { Quarter, Bar, Whole, Half, Eighth, Sixteenth, ThirtySecond, Immediate };
enum { HIGH = 0x40000000, ON = 1, BEGIN_GATE = 3, END_GATE = 4 };

static enum greatest_test_res blocks(unsigned n, int32_t request, unsigned expected, int pulse)
{
    ASSERT_RC(ZOIB_OK, zhost_write_cv(gate, 0, request));
    while (n--) {
        ASSERT_RC(ZOIB_OK, zhost_time_begin_block());
        ASSERT_RC(ZOIB_OK, zhost_process(gate));
        if (transport) ASSERT_RC(ZOIB_OK, zhost_process(transport));
        ASSERT_RC(ZOIB_OK, zhost_process(lfo));
        int32_t cv;
        ASSERT_RC(ZOIB_OK, zhost_read_cv(lfo, 0, &cv));
        ASSERT_EQ(pulse ? INT32_MAX : 0, cv);
        for (int j = 0; j < 3; ++j) {
            ASSERT_RC(ZOIB_OK, zhost_read_cv(gate, j + 1, &cv));
            ASSERT_EQ((expected & (1u << j)) ? INT32_MAX : 0, cv);
        }
    }
    PASS();
}

/* 300 BPM: 150 blocks per quarter. Prime through position zero. */
static enum greatest_test_res timeline(enum TestNote grid, enum TestNote duration, int count_index, int seven)
{
    int meter[] = {seven ? 6 : 3, seven ? 2 : 1, 5, 0, 1};
    int wave[] = {(int)(grid == Immediate ? Quarter : grid), 0, 0, 3, 5};
    int opts[] = {5, (int)grid, (int)duration, count_index};
    ASSERT_RC(ZOIB_OK, zhost_create(TRANSPORT, meter, 5, &transport));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, TRANSPORT_TEMPO, 65535));
    ASSERT_RC(ZOIB_OK, zhost_create(SYNC_LFO, wave, 5, &lfo));
    ASSERT_RC(ZOIB_OK, zhost_create(SYNC_GATE, opts, 4, &gate));
    CHECK_CALL(blocks(2, 0, 0, 0));
    PASS();
}

/* Transport outputs describe the same block as both readers. */
enum { RUNNING = 1, START_PULSE = 2, STOP_PULSE = 4, RESET_PULSE = 8 };

static enum greatest_test_res outputs(unsigned expected)
{
    for (int j = TRANSPORT_RUNNING; j <= TRANSPORT_RESET_OUT; ++j) {
        int32_t cv;
        ASSERT_RC(ZOIB_OK, zhost_read_cv(transport, j, &cv));
        ASSERT_EQ((expected & 1) ? INT32_MAX : 0, cv);
        expected >>= 1;
    }
    PASS();
}

TEST lifecycle_tracks_both_readers(void)
{
    CHECK_CALL(timeline(Quarter, Quarter, 1, 0));
    CHECK_CALL(outputs(RUNNING)); /* first match, no synthetic start */
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, TRANSPORT_RUN, 0));
    CHECK_CALL(blocks(1, HIGH, 0, 0));
    CHECK_CALL(outputs(RUNNING));
    CHECK_CALL(blocks(1, 0, 0, 0));
    CHECK_CALL(outputs(STOP_PULSE));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, TRANSPORT_RUN, 65535));
    ASSERT_RC(ZOIB_OK, zhost_write_cv(transport, TRANSPORT_RESET, HIGH));
    CHECK_CALL(blocks(1, 0, 0, 0));
    CHECK_CALL(outputs(0));
    CHECK_CALL(blocks(1, 0, BEGIN_GATE, 1));
    CHECK_CALL(outputs(RUNNING | START_PULSE | RESET_PULSE));
    CHECK_CALL(blocks(1, 0, ON, 0));
    CHECK_CALL(outputs(RUNNING));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, TRANSPORT_RUN, 0));
    CHECK_CALL(blocks(1, 0, ON, 0));
    CHECK_CALL(blocks(1, 0, END_GATE, 0));
    CHECK_CALL(outputs(STOP_PULSE));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, TRANSPORT_RUN, 65535));
    CHECK_CALL(blocks(2, 0, 0, 0)); /* resume away from zero, no SL pulse */
    CHECK_CALL(outputs(RUNNING | START_PULSE));
    PASS();
}

TEST conflict_silences_outputs_without_stop_or_restart(void)
{
    int32_t cv[2];
    int opts[] = {-1, -1, -1, -1, 1};
    ASSERT_RC(ZOIB_OK, zhost_create(TRANSPORT, opts, 5, &transport));
    ASSERT_RC(ZOIB_OK, zhost_create(SYNC_LFO, NULL, 0, &lfo));
    CHECK_CALL(run(2, cv));
    CHECK_CALL(outputs(RUNNING));
    zinst_t *other;
    ASSERT_RC(ZOIB_OK, zhost_create(TRANSPORT, opts, 5, &other));
    ASSERT_RC(ZOIB_OK, zhost_time_begin_block());
    ASSERT_RC(ZOIB_OK, zhost_process(other));
    int32_t level;
    ASSERT_RC(ZOIB_OK, zhost_read_cv(other, TRANSPORT_RUNNING, &level));
    ASSERT_EQ(0, level); /* the previous publication belongs to transport */
    ASSERT_RC(ZOIB_OK, zhost_process(transport));
    CHECK_CALL(run(1, cv));
    CHECK_CALL(outputs(0));
    zhost_destroy(other);
    CHECK_CALL(run(1, cv));
    CHECK_CALL(outputs(RUNNING));
    PASS();
}

TEST transport_defaults_to_three_cells(void)
{
    CHECK_CALL(create_timeline());
    for (int j = 0; j <= TRANSPORT_RESET_OUT; ++j) {
        int present;
        ASSERT_RC(ZOIB_OK, zhost_has_jack(transport, j, &present));
        ASSERT_EQ(j < TRANSPORT_RUNNING, present);
    }
    int32_t cv[3];
    CHECK_CALL(run(3, cv));
    ASSERT(cv[2] > 0);
    PASS();
}

TEST gate_tracks_lfo(enum TestNote note, unsigned ticks)
{
    CHECK_CALL(timeline(note, note, 1, 1));
    /* Four successive boundaries, including fractional-block periods. */
    for (unsigned i = 0; i < 2; ++i) {
        unsigned before = (2 * i * ticks + 299) / 300;
        unsigned start = ((2 * i + 1) * ticks + 299) / 300;
        unsigned end = ((2 * i + 2) * ticks + 299) / 300;
        CHECK_CALL(blocks(start - before - 1, 0, 0, 0));
        CHECK_CALL(blocks(1, HIGH, BEGIN_GATE, 1));
        CHECK_CALL(blocks(end - start - 1, 0, ON, 0));
        CHECK_CALL(blocks(1, 0, END_GATE, 1));
    }
    PASS();
}

/* Reproduce a cable that delivers Sync LFO's output on the following block.
 * At 300 BPM a quarter is 150 blocks. The delayed start must still end on
 * the eighth-note boundary, with one start and end pulse per beat. */
TEST timed_gate_follows_delayed_lfo(int wave)
{
    CHECK_CALL(timeline(Quarter, Eighth, 1, 0));
    CHECK_CALL(blocks(100, 0, 0, 0)); /* connect during the low half */
    lfo->opt[3] = wave;
    int32_t request = 0;
    for (unsigned b = 101; b <= 750; ++b) {
        unsigned phase = b % 150;
        unsigned expected = phase == 1 ? BEGIN_GATE : phase == 75 ? END_GATE :
                            phase > 1 && phase < 75 ? ON : 0;
        CHECK_CALL(blocks(1, request, expected, wave == 2 ? phase < 75 : phase == 0));
        ASSERT_RC(ZOIB_OK, zhost_read_cv(lfo, 0, &request));
    }
    PASS();
}

TEST manual_request_waits_for_next_boundary(void)
{
    CHECK_CALL(timeline(Quarter, Eighth, 1, 0));
    CHECK_CALL(blocks(149, 0, 0, 0));
    CHECK_CALL(blocks(1, 0, 0, 1));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(gate, 0, 65535));
    CHECK_CALL(blocks(149, 0, 0, 0));
    CHECK_CALL(blocks(1, 0, BEGIN_GATE, 1));
    PASS();
}

TEST delayed_request_expires_after_one_block(void)
{
    CHECK_CALL(timeline(Quarter, Eighth, 1, 0));
    CHECK_CALL(blocks(149, 0, 0, 0));
    CHECK_CALL(blocks(1, 0, 0, 1));
    CHECK_CALL(blocks(1, 0, 0, 0));
    CHECK_CALL(blocks(1, HIGH, 0, 0));
    CHECK_CALL(blocks(147, 0, 0, 0));
    CHECK_CALL(blocks(1, 0, BEGIN_GATE, 1));
    PASS();
}

TEST skipped_block_expires_delayed_request(void)
{
    CHECK_CALL(timeline(Quarter, Eighth, 1, 0));
    CHECK_CALL(blocks(149, 0, 0, 0));
    CHECK_CALL(blocks(1, 0, 0, 1));
    ASSERT_RC(ZOIB_OK, zhost_time_begin_block());
    ASSERT_RC(ZOIB_OK, zhost_process(transport));
    ASSERT_RC(ZOIB_OK, zhost_process(lfo));
    CHECK_CALL(blocks(1, HIGH, 0, 0));
    PASS();
}

TEST level_samples_only_at_boundaries(void)
{
    CHECK_CALL(timeline(Quarter, Quarter, 0, 0));
    CHECK_CALL(blocks(148, HIGH, 0, 0));
    CHECK_CALL(blocks(1, 0, 0, 0));
    CHECK_CALL(blocks(1, HIGH - 1, 0, 1));
    CHECK_CALL(blocks(149, HIGH, 0, 0)); /* one block late */
    CHECK_CALL(blocks(1, HIGH, BEGIN_GATE, 1));
    CHECK_CALL(blocks(149, 0, ON, 0));
    CHECK_CALL(blocks(1, 0, END_GATE, 1));
    PASS();
}

TEST second_edge_on_boundary_still_starts_gate(void)
{
    CHECK_CALL(timeline(Quarter, Eighth, 1, 0));
    CHECK_CALL(blocks(1, HIGH, 0, 0));
    CHECK_CALL(blocks(148, 0, 0, 0));
    CHECK_CALL(blocks(1, HIGH, BEGIN_GATE, 1));
    CHECK_CALL(blocks(74, 0, ON, 0));
    CHECK_CALL(blocks(1, 0, END_GATE, 0));
    PASS();
}

TEST repeated_requests_neither_cancel_nor_retrigger(void)
{
    CHECK_CALL(timeline(Quarter, Eighth, 1, 0));
    CHECK_CALL(blocks(1, HIGH, 0, 0));
    CHECK_CALL(blocks(73, 0, 0, 0));
    CHECK_CALL(blocks(1, HIGH, 0, 0));
    CHECK_CALL(blocks(74, 0, 0, 0));
    CHECK_CALL(blocks(1, 0, BEGIN_GATE, 1));
    CHECK_CALL(blocks(74, HIGH, ON, 0));
    CHECK_CALL(blocks(1, HIGH, END_GATE, 0));
    CHECK_CALL(blocks(74, HIGH, 0, 0));
    CHECK_CALL(blocks(1, HIGH, 0, 1));
    PASS();
}

TEST bar_from_beat_four_lasts_four_quarters(void)
{
    CHECK_CALL(timeline(Quarter, Bar, 1, 0));
    for (int beat = 1; beat <= 7; ++beat) {
        CHECK_CALL(blocks(149, 0, beat > 3 ? ON : 0, 0));
        unsigned expected = beat < 3 ? 0 : beat == 3 ? BEGIN_GATE : beat == 7 ? END_GATE : ON;
        CHECK_CALL(blocks(1, beat == 3 ? HIGH : 0, expected, 1));
    }
    PASS();
}

TEST bar_gate_follows_meter_change(void)
{
    CHECK_CALL(timeline(Bar, Bar, 2, 0));
    CHECK_CALL(blocks(599, 0, 0, 0));
    CHECK_CALL(blocks(1, HIGH, BEGIN_GATE, 1));
    transport->opt[0] = 6;
    transport->opt[1] = 2;
    CHECK_CALL(blocks(599, 0, ON, 0));
    CHECK_CALL(blocks(1, 0, ON, 1)); /* first 7/8 downbeat */
    CHECK_CALL(blocks(524, 0, ON, 0));
    CHECK_CALL(blocks(1, 0, END_GATE, 1));
    PASS();
}

TEST immediate_gate_uses_position_not_block_count(void)
{
    CHECK_CALL(timeline(Immediate, Eighth, 1, 0));
    CHECK_CALL(blocks(1, HIGH, BEGIN_GATE, 0));
    CHECK_CALL(blocks(24, 0, ON, 0));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, TRANSPORT_TEMPO, 0));
    /* One published 300 BPM step remains, then 50 * 300 ticks at 20 BPM. */
    CHECK_CALL(blocks(750, 0, ON, 0));
    CHECK_CALL(blocks(1, 0, END_GATE, 0));
    PASS();
}

TEST stop_ends_the_gate(void)
{
    CHECK_CALL(timeline(Immediate, Quarter, 1, 0));
    CHECK_CALL(blocks(1, HIGH, BEGIN_GATE, 0));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, TRANSPORT_RUN, 0));
    CHECK_CALL(blocks(1, HIGH, ON, 0));
    CHECK_CALL(blocks(1, HIGH, END_GATE, 0));
    CHECK_CALL(blocks(1, HIGH, 0, 0));
    PASS();
}

/* Start at zero, so that the elapsed position cannot reach the length. */
TEST reset_ends_the_gate(void)
{
    CHECK_CALL(timeline(Quarter, Quarter, 1, 0));
    CHECK_CALL(blocks(1, HIGH, 0, 0));
    ASSERT_RC(ZOIB_OK, zhost_write_cv(transport, TRANSPORT_RESET, HIGH));
    CHECK_CALL(blocks(1, 0, 0, 0));
    CHECK_CALL(blocks(1, 0, BEGIN_GATE, 1));
    ASSERT_RC(ZOIB_OK, zhost_write_cv(transport, TRANSPORT_RESET, 0));
    CHECK_CALL(blocks(10, 0, ON, 0));
    ASSERT_RC(ZOIB_OK, zhost_write_cv(transport, TRANSPORT_RESET, HIGH));
    CHECK_CALL(blocks(1, 0, ON, 0));
    CHECK_CALL(blocks(1, 0, END_GATE, 1));
    CHECK_CALL(blocks(1, 0, 0, 0));
    PASS();
}

TEST lost_time_ends_the_gate(void)
{
    CHECK_CALL(timeline(Immediate, Quarter, 1, 0));
    CHECK_CALL(blocks(1, HIGH, BEGIN_GATE, 0));
    zhost_destroy(transport);
    transport = NULL;
    CHECK_CALL(blocks(1, HIGH, END_GATE, 0));
    CHECK_CALL(blocks(1, HIGH, 0, 0));
    PASS();
}

/* A block that the gate misses is no event; the end follows the position. */
TEST skipped_block_keeps_the_gate(void)
{
    CHECK_CALL(timeline(Immediate, Eighth, 1, 0));
    CHECK_CALL(blocks(1, HIGH, BEGIN_GATE, 0));
    ASSERT_RC(ZOIB_OK, zhost_time_begin_block());
    ASSERT_RC(ZOIB_OK, zhost_process(transport));
    ASSERT_RC(ZOIB_OK, zhost_process(lfo));
    CHECK_CALL(blocks(73, 0, ON, 0));
    CHECK_CALL(blocks(1, 0, END_GATE, 0));
    PASS();
}

TEST option_edit_discards_armed_request(void)
{
    CHECK_CALL(timeline(Quarter, Eighth, 1, 0));
    CHECK_CALL(blocks(1, HIGH, 0, 0));
    gate->opt[3] = 2;
    CHECK_CALL(blocks(148, 0, 0, 0));
    CHECK_CALL(blocks(1, 0, 0, 1));
    PASS();
}

TEST reset_starts_armed_request_at_zero(void)
{
    CHECK_CALL(timeline(Quarter, Eighth, 1, 0));
    CHECK_CALL(blocks(10, 0, 0, 0));
    CHECK_CALL(blocks(1, HIGH, 0, 0));
    ASSERT_RC(ZOIB_OK, zhost_write_cv(transport, TRANSPORT_RESET, HIGH));
    CHECK_CALL(blocks(1, 0, 0, 0));
    CHECK_CALL(blocks(1, 0, BEGIN_GATE, 1));
    CHECK_CALL(outputs(RUNNING | RESET_PULSE));
    CHECK_CALL(blocks(74, 0, ON, 0));
    CHECK_CALL(blocks(1, 0, END_GATE, 0));
    PASS();
}

/* Arm while stopped, reset, then start: the gate starts at zero. */
TEST armed_request_waits_for_the_start(void)
{
    CHECK_CALL(timeline(Quarter, Eighth, 1, 0));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, TRANSPORT_RUN, 0));
    CHECK_CALL(blocks(2, 0, 0, 0));
    CHECK_CALL(blocks(1, HIGH, 0, 0));
    ASSERT_RC(ZOIB_OK, zhost_write_cv(transport, TRANSPORT_RESET, HIGH));
    CHECK_CALL(blocks(2, 0, 0, 0));
    CHECK_CALL(outputs(RESET_PULSE));
    CHECK_CALL(blocks(198, 0, 0, 0));
    CHECK_CALL(outputs(0));
    ASSERT_RC(ZOIB_OK, zhost_write_knob(transport, TRANSPORT_RUN, 65535));
    CHECK_CALL(blocks(1, 0, 0, 0));
    CHECK_CALL(blocks(1, 0, BEGIN_GATE, 1));
    CHECK_CALL(blocks(74, 0, ON, 0));
    CHECK_CALL(blocks(1, 0, END_GATE, 0));
    PASS();
}

SUITE(transport_outputs)
{
    SET_SETUP(setup, NULL);
    SET_TEARDOWN(teardown, NULL);
    RUN_TEST(lifecycle_tracks_both_readers);
    RUN_TEST(conflict_silences_outputs_without_stop_or_restart);
    RUN_TEST(transport_defaults_to_three_cells);
}

SUITE(sync_gate)
{
    SET_SETUP(setup, NULL);
    SET_TEARDOWN(teardown, NULL);
    RUN_TESTp(gate_tracks_lfo, Quarter, 45000);
    RUN_TESTp(gate_tracks_lfo, Bar, 157500);
    RUN_TESTp(gate_tracks_lfo, Whole, 180000);
    RUN_TESTp(gate_tracks_lfo, Half, 90000);
    RUN_TESTp(gate_tracks_lfo, Eighth, 22500);
    RUN_TESTp(gate_tracks_lfo, Sixteenth, 11250);
    RUN_TESTp(gate_tracks_lfo, ThirtySecond, 5625);
    RUN_TESTp(timed_gate_follows_delayed_lfo, 2); /* square */
    RUN_TESTp(timed_gate_follows_delayed_lfo, 3); /* trigger */
    RUN_TEST(manual_request_waits_for_next_boundary);
    RUN_TEST(delayed_request_expires_after_one_block);
    RUN_TEST(skipped_block_expires_delayed_request);
    RUN_TEST(level_samples_only_at_boundaries);
    RUN_TEST(second_edge_on_boundary_still_starts_gate);
    RUN_TEST(repeated_requests_neither_cancel_nor_retrigger);
    RUN_TEST(bar_from_beat_four_lasts_four_quarters);
    RUN_TEST(bar_gate_follows_meter_change);
    RUN_TEST(immediate_gate_uses_position_not_block_count);
    RUN_TEST(stop_ends_the_gate);
    RUN_TEST(reset_ends_the_gate);
    RUN_TEST(lost_time_ends_the_gate);
    RUN_TEST(skipped_block_keeps_the_gate);
    RUN_TEST(option_edit_discards_armed_request);
    RUN_TEST(reset_starts_armed_request_at_zero);
    RUN_TEST(armed_request_waits_for_the_start);
}

/* Compatibility examples, independent of generated layouts. The last byte
 * is the raw saved FID. A dash is an absent jack, never a renumbered port.
 * I/O = audio in/out, i/o = CV in/out. */
static const struct saved_case {
    const char *name;
    uint8_t bytes[8];
    unsigned overrides;
    const char *slots;
} saved_cases[] = {
    {"Repitch", {2,0,0,0,0,0,0,2}, 0, "IiO"},
    {"Repitch", {6,0,0,0,0,0,0,2}, 1, "IiO"},
    {"Transport", {3,1,0,0,0,0,0,3}, 0, "iii----"},
    {"Transport", {7,3,15,2,1,0,0,3}, 5, "iiioooo"},
    {"Sync LFO", {0,0,0,0,0,0,0,4}, 0, "o--"},
    {"Sync LFO", {0,0,0,0,0,1,0,4}, 7, "oi-"},
    {"Sync LFO", {0,0,0,0,0,0,1,4}, 7, "o-i"},
    {"Sync LFO", {6,7,5,3,15,1,1,4}, 7, "oii"},
    {"I/Q", {0,0,0,0,0,0,0,15}, 0, "IOO"},
    {"Sync Gate", {0,0,0,0,0,0,0,16}, 0, "iooo"},
    {"Sync Gate", {15,7,6,9,0,0,0,16}, 4, "iooo"},
    {"Buffer", {0,1,0,0,0,0,0,17}, 0, "I"},
    {"Buffer", {15,5,0,0,0,0,0,17}, 2, "I"},
    {"Head", {0,0,0,0,0,0,0,18}, 0, "i-O-"},
    {"Head", {15,1,0,0,0,0,0,18}, 7, "--O-"},
    {"Head", {15,0,7,0,0,0,0,18}, 7, "iiOi"},
    {"Head", {15,1,7,15,6,1,0,18}, 7, "-iOi"},
    {"Slope Filter", {0,1,1,0,0,0,0,192}, 0, "Ii-iO"},
    {"Slope Filter", {1,2,0,0,0,0,0,192}, 3, "IiO--"},
    {"Poly Pitch", {0,3,0,0,0,3,0,193}, 0, "Io-----------"},
    {"Poly Pitch", {1,2,2,1,0,1,0,193}, 6, "Ioo----oo----"},
    {"Poly Pitch", {5,5,6,1,1,2,0,193}, 6, "Ioooooooooooo"},
};

static zoib_result saved_instance(const struct saved_case *c, zinst_t **out)
{
    int options[7];
    for (unsigned i = 0; i < c->overrides; ++i) options[i] = c->bytes[i];
    return zhost_create(c->bytes[7], options, c->overrides, out);
}

TEST saved_options_and_jack_slots(const struct saved_case *c)
{
    zinst_t *m = NULL;
    ASSERT_RC(ZOIB_OK, saved_instance(c, &m));
    ASSERT_EQ(250, m->desc->id);
    ASSERT_STR_EQ(c->name, m->desc->name);
    ASSERT_EQ(sizeof c->bytes, sizeof m->opt);
    ASSERT_MEM_EQ(c->bytes, m->opt, sizeof c->bytes);
    const char *slot = c->slots;
    for (zlist_t *n = m->jacks; n; n = n->next) {
        const zjack_t *j = n->item;
        ASSERT(*slot);
        char role = !j ? '-' : j->type == ZJACK_AUDIO ?
            (j->dir == ZJACK_IN ? 'I' : 'O') : (j->dir == ZJACK_IN ? 'i' : 'o');
        ASSERT_EQ(*slot, role);
        ++slot;
    }
    ASSERT_EQ(0, *slot);
    zhost_destroy(m);
    PASS();
}

SUITE(saved_layouts)
{
    for (unsigned i = 0; i < sizeof saved_cases / sizeof *saved_cases; ++i)
        RUN_TESTp(saved_options_and_jack_slots, &saved_cases[i]);
}

/* Supply the same native instances to the optional desktop round-trip test. */
static int print_saved_layouts(void)
{
    for (unsigned i = 0; i < sizeof saved_cases / sizeof *saved_cases; ++i) {
        const struct saved_case *c = &saved_cases[i];
        zinst_t *m = NULL;
        if (saved_instance(c, &m) != ZOIB_OK) return 1;
        for (unsigned k = 0; k < sizeof m->opt; ++k) printf("%02x", m->opt[k]);
        printf("\t%u", c->overrides);
        unsigned index = 0;
        for (zlist_t *n = m->jacks; n; n = n->next, ++index) {
            const zjack_t *j = n->item;
            if (j) printf("\t%u:%s_%s:%s:%u", index, j->type == ZJACK_AUDIO ? "audio" : "cv",
                          j->dir == ZJACK_IN ? "in" : "out", j->name, j->knob);
        }
        putchar('\n');
        zhost_destroy(m);
    }
    return 0;
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--saved-layouts")) return print_saved_layouts();
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(saved_layouts);
    RUN_SUITE(repitch);
    RUN_SUITE(transport_outputs);
    RUN_SUITE(sync_lfo);
    RUN_SUITE(sync_gate);
    RUN_SUITE(slope_filter);
    GREATEST_MAIN_END();
}
