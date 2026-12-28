/* CoreMIDI MIDI 1.0 event lists. The SDK sends panel CCs or a whole Z2
 * frame and consumes a byte stream of SysEx replies. */
#include "platform.h"
#include "stream.h"
#include "wire/zlink.h"
#include <CoreMIDI/CoreMIDI.h>
#include <errno.h>
#include <pthread.h>
#include <stdlib.h>

static zoib_result failure(const char *operation, OSStatus status)
{
    fprintf(stderr, "CoreMIDI: %s failed (%d)\n", operation, (int)status);
    return ZOIB_EIO;
}

static int online(MIDIEndpointRef port)
{
    SInt32 offline = 0;
    if (!port) return 0;
    /* Virtual endpoints have no parent device to inherit this property from. */
    OSStatus rc = MIDIObjectGetIntegerProperty(port, kMIDIPropertyOffline, &offline);
    return rc == kMIDIUnknownProperty || (!rc && !offline);
}

static zoib_result list(void)
{
    MIDIClientRef client;
    OSStatus rc = MIDIClientCreate(CFSTR("ZoiB list"), NULL, NULL, &client);
    if (rc) return failure("MIDIClientCreate", rc);
    zoib_result result = ZOIB_OK;
    for (int out = 0; out < 2 && !result; ++out) {
        ItemCount count = out ? MIDIGetNumberOfDestinations() : MIDIGetNumberOfSources();
        for (ItemCount i = 0; i < count; ++i) {
            MIDIEndpointRef port = out ? MIDIGetDestination(i) : MIDIGetSource(i);
            MIDIUniqueID id;
            if (!online(port) || MIDIObjectGetIntegerProperty(port, kMIDIPropertyUniqueID, &id) || !id)
                continue;
            CFStringRef name = NULL;
            char text[1024];
            MIDIObjectGetStringProperty(port, kMIDIPropertyDisplayName, &name);
            if (!name || !CFStringGetCString(name, text, sizeof text, kCFStringEncodingUTF8))
                strcpy(text, "(unnamed)");
            if (name) CFRelease(name);
            if (printf("%s\t%d\t%s\n", out ? "output" : "input", (int)id, text) < 0) {
                perror("stdout");
                result = ZOIB_EIO;
                break;
            }
        }
    }
    rc = MIDIClientDispose(client);
    return rc ? failure("MIDIClientDispose", rc) : result;
}

const struct midi_backend midi_backends[] = { { MIDI_DEFAULT, list }, {0} };

static int parse_id(const char **text, char separator, MIDIUniqueID *id)
{
    const char *s = *text;
    const char *digits = *s == '-' ? s + 1 : s;
    if (*digits < '0' || *digits > '9') return 0;
    char *end;
    long value = strtol(s, &end, 10);
    if (!value || value < INT32_MIN || value > INT32_MAX || *end != separator) return 0;
    *text = end + (separator != 0);
    *id = (MIDIUniqueID)value;
    return 1;
}

static MIDIEndpointRef endpoint(MIDIUniqueID id, MIDIObjectType expected)
{
    MIDIObjectRef ref;
    MIDIObjectType type;
    if (MIDIObjectFindByUniqueID(id, &ref, &type) || type != expected || !online(ref)) {
        fprintf(stderr, "CoreMIDI: no available %s with ID %d. Run midi list.\n",
                expected == kMIDIObjectType_Source ? "input" : "output", (int)id);
        return 0;
    }
    return ref;
}

static int encode(MIDIEventList *events, const uint8_t *data, size_t size)
{
    UInt32 words[2 * ((ZL_MAX_WIRE - 2 + 5) / 6)];
    unsigned count = 0;
    if (!data || size < 2 || size > ZL_MAX_WIRE) return 0;
    if (size == 3 && (data[0] & 0xf0) == 0xb0 && data[1] < 128 && data[2] < 128) {
        words[count++] = MIDI1UPControlChange(0, data[0] & 15, data[1], data[2]);
    } else {
        if (data[0] != 0xf0 || data[size - 1] != 0xf7) return 0;
        const uint8_t *end = data + size - 1;
        const uint8_t *p = data + 1;
        for (const uint8_t *b = p; b < end; ++b)
            if (*b >= 128) return 0;
        do {
            size_t n = end - p > 6 ? 6 : (size_t)(end - p);
            int last = p + n == end;
            MIDISysExStatus status = count ? (last ? kMIDISysExStatusEnd : kMIDISysExStatusContinue)
                                           : (last ? kMIDISysExStatusComplete : kMIDISysExStatusStart);
            MIDIMessage_64 msg = MIDI1UPSysExArray(0, status, p, p + n);
            words[count++] = msg.word0;
            words[count++] = msg.word1;
            p += n;
        } while (p < end);
    }
    MIDIEventPacket *packet = MIDIEventListInit(events, kMIDIProtocol_1_0);
    return MIDIEventListAdd(events, sizeof *events, packet, 0, count, words) != NULL;
}

struct inbox {
    uint8_t bytes[8192];
    size_t head, used;
    int failed;
};

/* CoreMIDI puts SysEx in separate packets. Restore the wire delimiters
 * only at message boundaries, even across multiple callbacks. */
static void enqueue(struct inbox *q, const MIDIEventPacket *packet)
{
    const UInt32 *words = packet->words;
    if (!packet->wordCount || words[0] >> 28 != kMIDIMessageTypeSysEx) return;
    for (unsigned i = 0; i + 1 < packet->wordCount; i += 2) {
        UInt32 a = words[i], b = words[i + 1];
        unsigned status = (a >> 20) & 15, n = (a >> 16) & 15;
        if (a >> 28 != kMIDIMessageTypeSysEx || status > kMIDISysExStatusEnd || n > 6) continue;
        uint8_t data[8] = { 0xf0, a >> 8, a, b >> 24, b >> 16, b >> 8, b };
        unsigned begin = status == kMIDISysExStatusContinue || status == kMIDISysExStatusEnd;
        unsigned end = 1 + n;
        if (status == kMIDISysExStatusComplete || status == kMIDISysExStatusEnd) data[end++] = 0xf7;
        if (end - begin > sizeof q->bytes - q->used) {
            q->failed = 1;
            return;
        }
        for (unsigned j = begin; j < end; ++j)
            q->bytes[(q->head + q->used++) % sizeof q->bytes] = data[j];
    }
}

struct connection {
    MIDIClientRef client;
    MIDIPortRef input, output;
    MIDIEndpointRef source, destination;
    struct inbox queue;
};

/* One session per CLI. A late callback owns only its generation number,
 * never a pointer to freed storage. No CoreMIDI calls under the lock. */
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t ready = PTHREAD_COND_INITIALIZER;
static struct connection *active;
static uint64_t generation;

static void input_events(uint64_t token, const MIDIEventList *events)
{
    pthread_mutex_lock(&lock);
    if (active && token == generation) {
        struct inbox *q = &active->queue;
        const MIDIEventPacket *packet = events->packet;
        for (UInt32 i = 0; i < events->numPackets && !q->failed; ++i) {
            enqueue(q, packet);
            packet = MIDIEventPacketNext(packet);
        }
        if (q->used || q->failed) pthread_cond_signal(&ready);
    }
    pthread_mutex_unlock(&lock);
}

static zoib_result receive(void *ctx, uint8_t *data, size_t capacity, unsigned timeout,
                           size_t *received)
{
    struct connection *m = ctx;
    struct inbox *q = &m->queue;
    if (!data || !capacity || !received) return ZOIB_EINVAL;
    uint64_t start, now;
    if (now_ms(&start)) return failure("clock", errno);
    pthread_mutex_lock(&lock);
    while (!q->used && !q->failed) {
        if (now_ms(&now)) {
            pthread_mutex_unlock(&lock);
            return failure("clock", errno);
        }
        if (now - start >= timeout) {
            pthread_mutex_unlock(&lock);
            if (!online(m->source) || !online(m->destination)) {
                fputs("CoreMIDI: device disconnected\n", stderr);
                return ZOIB_EIO;
            }
            return ZOIB_ETIMEDOUT;
        }
        unsigned left = timeout - (unsigned)(now - start);
        struct timespec wait = { left / 1000, (left % 1000) * 1000000 };
        int rc = pthread_cond_timedwait_relative_np(&ready, &lock, &wait);
        if (rc && rc != ETIMEDOUT) {
            pthread_mutex_unlock(&lock);
            return failure("receive wait", rc);
        }
    }
    if (q->failed) {
        pthread_mutex_unlock(&lock);
        fputs("CoreMIDI: input buffer overflow\n", stderr);
        return ZOIB_EIO;
    }
    size_t n = capacity < q->used ? capacity : q->used;
    for (size_t i = 0; i < n; ++i) data[i] = q->bytes[(q->head + i) % sizeof q->bytes];
    q->head = (q->head + n) % sizeof q->bytes;
    q->used -= n;
    pthread_mutex_unlock(&lock);
    *received = n;
    return ZOIB_OK;
}

static zoib_result send_event(void *ctx, const uint8_t *data, size_t size)
{
    struct connection *m = ctx;
    MIDIEventList events;
    if (!encode(&events, data, size)) return ZOIB_EINVAL;
    OSStatus rc = MIDISendEventList(m->output, m->destination, &events);
    return rc ? failure("MIDISendEventList", rc) : ZOIB_OK;
}

static zoib_result close_midi(void *ctx)
{
    struct connection *m = ctx;
    pthread_mutex_lock(&lock);
    if (active == m) active = NULL;
    pthread_mutex_unlock(&lock);
    /* Disposing the client closes its ports and disconnects its sources. */
    OSStatus rc = m->client ? MIDIClientDispose(m->client) : 0;
    free(m);
    return rc ? failure("MIDIClientDispose", rc) : ZOIB_OK;
}

zoib_result midi_open(struct midi *stream, const char *path, int verbose)
{
    const char prefix[] = MIDI_DEFAULT ":";
    MIDIUniqueID in, out;
    const char *s = path && !strncmp(path, prefix, sizeof prefix - 1) ? path + sizeof prefix - 1 : "";
    if (!parse_id(&s, ',', &in) || !parse_id(&s, 0, &out)) {
        fputs("error: choose --dev " MIDI_FORMAT " using midi list\n", stderr);
        return ZOIB_EINVAL;
    }
    struct connection *m = calloc(1, sizeof *m);
    if (!m) {
        perror("CoreMIDI");
        return ZOIB_ENOMEM;
    }
    pthread_mutex_lock(&lock);
    if (active) {
        pthread_mutex_unlock(&lock);
        free(m);
        fputs("CoreMIDI: session already open\n", stderr);
        return ZOIB_EBUSY;
    }
    active = m;
    uint64_t token = ++generation;
    pthread_mutex_unlock(&lock);

    OSStatus rc = MIDIClientCreate(CFSTR("ZoiB"), NULL, NULL, &m->client);
    if (!rc) {
        m->source = endpoint(in, kMIDIObjectType_Source);
        m->destination = endpoint(out, kMIDIObjectType_Destination);
        if (!m->source || !m->destination) {
            close_midi(m);
            return ZOIB_ENOENT;
        }
        rc = MIDIInputPortCreateWithProtocol(m->client, CFSTR("ZoiB input"), kMIDIProtocol_1_0,
            &m->input, ^(const MIDIEventList *events, void *source) {
                (void)source;
                input_events(token, events);
            });
    }
    if (!rc) rc = MIDIOutputPortCreate(m->client, CFSTR("ZoiB output"), &m->output);
    if (!rc) rc = MIDIPortConnectSource(m->input, m->source, NULL);
    if (rc) {
        close_midi(m);
        return failure("open", rc);
    }
    if (verbose) fprintf(stderr, "MIDI: %s\n", path);
    *stream = (struct midi){ { .context = m, .send = send_event, .receive = receive }, close_midi };
    return ZOIB_OK;
}
