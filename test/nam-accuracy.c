/* Optional host benchmark. Set REF to the reference directory from
 * https://github.com/tone-3000/nam-a2-engine (tested at 3f774b0).
 * cc -std=c11 -O2 -Isrc/shared -Isrc/host/libzoib/include -Isrc/host/libzoib -I"$REF" \
 *   test/nam-accuracy.c src/host/libzoib/nam.c src/host/libzoib/nam_json.c \
 *   "$REF/a2_reference.c" -lm -o /tmp/nam-accuracy
 * /tmp/nam-accuracy capture.nam [...]
 *
 * Compare both calibrations on identical signals absent from the compiler.
 * Report dB relative to the signal above the model's silence offset.
 * Include DC error and count internal clips across the entire render.
 */
#include "a2_reference.h"
#include "nam.h"
#include "znam_engine.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

enum { FRAMES = 16384, SETTLE = 6400 };
static uint8_t bytes[NAM_INPUT_LIMIT+1];
static float input[FRAMES];
static double reference[FRAMES];

enum probe { SWEEP, NOISE, DECAY, NOISE2 };
static const char *const names[] = { "sweep", "noise", "decay", "noise2" };

static void stimulus(double db, enum probe kind)
{
    const double tau = 6.283185307179586;
    double peak = 0, filtered = 0;
    uint32_t seed = kind < DECAY ? 173 : 73127;
    double pole = kind < DECAY ? .85 : .68;
    input[0] = 0;
    for (int i = 1; i < FRAMES; ++i) {
        double t = i / 48000.0;
        seed = 1664525u*seed + 1013904223u;
        filtered = pole*filtered + (seed * 0x1p-31 - 1);
        if (kind == SWEEP) {
            input[i] = .57*sin(tau*(103*t+1350*t*t)) + .31*sin(tau*196*t) + .12*sin(tau*53*t);
        } else if (kind == DECAY) {
            double u = (i % 3701)/48000.0;
            input[i] = exp(-38*u) * (sin(tau*87.3*t) + .43*sin(tau*174.9*t) +
                                    .22*sin(tau*698.5*t) + .04*filtered);
        } else input[i] = filtered;
        peak = fmax(peak, fabs(input[i]));
    }
    double gain = pow(10, db/20)/peak;
    for (int i = 0; i < FRAMES; ++i)
        input[i] = nearbyint(input[i]*gain*0x1p31)*0x1p-31;
}

static double measure(const struct model *model)
{
    struct work work = {0};
    struct history history = {0};
    double signal = 0, error = 0;
    clips = 0;
    for (int i = 0; i < FRAMES; i += BLOCK) {
        int32_t x[BLOCK], y[BLOCK];
        for (int j = 0; j < BLOCK; ++j) x[j] = (int32_t)(input[i+j]*0x1p31);
        render(model, &work, &history, x, y, 0);
        if (i < SETTLE) continue;
        for (int j = 0; j < BLOCK; ++j) {
            double want = fmin(1-0x1p-31, fmax(-1, reference[i+j]));
            double v = want-reference[0], e = y[j]*0x1p-31-want;
            signal += v*v;
            error += e*e;
        }
    }
    return signal > 0 ? 10*log10(signal/error) : NAN;
}

static int compare(const char *path)
{
    FILE *fp = fopen(path, "rb");
    if (!fp) { perror(path); return 1; }
    struct zoib_blob src = { bytes, fread(bytes, 1, sizeof bytes, fp) };
    int failed = ferror(fp);
    fclose(fp);
    if (failed || src.size > NAM_INPUT_LIMIT) return 1;
    struct nam_file file[2];
    struct model model[2];
    for (int k = 0; k < 2; ++k) {
        struct nam_info info;
        size_t size;
        if (nam_compile(&src, -12*k, &file[k], sizeof file[k], &size, &info) != ZOIB_OK ||
            size != sizeof file[k] || nam_prepare(&model[k], &file[k]) != ZOIB_OK) {
            fprintf(stderr, "%s: %s\n", path, info.detail ? info.detail : "invalid model");
            return 1;
        }
    }
    double w[NAM_PARAMS];
    float weights[NAM_PARAMS];
    const char *detail;
    if (nam_decode(bytes, src.size, model, w, &detail) != ZOIB_OK) return 1;
    for (int i = 0; i < NAM_PARAMS; ++i) weights[i] = (float)w[i];
    a2_ref_t *ref = a2_ref_create(A2_REF_LITE_CHANNELS, weights, NAM_PARAMS);
    if (!ref) return 1;
    for (enum probe n = SWEEP; n <= NOISE2; ++n) {
        const int levels[] = { -12, -20, -40, -60 };
        for (size_t i = 0; i < sizeof levels / sizeof *levels; ++i) {
            int db = levels[i];
            stimulus(db, n);
            a2_ref_reset(ref);
            a2_ref_prewarm(ref);
            a2_ref_process(ref, input, reference, FRAMES);
            double standard = measure(model);
            unsigned base_clips = clips;
            double quiet = measure(model+1);
            printf("%s\t%s\t%d\t%.2f\t%.2f\t%u\t%u\n", path, names[n],
                   db, standard, quiet, base_clips, clips);
        }
    }
    a2_ref_destroy(ref);
    return 0;
}

int main(int argc, char **argv)
{
    if (argc < 2) return 2;
    puts("capture\tprobe\tdBFS\tSNR(0)\tSNR(-12)\tclips(0)\tclips(-12)");
    int failed = 0;
    for (int i = 1; i < argc; ++i) failed |= compare(argv[i]);
    return failed;
}
