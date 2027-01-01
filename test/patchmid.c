/* SDK round trips, wire bytes and graph scans for live edits and meters. */
#include "fake/loopback.h"
#include "fake/patchmid.h"
#include "wire/monitor.h"
#include <stdio.h>

static unsigned scans, writes, current = 10000;
static unsigned observations_until_fault;
static zoib_result observation_fault;
static struct loopback bus;
static struct zpatch_port focus;

static zoib_result observe_patch(struct zpatch_observation *o)
{
    ++scans;
    *o = (struct zpatch_observation){
        .slot = fw_current_slot(), .revision = 123, .values = current + 1,
        .selected = focus.page != 0, .focus = focus,
        .meter = fw_dsp_meter, .block_cycles = fw_dsp_cycles
    };
    if (observations_until_fault && !--observations_until_fault) {
        if (observation_fault == ZOIB_EREVISION) ++o->revision;
        else return observation_fault;
    }
    return ZOIB_OK;
}

static zoib_result set_param(const struct zpatch_address *a, const struct zpatch_change *c,
                             struct zpatch_param *out)
{
    if (!c) {
        *out = (struct zpatch_param){ .address = *a, .value = current,
            .first = {"Output", "out"}, .second = {"Input", "in"} };
        return ZOIB_OK;
    }
    assert(c->conditional && a->first.key == 15);
    if (c->revision) ++scans;
    if (c->expected != current) return ZOIB_ECONFLICT;
    ++writes;
    current = c->value;
    *out = (struct zpatch_param){ .address = *a, .value = current,
        .first = {"LFO", "rate"}, .second = {"Filter", "frequency"}, .display = "0.50" };
    return ZOIB_OK;
}

static zoib_result dispatch_patch(unsigned service, uint8_t *payload, unsigned length, unsigned *size)
{
    if (service == ZMON_SERVICE) {
        assert(length == 6 && payload[1] == ZMON_PING);
        memmove(payload, payload + 2, 4);
        *size = 4;
        return ZOIB_OK;
    }
    assert(service == ZPM_SERVICE);
    return command(payload, length, size);
}

static void report(const char *what, unsigned expected, unsigned wire_bytes, unsigned walks)
{
    printf("%s: %u round trips, %u bytes, %u scans\n", what, bus.messages, bus.bytes, scans);
    assert(bus.messages == expected && bus.bytes == wire_bytes && scans == walks);
    bus.messages = bus.bytes = scans = 0;
}

static void panel_ports(zoib_patch *patch)
{
    struct zoib_observation obs;
    struct zoib_parameter param;
    for (unsigned key = 43; key <= 58; ++key) {
        focus = (struct zpatch_port){127, key, 0};
        assert(!zoib_patch_observe(patch, &obs));
        assert(obs.selected && obs.focus.page == 127 && obs.focus.key == key);
    }
    struct zoib_address cable = {.cable = 1, .first = {127,44,0}, .second = {127,58,0}};
    assert(!zoib_patch_read(patch, &cable, &param));
    assert(param.address.cable && param.address.second.key == 58);

    focus.key = 59;
    assert(zoib_patch_observe(patch, &obs) == ZOIB_EBADMSG);
    focus = (struct zpatch_port){0};
    unsigned before = bus.messages;
    cable.second.key = 59;
    assert(zoib_patch_read(patch, &cable, &param) == ZOIB_EINVAL);
    cable.second = (struct zoib_port){0,40,0};
    assert(zoib_patch_read(patch, &cable, &param) == ZOIB_EINVAL);
    cable.second = (struct zoib_port){127,44,128};
    assert(zoib_patch_read(patch, &cable, &param) == ZOIB_EINVAL);
    assert(bus.messages == before);
}

static void check_post_write_failure(zoib_patch *p, unsigned cable, zoib_result fault)
{
    struct zoib_address a = {.first = {1,15,2}, .second = {2,4,1}, .cable = cable};
    struct zoib_observation obs;
    unsigned before = writes;
    uint32_t next = 9;
    observation_fault = fault;
    observations_until_fault = 2;
    assert(zoib_patch_checked_set(p, &a, 8192, 10000, 40, 123, 10001, &next) == fault);
    assert(!observations_until_fault && writes == before + 1 && current == 8192 && next == 9);

    /* Reconcile before a new edit. The failed call already changed the value. */
    assert(!zoib_patch_observe(p, &obs) && obs.values == 8193);
    assert(!zoib_patch_checked_set(p, &a, 10000, 8192, obs.slot, obs.revision, obs.values, &next));
    assert(writes == before + 2 && current == 10000 && next == 10001);
}

int main(void)
{
    static const struct patch_ops provider = {.observe = observe_patch, .param = set_param};
    ops = &provider;
    bus = (struct loopback){ .dispatch = dispatch_patch, .clock_ms = 12345 };
    struct zoib_io io = loopback_io(&bus);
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
    panel_ports(p);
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
    fw_load_state = 0;
    for (unsigned cable = 0; cable <= 1; ++cable) {
        check_post_write_failure(p, cable, ZOIB_EIO);
        check_post_write_failure(p, cable, ZOIB_EREVISION);
    }
    zoib_patch_destroy(p);
    zoib_destroy(s);
}
