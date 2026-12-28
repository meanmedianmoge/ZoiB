/* SDK <-> framed loopback <-> actual PatchMid handler, with stock globals
 * and the on-device PATCH provider stubbed. From the repository root:
 * cc -std=c11 -Isrc/shared -Isrc/firmware/include -Isrc/firmware/native \
 *    -Isrc/host/libzoib -Isrc/host/libzoib/include test/patchmid.c \
 *    src/host/libzoib/{,patch/}*.c src/shared/wire/zlink.c \
 *    src/shared/zpk/zpk.c -lz -lm -o /tmp/patchmid-test && /tmp/patchmid-test
 */
#define ZOIB_HOST
#include "zoib.h"
#include "zpackage.h"
#undef ZOIB_IMPORTS
#define ZOIB_IMPORTS
#include "wire/monitor.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static unsigned fw_current_slot(void) { return 40; }
static unsigned fw_graph_busy(void) { return 0; }
static void fw_jack_turn(void) {}
static void (*fw_screen_turn)(void);
static unsigned fw_load_state, fw_sort_index, fw_dsp_meter = 800, fw_dsp_cycles = 235930;
#define mz_compress(...) (abort(), 0)
#define mz_adler32(...) (abort(), 0u)
#include "../src/firmware/packages/service/patchmid/patchmid.c"
int zsd_test_inflate_init(struct ztransfer_stream *s) { (void)s; abort(); }
int zsd_test_inflate(struct ztransfer_stream *s, int c) { (void)s; (void)c; abort(); }
int zsd_test_inflate_end(struct ztransfer_stream *s) { (void)s; abort(); }
uint32_t zsd_test_adler(uint32_t a, const uint8_t *p, unsigned n)
{ (void)a; (void)p; (void)n; abort(); }

static unsigned scans, writes, messages, bytes, current = 10000;
static uint8_t reply[ZL_MAX_WIRE];
static unsigned length;

static zoib_result observe_patch(struct zpatch_observation *o)
{
    ++scans;
    *o = (struct zpatch_observation){
        .slot = fw_current_slot(), .revision = 123, .values = current + 1,
        .meter = fw_dsp_meter, .block_cycles = fw_dsp_cycles
    };
    return ZOIB_OK;
}

static zoib_result set_param(const struct zpatch_address *a, const struct zpatch_change *c,
                             struct zpatch_param *out)
{
    assert(c && c->conditional && a->first.key == 15);
    if (c->revision) ++scans;
    if (c->expected != current) return ZOIB_ECONFLICT;
    ++writes;
    current = c->value;
    *out = (struct zpatch_param){ .address = *a, .value = current,
        .first = {"LFO", "rate"}, .second = {"Filter", "frequency"}, .display = "0.50" };
    return ZOIB_OK;
}

static zoib_result send_midi(void *ctx, const uint8_t *in, size_t n)
{
    (void)ctx;
    uint8_t body[ZL_MAX_PACKED];
    unsigned count;
    assert(n >= 5 && n <= ZL_MAX_WIRE);
    memcpy(body, in + 4, n - 5);
    assert(zl_body(body, n - 5, &count) == ZOIB_OK && count >= 4);
    unsigned size;
    if (body[0] == ZMON_SERVICE) {
        assert(body[3] == ZMON_PING && count == 8);
        memmove(body + 2, body + 4, 4);
        size = 4;
    } else {
        assert(body[0] == ZPM_SERVICE);
        zoib_result result = command(body + 2, count - 2, &size);
        if (result) {
            body[0] |= ZL_ERROR;
            zput_le(body + 2, result, 2);
            size = 2;
        }
    }
    body[0] |= ZL_REPLY;
    assert(zl_frame(reply, body, size + 2, &length) == ZOIB_OK);
    bytes += n + length;
    ++messages;
    return ZOIB_OK;
}

static zoib_result recv_midi(void *ctx, uint8_t *out, size_t cap, unsigned ms, size_t *n)
{
    (void)ctx; (void)ms;
    assert(length && length <= cap);
    memcpy(out, reply, length);
    *n = length;
    length = 0;
    return ZOIB_OK;
}

static zoib_result now(void *ctx, uint64_t *ms) { (void)ctx; *ms = 12345; return ZOIB_OK; }
static zoib_result delay(void *ctx, unsigned ms) { (void)ctx; (void)ms; return ZOIB_OK; }

static void report(const char *what, unsigned expected, unsigned wire_bytes, unsigned walks)
{
    printf("%s: %u round trips, %u bytes, %u scans\n", what, messages, bytes, scans);
    assert(messages == expected && bytes == wire_bytes && scans == walks);
    messages = bytes = scans = 0;
}

int main(void)
{
    static const struct zoib_PATCH_v9 provider = {.observe = observe_patch, .param = set_param};
    zpm_imports.graph = &provider;
    struct zoib_io io = {NULL, send_midi, recv_midi, now, delay};
    zoib_session *s;
    zoib_patch *p;
    assert(!zoib_create(&io, 100, 1, &s) && !zoib_patch_create(s, &p));
    struct zoib_observation obs;
    struct zoib_meter m;
    assert(!zoib_ping(s) && !zoib_patch_observe(p, &obs));
    report("old slot", 2, 78, 1);
    assert(!zoib_patch_meter(p, &m) && m.slot == 40 && m.dsp_tenths == 800);
    assert(m.dsp_source == ZOIB_DSP_METER);
    report("quick slot", 1, 38, 0);
    for (unsigned cable = 0; cable <= 1; ++cable) {
        struct zoib_address a = {.first = {1,15,2}, .second = {2,4,1}, .cable = cable};
        uint32_t next;
        assert(!zoib_ping(s) && !zoib_patch_observe(p, &obs));
        assert(!zoib_patch_set_at(p, &a, 8192, 10000, obs.revision));
        assert(!zoib_patch_observe(p, &obs));
        report(cable ? "old gain" : "old knob", 4, cable ? 202 : 182, 3);
        assert(!zoib_patch_checked_set(p, &a, 10000, 8192, 40, 123, obs.values, &next));
        assert(next == 10001);
        report(cable ? "quick gain" : "quick knob", 1, cable ? 61 : 54, 2);
    }
    uint32_t guard = 9, features;
    assert(!zoib_patch_features(p, &features) && (features & 31) == 31);
    struct zoib_address a = {.first = {1,15,2}};
    assert(zoib_patch_checked_set(p, &a, 0, 10000, 41, 123, 10001, &guard) == ZOIB_EREVISION);
    assert(zoib_patch_checked_set(p, &a, 0, 10000, 40, 122, 10001, &guard) == ZOIB_EREVISION);
    assert(zoib_patch_checked_set(p, &a, 0, 10000, 40, 123, 10002, &guard) == ZOIB_ECONFLICT);
    assert(zoib_patch_checked_set(p, &a, 0, 9999, 40, 123, 10001, &guard) == ZOIB_ECONFLICT);
    assert(writes == 4 && current == 10000 && guard == 9);
    fw_screen_turn = fw_jack_turn;
    assert(!zoib_patch_meter(p, &m) && m.dsp_source == ZOIB_DSP_BLOCK && m.dsp_tenths == 500);
    fw_load_state = 1;
    assert(zoib_patch_meter(p, &m) == ZOIB_EBUSY);
    unsigned size;
    uint8_t bad[32] = {ZPM_PROTO, CHECKED_SET};
    for (unsigned n = 2; n <= sizeof bad; ++n) {
        assert(command(bad, n, &size) == ZOIB_EINVAL);
    }
    assert(writes == 4);
    zoib_patch_destroy(p);
    zoib_destroy(s);
}
