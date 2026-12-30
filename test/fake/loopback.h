/* One synchronous SDK request and reply through the real MIDI framing.
 * The test supplies the service handler and owns its clock and counters. */
#ifndef TEST_FAKE_LOOPBACK_H
#define TEST_FAKE_LOOPBACK_H

#include <assert.h>
#include <string.h>
#include "zoib.h"
#include "wire/zbytes.h"
#include "wire/zlink.h"

struct loopback {
    zoib_result (*dispatch)(unsigned service, uint8_t *payload, unsigned length, unsigned *size);
    uint64_t clock_ms;
    unsigned messages, bytes, length;
    uint8_t reply[ZL_MAX_WIRE];
};

static zoib_result loopback_send(void *ctx, const uint8_t *in, size_t n)
{
    struct loopback *bus = ctx;
    uint8_t body[ZL_MAX_PACKED];
    unsigned count, size;
    assert(!bus->length && n >= 5 && n <= ZL_MAX_WIRE);
    memcpy(body, in + 4, n - 5);
    assert(zl_body(body, n - 5, &count) == ZOIB_OK && count >= 3);
    zoib_result rc = bus->dispatch(body[0], body + 2, count - 2, &size);
    if (rc != ZOIB_OK) {
        body[0] |= ZL_ERROR;
        zput_le(body + 2, rc, 2);
        size = 2;
    }
    body[0] |= ZL_REPLY;
    assert(zl_frame(bus->reply, body, size + 2, &bus->length) == ZOIB_OK);
    bus->bytes += n + bus->length;
    ++bus->messages;
    return ZOIB_OK;
}

static zoib_result loopback_recv(void *ctx, uint8_t *out, size_t cap, unsigned ms, size_t *n)
{
    struct loopback *bus = ctx;
    (void)ms;
    assert(bus->length && bus->length <= cap);
    memcpy(out, bus->reply, bus->length);
    *n = bus->length;
    bus->length = 0;
    return ZOIB_OK;
}

static zoib_result loopback_now(void *ctx, uint64_t *ms)
{
    *ms = ((struct loopback *)ctx)->clock_ms;
    return ZOIB_OK;
}

static zoib_result loopback_delay(void *ctx, unsigned ms)
{
    ((struct loopback *)ctx)->clock_ms += ms;
    return ZOIB_OK;
}

static struct zoib_io loopback_io(struct loopback *bus)
{
    return (struct zoib_io){bus, loopback_send, loopback_recv, loopback_now, loopback_delay};
}
#endif
