/* Exercise the registered SDMIDI v2 handler and its real SDFS v1 client.
 * Only the card, MIDI transport and stock inflater are simulated. */
#include <stdio.h>
#include "test.h"
#include "fake/sdfs.h"
#include "fake/transfer.h"
#include "service.h"
#include "wire/zbytes.h"
#include "zpackage.h"
#include "fake/loopback.h"

extern const struct zoib_SDFS_v1 *zsd_backend;
extern const struct zoib_MIDI_v2 *zsd_midi;
static zoib_midi_handler sd_command;

static zoib_result subscribe(unsigned service, zoib_midi_handler handler)
{
    assert(service == ZSD_SERVICE && handler && !sd_command);
    sd_command = handler;
    return ZOIB_OK;
}

static uint8_t msg[ZL_MAX_PAYLOAD];
static unsigned reply;
static uint8_t bytes[FAKE_SDFS_BYTES];

static void setup(void *udata)
{
    (void)udata;
    static const struct zoib_MIDI_v2 midi = { .subscribe = subscribe };
    memset(&fake_sdfs, 0, sizeof fake_sdfs);
    zsd_test_reset_service();
    zsd_backend = &fake_sdfs_api;
    zsd_midi = &midi;
    sd_command = NULL;
    assert(zoib_init(NULL) == ZOIB_OK && sd_command);
    memset(msg, 0, sizeof msg);
    reply = 0;
    for (unsigned i = 0; i < sizeof bytes; ++i) bytes[i] = (uint8_t)(i * 7 + i / 256);
}

/* Send [ZSD_PROTO, op, args] to the service. The reply replaces msg. */
static zoib_result send_request(unsigned op, const uint8_t *args, unsigned n)
{
    msg[0] = ZSD_PROTO;
    msg[1] = (uint8_t)op;
    assert(n <= sizeof msg - 2);
    if (n) memcpy(msg + 2, args, n);
    reply = ~0u;
    return sd_command(msg, n + 2, &reply);
}

static zoib_result open_file(unsigned op, const char *name)
{
    return send_request(op, (const uint8_t *)name, strlen(name));
}

static zoib_result list(unsigned first)
{
    uint8_t a[2];
    zput_le(a, first, 2);
    return send_request(ZSD_LIST, a, sizeof a);
}

static zoib_result status(unsigned ticket)
{
    uint8_t a[4];
    zput_le(a, ticket, 4);
    return send_request(ZSD_STATUS, a, sizeof a);
}

static zoib_result close_file(unsigned fd)
{
    uint8_t a[4];
    zput_le(a, fd, 4);
    return send_request(ZSD_CLOSE, a, sizeof a);
}

static zoib_result commit(unsigned id)
{
    uint8_t a[4];
    zput_le(a, id, 4);
    return send_request(ZSD_COMMIT, a, sizeof a);
}

static zoib_result seek(unsigned fd, unsigned offset)
{
    uint8_t a[8];
    zput_le(zput_le(a, fd, 4), offset, 4);
    return send_request(ZSD_SEEK, a, sizeof a);
}

static zoib_result read_at(unsigned fd, unsigned offset, unsigned n)
{
    uint8_t a[10];
    zput_le(zput_le(zput_le(a, fd, 4), offset, 4), n, 2);
    return send_request(ZSD_READ, a, sizeof a);
}

static zoib_result fetch(unsigned id, unsigned offset)
{
    uint8_t a[6];
    zput_le(zput_le(a, id, 4), offset, 2);
    return send_request(ZSD_FETCH, a, sizeof a);
}

static zoib_result begin(unsigned fd, unsigned offset, unsigned raw, unsigned encoded, unsigned sum)
{
    uint8_t a[16];
    zput_le(zput_le(zput_le(zput_le(zput_le(a, fd, 4), offset, 4), raw, 2), encoded, 2), sum, 4);
    return send_request(ZSD_WRITE_BEGIN, a, sizeof a);
}

static zoib_result data(unsigned id, unsigned offset, const uint8_t *p, unsigned n)
{
    uint8_t a[6 + ZSD_FRAGMENT];
    memcpy(zput_le(zput_le(a, id, 4), offset, 2), p, n);
    return send_request(ZSD_DATA, a, 6 + n);
}

static unsigned word(unsigned at, unsigned n) { return zget_le(msg + at, n); }

/* The reply is [PENDING][ticket]. */
static enum greatest_test_res queued(unsigned *ticket)
{
    ASSERT_EQ(5u, reply);
    ASSERT_EQ(ZSD_PENDING, msg[0]);
    *ticket = word(1, 4);
    ASSERT(*ticket);
    PASS();
}

/* STATUS until the job is done; the reply is [DONE][result...]. */
static enum greatest_test_res complete(unsigned ticket)
{
    unsigned polls = 0;
    do {
        ASSERT(++polls <= 8);
        ASSERT_RC(ZOIB_OK, status(ticket));
        ASSERT(reply >= 1);
    } while (msg[0] == ZSD_PENDING && word(1, 4) == ticket);
    ASSERT_EQ(ZSD_DONE, msg[0]);
    PASS();
}

/* Open name to completion and return its fd. */
static enum greatest_test_res opened(unsigned op, const char *name, unsigned *fd)
{
    ASSERT_RC(ZOIB_OK, open_file(op, name));
    CHECK_CALL(queued(fd));
    CHECK_CALL(complete(*fd));
    ASSERT_EQ(9u, reply);
    ASSERT_EQ(*fd, word(1, 4));
    PASS();
}

/* A file in /ZOIB with the first size test bytes. */
static void add_file(const char *name, unsigned size)
{
    fake_sdfs_add(name)->size = size;
    memcpy(fake_sdfs.data, bytes, size);
}

/* Upload p in fragments as transfer id. */
static enum greatest_test_res upload(unsigned id, const uint8_t *p, unsigned n)
{
    for (unsigned at = 0; at < n; at += ZSD_FRAGMENT) {
        unsigned k = n - at < ZSD_FRAGMENT ? n - at : ZSD_FRAGMENT;
        ASSERT_RC(ZOIB_OK, data(id, at, p + at, k));
        ASSERT_EQ(0u, reply);
    }
    PASS();
}

/* Requests */

TEST empty_oversized_or_opless_requests_are_invalid(void)
{
    msg[0] = ZSD_PROTO;
    ASSERT_RC(ZOIB_EINVAL, sd_command(msg, 0, &reply));
    ASSERT_RC(ZOIB_EINVAL, sd_command(msg, ZL_MAX_PAYLOAD + 1, &reply));
    ASSERT_RC(ZOIB_EINVAL, sd_command(msg, 1, &reply));
    PASS();
}

TEST wrong_version_is_reported_without_op(void)
{
    msg[0] = ZSD_PROTO - 1;
    ASSERT_RC(ZOIB_EVERSION, sd_command(msg, 1, &reply));
    msg[0] = ZSD_PROTO + 1;
    msg[1] = ZSD_LIST;
    ASSERT_RC(ZOIB_EVERSION, sd_command(msg, 4, &reply));
    PASS();
}

TEST unknown_op_is_not_supported(void)
{
    ASSERT_RC(ZOIB_ENOTSUP, send_request(0, 0, 0));
    ASSERT_RC(ZOIB_ENOTSUP, send_request(ZSD_REMOVE + 1, 0, 0));
    PASS();
}

/* Each op with one byte too few and one too many, before any state check. */
TEST wrong_argument_lengths_are_invalid(void)
{
    static const struct { unsigned op, n; } exact[] = {
        { ZSD_LIST, 2 }, { ZSD_CLOSE, 4 }, { ZSD_COMMIT, 4 }, { ZSD_STATUS, 4 },
        { ZSD_SEEK, 8 }, { ZSD_READ, 10 }, { ZSD_FETCH, 6 }, { ZSD_WRITE_BEGIN, 16 },
    };
    uint8_t a[ZL_MAX_PAYLOAD] = { 0 };
    for (unsigned i = 0; i < sizeof exact / sizeof exact[0]; ++i) {
        ASSERT_RC(ZOIB_EINVAL, send_request(exact[i].op, a, exact[i].n - 1));
        ASSERT_RC(ZOIB_EINVAL, send_request(exact[i].op, a, exact[i].n + 1));
    }
    ASSERT_RC(ZOIB_EINVAL, send_request(ZSD_DATA, a, 6));
    ASSERT_RC(ZOIB_EINVAL, send_request(ZSD_DATA, a, 6 + ZSD_FRAGMENT + 1));
    ASSERT_RC(ZOIB_EINVAL, send_request(ZSD_OPEN_R, a, 0));
    ASSERT_RC(ZOIB_EINVAL, send_request(ZSD_OPEN_X, a, ZSD_NAME_SIZE));
    ASSERT_EQ(0, fake_sdfs.lists);
    ASSERT_EQ(0, fake_sdfs.files);
    PASS();
}

TEST names_are_normalized_and_limited_to_short_names(void)
{
    static const char *const invalid[] = {
        ".HIDDEN", "TRAIL ", "A/B", "A:B", "A*", "TAB\t", "A..B", "A.", "LONGSTEM9.X", "A.LONG"
    };
    for (unsigned i = 0; i < sizeof invalid / sizeof invalid[0]; ++i)
        ASSERT_RC(ZOIB_EINVAL, open_file(ZSD_OPEN_R, invalid[i]));
    ASSERT_RC(ZOIB_EINVAL, send_request(ZSD_OPEN_W, (const uint8_t *)"A\0B", 3));
    ASSERT_EQ(0, fake_sdfs.files);
    unsigned fd;
    add_file("AB-CD_12.ZPK", 1);
    CHECK_CALL(opened(ZSD_OPEN_R, "ab-cd_12.zpk", &fd));
    ASSERT_EQ(1, fake_sdfs.files);
    PASS();
}

/* v2 returns [DONE, scanned] and zero or more [size, length, name] records.
 * The next index advances by scanned even when a name cannot be represented. */
static enum greatest_test_res page(unsigned first, unsigned scanned)
{
    unsigned ticket;
    ASSERT_RC(ZOIB_OK, list(first));
    CHECK_CALL(queued(&ticket));
    CHECK_CALL(complete(ticket));
    ASSERT(reply >= 2 && reply <= ZL_MAX_PAYLOAD);
    ASSERT_EQ(scanned, msg[1]);
    PASS();
}

TEST list_pages_through_the_directory(void)
{
    char name[ZSD_NAME_SIZE];
    for (unsigned i = 0; i < 12; ++i) {
        snprintf(name, sizeof name, "F%02u.ZIR", i);
        add_file(name, i);
    }
    CHECK_CALL(page(0, 5));
    ASSERT_EQ(2u + 5 * (5 + 7), reply);
    ASSERT_EQ(0u, word(2, 4));
    ASSERT_EQ(7, msg[6]);
    ASSERT_MEM_EQ("F00.ZIR", msg + 7, 7);
    CHECK_CALL(page(5, 5));
    ASSERT_EQ(5u, word(2, 4));
    ASSERT_MEM_EQ("F05.ZIR", msg + 7, 7);
    CHECK_CALL(page(10, 2));
    ASSERT_MEM_EQ("F11.ZIR", msg + 7 + 12, 7);
    PASS();
}

TEST full_last_page_ends_on_the_next(void)
{
    for (unsigned i = 0; i < ZSD_PAGE; ++i) {
        char name[] = "ABCDEFG0.ZPK";
        name[7] += i;
        add_file(name, 0);
    }
    CHECK_CALL(page(0, ZSD_PAGE));
    ASSERT_EQ(2u + ZSD_PAGE * (5 + 12), reply);
    CHECK_CALL(page(ZSD_PAGE, 0));
    ASSERT_EQ(2u, reply);
    PASS();
}

TEST list_counts_skipped_names(void)
{
    add_file("BAD~1.BIN", 20);
    add_file("nam.zpk", 10);
    add_file("BAD~2.BIN", 42);
    CHECK_CALL(page(0, 3));
    ASSERT_EQ(14u, reply);
    ASSERT_EQ(10u, word(2, 4));
    ASSERT_EQ(7, msg[6]);
    ASSERT_MEM_EQ("NAM.ZPK", msg + 7, 7);
    PASS();
}

/* Reading */

TEST open_returns_ticket_as_fd_and_size(void)
{
    unsigned fd;
    add_file("A.BIN", 200);
    CHECK_CALL(opened(ZSD_OPEN_R, "A.BIN", &fd));
    ASSERT_EQ(200u, word(5, 4));
    ASSERT_STR_EQ("A.BIN", fake_sdfs.file->name);
    ASSERT_EQ(ZSD_FS_READ, fake_sdfs.mode);
    PASS();
}

TEST read_fetches_fragments_in_order(void)
{
    unsigned fd, id;
    uint8_t got[200];
    add_file("A.BIN", sizeof got);
    CHECK_CALL(opened(ZSD_OPEN_R, "A.BIN", &fd));
    ASSERT_RC(ZOIB_OK, read_at(fd, 0, sizeof got));
    CHECK_CALL(queued(&id));
    CHECK_CALL(complete(id));
    ASSERT_EQ(11u, reply);
    ASSERT_EQ(id, word(1, 4));
    ASSERT_EQ(sizeof got, word(5, 2));
    ASSERT_EQ(adler32(1, bytes, sizeof got), word(7, 4));
    for (unsigned at = 0; at < sizeof got; at += reply) {
        ASSERT_RC(ZOIB_OK, fetch(id, at));
        ASSERT_EQ(at + ZSD_FRAGMENT < sizeof got ? ZSD_FRAGMENT : sizeof got - at, reply);
        memcpy(got + at, msg, reply);
    }
    ASSERT_MEM_EQ(bytes, got, sizeof got);
    ASSERT_RC(ZOIB_ETICKET, fetch(id, sizeof got));
    PASS();
}

TEST read_continues_at_the_position(void)
{
    unsigned fd, id;
    add_file("A.BIN", 100);
    CHECK_CALL(opened(ZSD_OPEN_R, "A.BIN", &fd));
    ASSERT_RC(ZOIB_EINVAL, read_at(fd, 50, 10));
    ASSERT_RC(ZOIB_OK, seek(fd, 50));
    ASSERT_RC(ZOIB_OK, read_at(fd, 50, 80));
    CHECK_CALL(queued(&id));
    CHECK_CALL(complete(id));
    ASSERT_EQ(50u, word(5, 2));
    ASSERT_RC(ZOIB_OK, fetch(id, 0));
    ASSERT_MEM_EQ(bytes + 50, msg, 50);
    PASS();
}

TEST read_of_zero_or_more_than_a_chunk_is_invalid(void)
{
    unsigned fd;
    add_file("A.BIN", 100);
    CHECK_CALL(opened(ZSD_OPEN_R, "A.BIN", &fd));
    ASSERT_RC(ZOIB_EINVAL, read_at(fd, 0, 0));
    ASSERT_RC(ZOIB_EINVAL, read_at(fd, 0, ZSD_CHUNK + 1));
    ASSERT_RC(ZOIB_EINVAL, seek(fd, 101));
    PASS();
}

TEST fetch_at_wrong_offset_is_invalid(void)
{
    unsigned fd, id;
    add_file("A.BIN", 100);
    CHECK_CALL(opened(ZSD_OPEN_R, "A.BIN", &fd));
    ASSERT_RC(ZOIB_OK, read_at(fd, 0, 100));
    CHECK_CALL(queued(&id));
    CHECK_CALL(complete(id));
    ASSERT_RC(ZOIB_EINVAL, fetch(id, 1));
    ASSERT_RC(ZOIB_OK, fetch(id, 0));
    ASSERT_RC(ZOIB_EINVAL, fetch(id, 0));
    PASS();
}

TEST close_ends_the_fd(void)
{
    unsigned fd, ticket;
    add_file("A.BIN", 100);
    CHECK_CALL(opened(ZSD_OPEN_R, "A.BIN", &fd));
    ASSERT_RC(ZOIB_OK, close_file(fd));
    CHECK_CALL(queued(&ticket));
    CHECK_CALL(complete(ticket));
    ASSERT_EQ(1u, reply);
    ASSERT(!fake_sdfs.file);
    ASSERT_RC(ZOIB_ETICKET, read_at(fd, 0, 10));
    ASSERT_RC(ZOIB_ETICKET, close_file(fd));
    PASS();
}

TEST close_during_fetch_is_accepted(void)
{
    unsigned fd, id, ticket;
    add_file("A.BIN", 100);
    CHECK_CALL(opened(ZSD_OPEN_R, "A.BIN", &fd));
    ASSERT_RC(ZOIB_OK, read_at(fd, 0, 100));
    CHECK_CALL(queued(&id));
    CHECK_CALL(complete(id));
    ASSERT_RC(ZOIB_EBUSY, seek(fd, 0));
    ASSERT_RC(ZOIB_OK, close_file(fd));
    CHECK_CALL(queued(&ticket));
    CHECK_CALL(complete(ticket));
    ASSERT_RC(ZOIB_ETICKET, fetch(id, 0));
    PASS();
}

/* Writing */

TEST raw_upload_is_written_on_commit(void)
{
    unsigned fd, id, ticket;
    CHECK_CALL(opened(ZSD_OPEN_X, "NEW.BIN", &fd));
    ASSERT_EQ(0u, word(5, 4));
    ASSERT_RC(ZOIB_OK, begin(fd, 0, 100, 100, adler32(1, bytes, 100)));
    ASSERT_EQ(4u, reply);
    id = word(0, 4);
    CHECK_CALL(upload(id, bytes, 100));
    ASSERT_RC(ZOIB_OK, commit(id));
    CHECK_CALL(queued(&ticket));
    ASSERT_EQ(id, ticket);
    CHECK_CALL(complete(ticket));
    ASSERT_EQ(3u, reply);
    ASSERT_EQ(100u, word(1, 2));
    ASSERT_EQ(100u, fake_sdfs_find("NEW.BIN")->size);
    ASSERT_MEM_EQ(bytes, fake_sdfs.data, 100);
    PASS();
}

TEST compressed_upload_is_inflated(void)
{
    unsigned fd, id, ticket;
    uint8_t raw[1000], packed[1100];
    uLongf n = sizeof packed;
    for (unsigned i = 0; i < sizeof raw; ++i) raw[i] = (uint8_t)(i % 10);
    ASSERT_EQ(Z_OK, compress(packed, &n, raw, sizeof raw));
    ASSERT(n < sizeof raw);
    CHECK_CALL(opened(ZSD_OPEN_W, "NEW.BIN", &fd));
    ASSERT_RC(ZOIB_OK, begin(fd, 0, sizeof raw, n, adler32(1, raw, sizeof raw)));
    id = word(0, 4);
    CHECK_CALL(upload(id, packed, n));
    ASSERT_RC(ZOIB_OK, commit(id));
    CHECK_CALL(queued(&ticket));
    CHECK_CALL(complete(ticket));
    ASSERT_EQ(sizeof raw, word(1, 2));
    ASSERT_MEM_EQ(raw, fake_sdfs.data, sizeof raw);
    PASS();
}

TEST upload_with_wrong_checksum_writes_nothing(void)
{
    unsigned fd, id, ticket;
    CHECK_CALL(opened(ZSD_OPEN_W, "NEW.BIN", &fd));
    ASSERT_RC(ZOIB_OK, begin(fd, 0, 100, 100, adler32(1, bytes, 100) + 1));
    id = word(0, 4);
    CHECK_CALL(upload(id, bytes, 100));
    ASSERT_RC(ZOIB_OK, commit(id));
    CHECK_CALL(queued(&ticket));
    ASSERT_RC(ZOIB_EINTEGRITY, status(ticket));
    ASSERT_EQ(0u, fake_sdfs_find("NEW.BIN")->size);
    ASSERT_RC(ZOIB_ETICKET, status(ticket));
    PASS();
}

TEST data_out_of_order_is_invalid(void)
{
    unsigned fd, id;
    CHECK_CALL(opened(ZSD_OPEN_W, "NEW.BIN", &fd));
    ASSERT_RC(ZOIB_OK, begin(fd, 0, 100, 100, 0));
    id = word(0, 4);
    ASSERT_RC(ZOIB_EINVAL, data(id, 10, bytes, 10));
    ASSERT_RC(ZOIB_EINVAL, commit(id));
    ASSERT_RC(ZOIB_OK, data(id, 0, bytes, 60));
    ASSERT_RC(ZOIB_EINVAL, data(id, 60, bytes, 41));
    ASSERT_RC(ZOIB_ETICKET, data(id + 1, 60, bytes, 40));
    PASS();
}

TEST begin_needs_a_writable_fd_at_its_position(void)
{
    unsigned fd, ticket;
    add_file("A.BIN", 10);
    CHECK_CALL(opened(ZSD_OPEN_R, "A.BIN", &fd));
    ASSERT_RC(ZOIB_EINVAL, begin(fd, 0, 10, 10, 0));
    ASSERT_RC(ZOIB_OK, close_file(fd));
    CHECK_CALL(queued(&ticket));
    CHECK_CALL(complete(ticket));
    CHECK_CALL(opened(ZSD_OPEN_W, "NEW.BIN", &fd));
    ASSERT_RC(ZOIB_EINVAL, seek(fd, 0));
    ASSERT_RC(ZOIB_EINVAL, begin(fd, 1, 10, 10, 0));
    ASSERT_RC(ZOIB_EINVAL, begin(fd, 0, 10, 11, 0));
    ASSERT_RC(ZOIB_EINVAL, begin(fd, 0, 10, 0, 0));
    ASSERT_RC(ZOIB_EINVAL, begin(fd, 0, ZSD_CHUNK + 1, 10, 0));
    PASS();
}

TEST failed_write_refuses_more_writes(void)
{
    unsigned fd, id, ticket;
    CHECK_CALL(opened(ZSD_OPEN_W, "NEW.BIN", &fd));
    ASSERT_RC(ZOIB_OK, begin(fd, 0, 10, 10, adler32(1, bytes, 10)));
    id = word(0, 4);
    CHECK_CALL(upload(id, bytes, 10));
    ASSERT_RC(ZOIB_OK, commit(id));
    CHECK_CALL(queued(&ticket));
    fake_sdfs.poll_rc = ZOIB_EIO;
    ASSERT_RC(ZOIB_OK, status(ticket));  /* decoded, write started */
    ASSERT_RC(ZOIB_EIO, status(ticket));
    ASSERT_RC(ZOIB_ESTALE, begin(fd, 0, 10, 10, 0));
    PASS();
}

/* Tickets */

TEST status_needs_the_current_ticket(void)
{
    unsigned fd, ticket;
    add_file("A.BIN", 10);
    ASSERT_RC(ZOIB_ETICKET, status(0));
    CHECK_CALL(opened(ZSD_OPEN_R, "A.BIN", &fd));
    ASSERT_RC(ZOIB_ETICKET, status(fd));
    ASSERT_RC(ZOIB_OK, close_file(fd));
    CHECK_CALL(queued(&ticket));
    ASSERT_RC(ZOIB_ETICKET, status(fd));
    ASSERT_RC(ZOIB_ETICKET, status(0));
    CHECK_CALL(complete(ticket));
    PASS();
}

TEST file_requests_need_the_open_fd(void)
{
    unsigned fd;
    add_file("A.BIN", 10);
    CHECK_CALL(opened(ZSD_OPEN_R, "A.BIN", &fd));
    ASSERT_RC(ZOIB_ETICKET, read_at(fd + 1, 0, 10));
    ASSERT_RC(ZOIB_ETICKET, seek(fd + 1, 0));
    ASSERT_RC(ZOIB_ETICKET, close_file(fd + 1));
    ASSERT_RC(ZOIB_ETICKET, begin(fd + 1, 0, 10, 10, 0));
    PASS();
}

TEST one_job_and_one_open_file_at_a_time(void)
{
    unsigned ticket, fd;
    add_file("A.BIN", 10);
    fake_sdfs.pending = 1;
    ASSERT_RC(ZOIB_OK, list(0));
    CHECK_CALL(queued(&ticket));
    ASSERT_RC(ZOIB_EBUSY, open_file(ZSD_OPEN_R, "A.BIN"));
    ASSERT_RC(ZOIB_EBUSY, list(0));
    ASSERT_RC(ZOIB_OK, status(ticket));
    ASSERT_EQ(ZSD_PENDING, msg[0]);
    ASSERT_EQ(ticket, word(1, 4));
    CHECK_CALL(complete(ticket));
    CHECK_CALL(opened(ZSD_OPEN_R, "A.BIN", &fd));
    ASSERT_RC(ZOIB_EBUSY, open_file(ZSD_OPEN_R, "A.BIN"));
    ASSERT_RC(ZOIB_EBUSY, list(0));
    PASS();
}

TEST tickets_are_not_reused(void)
{
    unsigned fd, second, ticket;
    add_file("A.BIN", 10);
    CHECK_CALL(opened(ZSD_OPEN_R, "A.BIN", &fd));
    ASSERT_RC(ZOIB_OK, close_file(fd));
    CHECK_CALL(queued(&ticket));
    CHECK_CALL(complete(ticket));
    CHECK_CALL(opened(ZSD_OPEN_R, "A.BIN", &second));
    ASSERT(second > ticket && ticket > fd);
    PASS();
}

TEST quarantine_stops_the_service(void)
{
    unsigned ticket;
    add_file("A.BIN", 10);
    ASSERT_RC(ZOIB_OK, open_file(ZSD_OPEN_R, "A.BIN"));
    CHECK_CALL(queued(&ticket));
    fake_sdfs.poll_rc = ZOIB_EQUARANTINED;
    ASSERT_RC(ZOIB_EQUARANTINED, status(ticket));
    int files = fake_sdfs.files;
    ASSERT_RC(ZOIB_EQUARANTINED, list(0));
    ASSERT_RC(ZOIB_EQUARANTINED, open_file(ZSD_OPEN_R, "A.BIN"));
    ASSERT_RC(ZOIB_EINVAL, send_request(ZSD_LIST, 0, 0));  /* arguments first */
    ASSERT_EQ(files, fake_sdfs.files);
    ASSERT_EQ(0, fake_sdfs.lists);
    PASS();
}

/* Send SDK requests through the same framed MIDI path used by the Librarian. */
static zoib_session *session;
static zoib_sd *card;
static struct loopback bus;

static zoib_result dispatch_sd(unsigned service, uint8_t *payload, unsigned length, unsigned *size)
{
    assert(service == ZSD_SERVICE && payload[0] == 2);
    return sd_command(payload, length, size);
}

static void sdk_setup(void *ctx)
{
    setup(ctx);
    bus = (struct loopback){ .dispatch = dispatch_sd };
    struct zoib_io io = loopback_io(&bus);
    assert(zoib_create(&io, 100, 1, &session) == ZOIB_OK);
    assert(zoib_sd_create(session, &card) == ZOIB_OK);
}

static void sdk_teardown(void *ctx)
{
    (void)ctx;
    zoib_sd_destroy(card);
    zoib_destroy(session);
}

TEST sdk_package_create_replace_and_verify(void)
{
    uint8_t got[2 * ZSD_CHUNK + 31];
    size_t moved;
    fake_sdfs.pending = 2;
    ASSERT_RC(ZOIB_OK, zoib_sd_put(card, "nam.zpk", bytes, sizeof got, 0, &moved));
    ASSERT_EQ(sizeof got, moved);
    ASSERT(!fake_sdfs.owner);
    ASSERT_RC(ZOIB_EEXIST, zoib_sd_put(card, "NAM.ZPK", bytes, 64, 0, &moved));
    ASSERT_EQ(0u, moved);
    ASSERT_RC(ZOIB_OK, zoib_sd_get(card, "NAM.ZPK", got, sizeof got, &moved));
    ASSERT_EQ(sizeof got, moved);
    ASSERT_MEM_EQ(bytes, got, sizeof got);
    ASSERT_RC(ZOIB_OK, zoib_sd_put(card, "NAM.ZPK", bytes + 1, 64, 1, &moved));
    ASSERT_EQ(64u, moved);
    ASSERT_RC(ZOIB_OK, zoib_sd_get(card, "nam.zpk", got, sizeof got, &moved));
    ASSERT_EQ(64u, moved);
    ASSERT_MEM_EQ(bytes + 1, got, 64);
    ASSERT(!fake_sdfs.owner);
    PASS();
}

TEST sdk_releases_card_after_short_buffer(void)
{
    size_t moved;
    uint8_t got[128];
    add_file("A.ZPK", sizeof got);
    ASSERT_RC(ZOIB_ELIMIT, zoib_sd_get(card, "A.ZPK", got, sizeof got - 1, &moved));
    ASSERT_EQ(0u, moved);
    ASSERT(!fake_sdfs.owner);
    ASSERT_RC(ZOIB_OK, zoib_sd_get(card, "A.ZPK", got, sizeof got, &moved));
    ASSERT_EQ(sizeof got, moved);
    ASSERT_MEM_EQ(bytes, got, sizeof got);
    PASS();
}

static zoib_result visit(void *ctx, const struct zoib_file *file)
{
    struct zoib_file *found = ctx;
    if (found->name.text[0]) return ZOIB_EINVAL;
    *found = *file;
    return ZOIB_OK;
}

TEST sdk_listing_advances_past_a_filtered_page(void)
{
    struct zoib_file found = {0};
    for (unsigned i = 0; i < ZSD_PAGE; ++i) {
        char name[] = "A~1.ZPK";
        name[2] += i;
        add_file(name, 0);
    }
    add_file("conv.zpk", 30);
    ASSERT_RC(ZOIB_OK, zoib_sd_list(card, visit, &found));
    ASSERT_EQ(2, fake_sdfs.lists);
    ASSERT_STR_EQ("CONV.ZPK", found.name.text);
    ASSERT_EQ(30u, found.size);
    PASS();
}

TEST sdk_busy_card_can_be_retried(void)
{
    struct zoib_file file;
    add_file("IQ.ZPK", 10);
    fake_sdfs.start_rc = ZOIB_EBUSY;
    ASSERT_RC(ZOIB_EBUSY, zoib_sd_stat(card, "IQ.ZPK", &file));
    ASSERT_EQ(0, fake_sdfs.polls);
    fake_sdfs.start_rc = ZOIB_OK;
    ASSERT_RC(ZOIB_OK, zoib_sd_stat(card, "IQ.ZPK", &file));
    ASSERT_EQ(10u, file.size);
    PASS();
}

TEST sdk_remove_one_file(void)
{
    add_file("TEST.ZIR", 17);
    add_file("OTHER.ZIR", 12);
    ASSERT_RC(ZOIB_EINVAL, zoib_sd_remove(card, NULL));
    ASSERT_RC(ZOIB_EINVAL, zoib_sd_remove(card, "../TEST.ZIR"));
    ASSERT_RC(ZOIB_EINVAL, zoib_sd_remove(card, "*.ZIR"));
    ASSERT_EQ(0u, bus.messages);
    unsigned fd;
    CHECK_CALL(opened(ZSD_OPEN_R, "OTHER.ZIR", &fd));
    ASSERT_RC(ZOIB_EBUSY, zoib_sd_remove(card, "TEST.ZIR"));
    ASSERT(fake_sdfs_find("TEST.ZIR"));
    ASSERT_RC(ZOIB_OK, close_file(fd));
    unsigned ticket;
    CHECK_CALL(queued(&ticket));
    CHECK_CALL(complete(ticket));
    fake_sdfs.pending = 2;
    ASSERT_RC(ZOIB_OK, zoib_sd_remove(card, "test.zir"));
    ASSERT_FALSE(fake_sdfs_find("TEST.ZIR"));
    ASSERT_FALSE(fake_sdfs.owner);
    ASSERT_RC(ZOIB_ENOENT, zoib_sd_remove(card, "TEST.ZIR"));
    struct zoib_file f;
    ASSERT_RC(ZOIB_OK, zoib_sd_stat(card, "OTHER.ZIR", &f));
    ASSERT_EQ(12u, f.size);
    PASS();
}

SUITE(sdk)
{
    SET_SETUP(sdk_setup, NULL);
    SET_TEARDOWN(sdk_teardown, NULL);
    RUN_TEST(sdk_package_create_replace_and_verify);
    RUN_TEST(sdk_releases_card_after_short_buffer);
    RUN_TEST(sdk_listing_advances_past_a_filtered_page);
    RUN_TEST(sdk_busy_card_can_be_retried);
    RUN_TEST(sdk_remove_one_file);
}

SUITE(requests)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(empty_oversized_or_opless_requests_are_invalid);
    RUN_TEST(wrong_version_is_reported_without_op);
    RUN_TEST(unknown_op_is_not_supported);
    RUN_TEST(wrong_argument_lengths_are_invalid);
    RUN_TEST(names_are_normalized_and_limited_to_short_names);
}

SUITE(listing)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(list_pages_through_the_directory);
    RUN_TEST(full_last_page_ends_on_the_next);
    RUN_TEST(list_counts_skipped_names);
}

SUITE(reading)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(open_returns_ticket_as_fd_and_size);
    RUN_TEST(read_fetches_fragments_in_order);
    RUN_TEST(read_continues_at_the_position);
    RUN_TEST(read_of_zero_or_more_than_a_chunk_is_invalid);
    RUN_TEST(fetch_at_wrong_offset_is_invalid);
    RUN_TEST(close_ends_the_fd);
    RUN_TEST(close_during_fetch_is_accepted);
}

SUITE(writing)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(raw_upload_is_written_on_commit);
    RUN_TEST(compressed_upload_is_inflated);
    RUN_TEST(upload_with_wrong_checksum_writes_nothing);
    RUN_TEST(data_out_of_order_is_invalid);
    RUN_TEST(begin_needs_a_writable_fd_at_its_position);
    RUN_TEST(failed_write_refuses_more_writes);
}

SUITE(tickets)
{
    SET_SETUP(setup, NULL);
    RUN_TEST(status_needs_the_current_ticket);
    RUN_TEST(file_requests_need_the_open_fd);
    RUN_TEST(one_job_and_one_open_file_at_a_time);
    RUN_TEST(tickets_are_not_reused);
    RUN_TEST(quarantine_stops_the_service);
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(requests);
    RUN_SUITE(listing);
    RUN_SUITE(reading);
    RUN_SUITE(writing);
    RUN_SUITE(tickets);
    RUN_SUITE(sdk);
    GREATEST_MAIN_END();
}
