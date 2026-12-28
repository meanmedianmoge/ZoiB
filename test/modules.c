/* Native DSP tests for Repitch, Transport, Sync LFO and Slope Filter. I/Q has its
 * own runner for the fork's FIDs and full-scale and quiet impulses. */
#include <inttypes.h>
#include <string.h>
#include "test.h"
#include "module.h"

/* Jack indices from the module sources. */
enum { REPITCH_IN, REPITCH_SHIFT, REPITCH_OUT };
enum { TRANSPORT_TEMPO, TRANSPORT_RUN, TRANSPORT_RESET };
enum { SYNC_LFO_OUT };
enum { SLOPE_IN, SLOPE_CUTOFF, SLOPE_LEGACY_OUT, SLOPE_RESONANCE, SLOPE_OUT };

static zinst_t *pitch, *transport, *lfo, *filter;

static void setup(void *udata)
{
    (void)udata;
    pitch = transport = lfo = filter = NULL;
}

static void teardown(void *udata)
{
    (void)udata;
    zhost_destroy(pitch);
    zhost_destroy(transport);
    zhost_destroy(lfo);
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

SUITE(sync_lfo)
{
    SET_SETUP(setup, NULL);
    SET_TEARDOWN(teardown, NULL);
    RUN_TEST(sync_lfo_without_transport_is_zero);
    RUN_TEST(saw_wraps_once_per_quarter_at_the_tempo);
    RUN_TEST(stopped_transport_holds_the_wave);
    RUN_TEST(reset_returns_the_wave_to_zero);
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

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(repitch);
    RUN_SUITE(sync_lfo);
    RUN_SUITE(slope_filter);
    GREATEST_MAIN_END();
}
