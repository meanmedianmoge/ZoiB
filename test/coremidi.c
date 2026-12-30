/* Exercise the real packet codec without a server or external ports. */
#include "macos/coremidi.c"
#include "wire/monitor.h"
#include "wire/powf.h"
#include "input.h"
#include <assert.h>
#include <mach/mach_time.h>
#include <stdatomic.h>

static void timed_input(void)
{
    int fds[2];
    assert(!pipe(fds));
    assert(dup2(fds[0], STDIN_FILENO) == STDIN_FILENO);
    close(fds[0]);
    char buf[INPUT_SIZE];
    unsigned n = 42;
    assert(input_read(buf, 5, &n) == ZOIB_ETIMEDOUT && n == 42);
    assert(write(fds[1], "quit\n", 5) == 5);
    close(fds[1]);
    assert(!input_read(buf, 100, &n) && n == 5 && !memcmp(buf, "quit\n", 5));
    assert(!input_read(buf, 100, &n) && n == 0);
}

static void packets(void)
{
    MIDIEventList events;
    assert(encode(&events, (uint8_t[]){0xbf, 63, 61}, 3));
    assert(events.numPackets == 1 && events.packet->wordCount == 1);
    assert(events.packet->words[0] == 0x20bf3f3d);
    assert(!encode(&events, (uint8_t[]){0xbf, 128, 61}, 3));
    assert(!encode(&events, (uint8_t[]){0xf0, 0x80, 0xf7}, 3));
    assert(!encode(&events, (uint8_t[]){0xf0, 1}, 2));

    struct connection m = {0};
    active = &m;
    generation = 2;
    input_events(2, &events);
    assert(!m.queue.used);
    /* Independent SysEx7 vector with a six-byte start and one-byte end. */
    const uint8_t example[] = { 0xf0, 0x7d, 0x5a, 0x32, 1, 2, 3, 4, 0xf7 };
    const UInt32 expected[] = { 0x30167d5a, 0x32010203, 0x30310400, 0 };
    assert(encode(&events, example, sizeof example));
    assert(events.packet->wordCount == 4);
    assert(!memcmp(events.packet->words, expected, sizeof expected));
    uint8_t wire[ZL_MAX_WIRE], copy[ZL_MAX_WIRE];
    for (unsigned size = 2; size <= sizeof wire; ++size) {
        wire[0] = 0xf0;
        for (unsigned i = 1; i < size - 1; ++i) wire[i] = i;
        wire[size - 1] = 0xf7;
        assert(encode(&events, wire, size));
        assert(events.numPackets == 1);
        input_events(1, &events);
        assert(!m.queue.used);
        m.queue.head = sizeof m.queue.bytes - 1;
        /* Fragment at every UMP boundary and read in different chunks. */
        for (unsigned i = 0; i < events.packet->wordCount; i += 2) {
            MIDIEventList part;
            MIDIEventPacket *packet = MIDIEventListInit(&part, kMIDIProtocol_1_0);
            assert(MIDIEventListAdd(&part, sizeof part, packet, 0, 2, events.packet->words + i));
            input_events(2, &part);
        }
        assert(m.queue.used == size);
        for (size_t offset = 0, n; offset < size; offset += n) {
            assert(receive(&m, copy + offset, 5, 1, &n) == ZOIB_OK);
            assert(n && n <= 5);
        }
        assert(!memcmp(wire, copy, size));
    }
    assert(!encode(&events, wire, sizeof wire + 1));
    size_t n = 99;
    assert(receive(&m, copy, 0, 1, &n) == ZOIB_EINVAL && n == 99);
    m.queue.used = sizeof m.queue.bytes - 1;
    input_events(2, &events);
    assert(m.queue.failed);
    active = NULL;
}

/* The fixture publishes only its own virtual endpoint IDs. Answer the first
 * ping, ignore the second for the timeout test, and record one panel CC. */
static atomic_int pings, turns;

static void unexpected_byte(unsigned byte)
{
    (void)byte;
    assert(0 && "expected a Z2 frame");
}

static int fixture(void)
{
    alarm(30);
    MIDIClientRef client;
    OSStatus rc = MIDIClientCreate(CFSTR("ZoiB tests"), NULL, NULL, &client);
    if (rc == kMIDINoConnection || rc == kMIDIServerStartErr) return 77;
    assert(!rc);
    MIDIEndpointRef src, dst;
    assert(!MIDISourceCreateWithProtocol(client, CFSTR("ZoiB test source"), kMIDIProtocol_1_0, &src));
    assert(!MIDIDestinationCreateWithProtocol(client, CFSTR("ZoiB test destination"), kMIDIProtocol_1_0,
        &dst, ^(const MIDIEventList *events, void *unused) {
            (void)unused;
            const MIDIEventPacket *packet = events->packet;
            for (unsigned i = 0; i < events->numPackets; ++i) {
                if (packet->wordCount == 1 && packet->words[0] == 0x20b13f3d) ++turns;
                static struct inbox q;
                enqueue(&q, packet);
                if (q.used && q.bytes[q.used - 1] == 0xf7) {
                    struct zl_rx rx = {0};
                    for (size_t j = 0; j < q.used; ++j)
                        assert(zl_rx_byte(&rx, q.bytes[j], unexpected_byte) == (j == q.used - 1));
                    uint8_t wire[ZL_MAX_WIRE];
                    unsigned n;
                    assert(!zl_body(rx.buf, rx.n, &n));
                    q.used = 0;
                    uint8_t reply[ZL_MAX_BODY] = { ZL_REPLY | rx.buf[0], rx.buf[1] };
                    unsigned size = 0;
                    if (rx.buf[0] == ZPOWF_SERVICE) {
                        assert(n == 3 && rx.buf[2] == ZPOWF_STATS);
                        reply[2 + 4] = 42; /* hits */
                        size = 2 + ZPOWF_REPLY;
                    } else {
                        assert(n == 8 && rx.buf[0] == ZMON_SERVICE && rx.buf[2] == ZMON_PROTO);
                        assert(rx.buf[3] == ZMON_PING && !memcmp(rx.buf + 4, "zoib", 4));
                        memcpy(reply + 2, "zoib", 4);
                        if (++pings == 1) size = 6;
                    }
                    if (size) {
                        assert(!zl_frame(wire, reply, size, &n));
                        MIDIEventList response;
                        assert(encode(&response, wire, n));
                        response.packet->timeStamp = mach_absolute_time();
                        assert(!MIDIReceivedEventList(src, &response));
                    }
                }
                packet = MIDIEventPacketNext(packet);
            }
        }));
    MIDIUniqueID in, out;
    assert(!MIDIObjectGetIntegerProperty(src, kMIDIPropertyUniqueID, &in));
    assert(!MIDIObjectGetIntegerProperty(dst, kMIDIPropertyUniqueID, &out));
    printf("%d %d\n", (int)in, (int)out);
    fflush(stdout);
    getchar();
    for (int i = 0; i < 100 && (!turns || pings < 2); ++i) delay_ms(NULL, 10);
    assert(!MIDIClientDispose(client));
    return turns == 1 && pings == 2 ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--fixture")) return fixture();
    const char *pair = "-2147483648,2147483647";
    MIDIUniqueID id;
    assert(parse_id(&pair, ',', &id) && id == INT32_MIN);
    assert(parse_id(&pair, 0, &id) && id == INT32_MAX);
    timed_input();
    packets();
    return 0;
}
