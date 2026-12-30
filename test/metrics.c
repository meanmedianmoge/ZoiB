/* Exercise the public SDK with legacy single-byte stats and real PATCHMID. */
#include "fake/loopback.h"
#include "fake/patchmid.h"
#include "wire/monitor.h"
#include "wire/powf.h"
#include "wire/sram.h"

static struct loopback bus;
static unsigned samples, rows;
static int32_t state, peak;
static zoib_result fail, stop, sample_error;
static int truncate_reply, absent, locked;
static struct zoib_metric seen[32];

static zoib_result graph(const struct zpatch_visitor *v, void *ctx, unsigned *revision)
{
    if (locked) return ZOIB_EBUSY;
    *revision = 789;
    const struct zpatch_node nodes[] = {
        { .id = 1, .code = 14, .name = "NAM" }, /* stock lookalike */
        { .id = 2, .code = ZPATCH_CUSTOM | 14, .page = 2, .key = 7, .name = "Amp" },
        { .id = 3, .code = ZPATCH_CUSTOM | 9, .page = 3, .key = 7, .name = "Cab" }
    };
    for (unsigned i = 0; i < 3; ++i) {
        assert(!v->node(&nodes[i], ctx));
        assert(!v->jack(0, 1, 0, "status", ctx));
        assert(!v->jack(1, 0, 1, "peak", ctx));
        assert(!v->jack(i == 2 ? 3 : 2, 0, 0, "status", ctx));
    }
    return v->jack(4, 0, 0, "peak", ctx);
}

static zoib_result sample(struct zpatch_port port, unsigned revision, struct zpatch_cv *out)
{
    assert(revision == 789 && port.key == 7);
    ++samples;
    if (sample_error) return sample_error;
    if (port.page == 2) {
        assert(port.jack == 2);
        out->signal = state;
    } else {
        assert(port.page == 3 && (port.jack == 3 || port.jack == 4));
        out->signal = port.jack == 3 ? 0x40000000 : peak;
    }
    out->knob = out->input = 0;
    return ZOIB_OK;
}

static zoib_result dispatch(unsigned service, uint8_t *p, unsigned length, unsigned *size)
{
    if (fail) return fail;
    if (service == ZPM_SERVICE) return command(p, length, size);
    if (service == ZMON_SERVICE) {
        assert(length == 10 && p[0] == ZMON_PROTO && p[1] == ZMON_FIND);
        static const char nam[8] = "NAM", conv[8] = "CONV";
        assert(!memcmp(p + 2, nam, 8) || !memcmp(p + 2, conv, 8));
        memmove(p, p + 2, 8);
        memset(p + 8, 0, ZMON_ACTIVE_BYTES - 8);
        *size = absent ? 0 : ZMON_ACTIVE_BYTES - truncate_reply;
        return ZOIB_OK;
    }
    assert(length == 1);
    uint8_t *q = p;
    if (service == ZPOWF_SERVICE) {
        assert(*p == ZPOWF_STATS);
        for (unsigned i = 0; i < 5; ++i) q = zput_le(q, UINT32_MAX - i, 4);
    } else {
        assert(service == ZSRAM_SERVICE && *p == ZSRAM_STATS);
        *q++ = ZSRAM_HOOK | ZSRAM_RANGE(0);
        q = zput_le(q, 513, 4);
        for (unsigned i = 0; i < 2; ++i) {
            *q++ = i ? 255 : 3;
            for (unsigned j = 0; j < 4; ++j) q = zput_le(q, i ? 0 : 1000 - j, 4);
        }
    }
    *size = q - p - truncate_reply;
    return ZOIB_OK;
}

static zoib_result collect_metric(void *ctx, const struct zoib_metric *m)
{
    assert(ctx == seen && rows < 32 && m->type == ZOIB_METRIC_UINT32);
    seen[rows++] = *m;
    return stop;
}

static zoib_result read_metrics(zoib_session *s, const char *filter)
{
    rows = samples = bus.messages = 0;
    return zoib_metrics(s, filter, collect_metric, seen);
}

static zoib_result failed_send(void *ctx, const uint8_t *data, size_t length)
{
    (void)ctx;
    (void)data;
    (void)length;
    return ZOIB_ENOSERVICE;
}

int main(void)
{
    static const struct zoib_PATCH_v9 provider = { .graph = graph, .cv = sample };
    zpm_imports.graph = &provider;
    bus.dispatch = dispatch;
    struct zoib_io io = loopback_io(&bus);
    zoib_session *s;
    assert(!zoib_create(&io, 100, 1, &s));
    assert(zoib_metrics(NULL, NULL, collect_metric, seen) == ZOIB_EINVAL);
    assert(zoib_metrics(s, NULL, NULL, NULL) == ZOIB_EINVAL);
    state = INT32_MAX;
    peak = 45678 << 12;
    assert(!read_metrics(s, NULL) && rows == 20 && samples == 3);
    assert(!seen[0].instance && !strcmp(seen[0].package.text, "POWF"));
    assert(!strcmp(seen[0].value.text, "4294967295") && seen[4].raw == UINT32_MAX - 4);
    assert(seen[5].raw == 65 && seen[6].raw == 513 && seen[7].raw == 3);
    assert(seen[10].raw == 998 && !strcmp(seen[10].name.text, "largest0"));
    assert(!strcmp(seen[12].value.text, "-1") && seen[12].raw == UINT32_MAX);
    assert(seen[17].instance && seen[17].module == 1 && seen[17].raw == 2);
    assert(seen[18].page == 3 && seen[18].cell == 7 && seen[18].raw == 1);
    assert(seen[19].raw == 45678 && !strcmp(seen[19].package.text, "CONV"));
    assert(!read_metrics(s, "WF.Hi") && rows == 1 && bus.messages == 1);
    assert(seen[0].raw == UINT32_MAX - 1);
    assert(!read_metrics(s, "largest") && rows == 2 && bus.messages == 1);
    assert(!read_metrics(s, "unmatched") && !rows && !bus.messages);
    state = -2 * 0x04000000;
    assert(!read_metrics(s, "nam") && rows == 1 && samples == 1);
    assert(!strcmp(seen[0].value.text, "-2") && seen[0].raw == (uint32_t)-2);
    state = 0;
    assert(!read_metrics(s, ".state") && rows == 2 && !seen[0].raw);
    peak = INT32_MAX;
    assert(!read_metrics(s, "peak") && samples == 1 && seen[0].raw == 524288);
    sample_error = ZOIB_EREVISION;
    assert(read_metrics(s, "nam") == ZOIB_EREVISION && !rows);
    sample_error = ZOIB_OK;
    stop = ZOIB_ENOSERVICE;
    assert(read_metrics(s, "") == stop && rows == 1 && bus.messages == 1);
    assert(read_metrics(s, "conv") == stop && rows == 1 && samples == 1);
    stop = ZOIB_OK;
    locked = absent = 1;
    assert(!read_metrics(s, NULL) && rows == 17 && !samples && bus.messages == 5);
    assert(!read_metrics(s, "conv") && !rows && bus.messages == 2);
    absent = 0;
    assert(read_metrics(s, "nam") == ZOIB_EBUSY && !rows);
    locked = 0;
    truncate_reply = 1;
    assert(read_metrics(s, "nam") == ZOIB_EBADMSG && !rows);
    assert(read_metrics(s, "sram") == ZOIB_EBADMSG && !rows);
    assert(read_metrics(s, "powf") == ZOIB_EBADMSG && !rows);
    fail = ZOIB_ENOSERVICE;
    assert(!read_metrics(s, NULL) && !rows && bus.messages == 3);
    fail = ZOIB_EBUSY;
    assert(read_metrics(s, NULL) == fail && !rows);
    zoib_destroy(s);

    /* Transport failures with the same code are not absent packages. */
    io.send = failed_send;
    assert(!zoib_create(&io, 100, 1, &s));
    assert(read_metrics(s, "powf") == ZOIB_ENOSERVICE);
    assert(read_metrics(s, "nam") == ZOIB_ENOSERVICE);
    zoib_destroy(s);
    return 0;
}
