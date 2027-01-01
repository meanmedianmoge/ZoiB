/* libzoib -> Z2 bytes -> MONITOR router -> PATCHMID -> in-memory PATCH.
 * The provider treats patch records as opaque. Stock graph validation and
 * DSP activation are outside this transport test. */
#include "zoib.h"
#include "test.h"
#include "noise.h"
#include "fake/monitor.h"
#include "fake/patchmid.h"

static struct {
    unsigned image[ZPATCH_WORDS];
    unsigned *borrowed;
    unsigned previous[ZPATCH_WORDS];
    unsigned begins, replacements, polls, publications, slot;
    int cleared, fail_build, fail_restore;
    zoib_result result, begin_error;
} pedal;

static zoib_result capture(unsigned *image)
{
    memcpy(image, pedal.image, sizeof pedal.image);
    return ZOIB_OK;
}

static zoib_result observe_patch(struct zpatch_observation *o)
{
    *o = (struct zpatch_observation){ .slot = fw_current_slot(),
        .revision = 1 + pedal.replacements, .values = 1 };
    return ZOIB_OK;
}

static zoib_result begin(void)
{
    assert(!pedal.borrowed);
    pedal.slot = fw_current_slot();
    ++pedal.begins;
    return pedal.begin_error;
}

static void graph_cleared(void)
{
    assert(pedal.borrowed && !pedal.cleared);
    memset(pedal.image, 0, sizeof pedal.image);
    pedal.cleared = 1;
}

static void graph_tick(void)
{
    if (!pedal.borrowed) return;
    if (fw_current_slot() != pedal.slot) {
        pedal.result = ZOIB_ESUPERSEDED;
    } else if (!pedal.cleared) {
        return;
    } else if (!pedal.fail_build) {
        memcpy(pedal.image, pedal.borrowed, sizeof pedal.image);
        ++pedal.publications;
    } else if (!pedal.fail_restore) {
        memcpy(pedal.image, pedal.previous, sizeof pedal.image);
        pedal.result = ZOIB_ERESTORED;
    } else {
        pedal.result = ZOIB_ELOST;
    }
    pedal.borrowed = NULL;
}

static void complete_activation(void)
{
    graph_cleared();
    graph_tick();
}

static zoib_result replace(unsigned *image, unsigned words, int *pending)
{
    assert(!pedal.borrowed && image[0] == words && words < ZPATCH_WORDS);
    ++pedal.replacements;
    memcpy(pedal.previous, pedal.image, sizeof pedal.image);
    pedal.borrowed = image;
    pedal.cleared = 0;
    pedal.result = ZOIB_OK;
    *pending = 1;
    return ZOIB_OK;
}

static zoib_result status(int *pending)
{
    ++pedal.polls;
    *pending = pedal.borrowed != NULL;
    return pedal.result;
}

static void boot(void)
{
    static const struct patch_ops provider = {
        .capture = capture, .observe = observe_patch, .begin = begin,
        .replace = replace, .status = status
    };
    fake_slot = 40;
    monitor_boot();
    memset(&pedal, 0, sizeof pedal);
    pedal.image[0] = 9; /* header, no modules, cables, pages or starred parameters */
    memcpy(pedal.image + 1, "Original", 8);
    memset(&s, 0, sizeof s);
    ops = &provider;
    zpm_imports.midi = &zoib_exports;
    assert(zoib_init(NULL) == ZOIB_OK);
    assert(patchmid_init(NULL) == ZOIB_OK);
}

/* Inject faults inside the framing layer. The router still supplies a
 * valid frame CRC, so the patch checksums must catch the damage. */
static enum {
    CLEAN, BAD_BLOCK, BAD_IMAGE, BAD_DOWNLOAD, LOST_COMMIT, LOST_STATUS,
    LOST_FINAL_ONCE, WRONG_COMMIT, WRONG_STATUS, WRONG_PENDING
} fault;
static unsigned raw_blocks, compressed_blocks;
static uint64_t clock_ms;
static unsigned begin_sends, commit_sends, status_sends, status_latency;
static uint8_t last_status[ZL_MAX_WIRE];
static size_t last_status_size;
static unsigned status_replays;
static zoib_session *session;
static zoib_patch *patch;

static zoib_result intercept(uint8_t *p, unsigned length, unsigned *size)
{
    assert(length >= 2 && p[0] == ZPM_PROTO);
    unsigned op = p[1];
    if (op == BLOCK) {
        assert(length == 14);
        if (s.buffered == zget_le(p + 8, 2)) ++raw_blocks;
        else ++compressed_blocks;
        if (fault == BAD_BLOCK) p[10] ^= 1;
    }
    /* All blocks have passed their own checks. Damage the staged image
     * before final verification to exercise the independent commit guard. */
    if (op == COMMIT && fault == BAD_IMAGE) s.image[1] ^= 1;
    if ((op == COMMIT && fault == WRONG_COMMIT) || (op == STATUS && fault == WRONG_STATUS)) {
        assert(length == 6 && zget_le(p + 2, 4) == s.ticket);
        zput_le(p + 2, s.ticket + 1, 4);
    }
    zoib_result rc = command(p, length, size);
    if (rc == ZOIB_OK && op == STATUS && fault == WRONG_PENDING) {
        assert(*size == 5 && p[0] == ZPM_PENDING && zget_le(p + 1, 4) == s.ticket);
        zput_le(p + 1, s.ticket + 1, 4);
    }
    if (rc == ZOIB_OK && op == SNAPSHOT && fault == BAD_DOWNLOAD) p[6] ^= 1;
    return rc;
}

static zoib_result send_frame(void *ctx, const uint8_t *p, size_t n)
{
    (void)ctx;
    monitor_input(p, n);
    if (router_request[0] == ZPM_SERVICE) {
        if (router_request[3] == BEGIN) ++begin_sends;
        if (router_request[3] == COMMIT) ++commit_sends;
        if (router_request[3] == STATUS) {
            ++status_sends;
            assert(n <= sizeof last_status);
            if (last_status_size == n && !memcmp(last_status, p, n)) ++status_replays;
            memcpy(last_status, p, n);
            last_status_size = n;
            if (fault == LOST_STATUS) midi_length = 0;
            if (fault == LOST_FINAL_ONCE && s.phase == IDLE) {
                assert(midi_length && pedal.publications == 1);
                fault = CLEAN;
                midi_length = 0;
            }
        }
    }
    if (fault == LOST_COMMIT && router_request[0] == ZPM_SERVICE && router_request[3] == COMMIT) {
        fault = CLEAN;
        midi_length = 0; /* lose the ACK, leave the router replay cache intact */
    }
    return ZOIB_OK;
}

static zoib_result receive(void *ctx, uint8_t *out, size_t capacity, unsigned ms, size_t *n)
{
    (void)ctx;
    if (!midi_length) {
        clock_ms += ms;
        return ZOIB_ETIMEDOUT;
    }
    if (router_request[0] == ZPM_SERVICE && router_request[3] == STATUS) {
        assert(status_latency < ms);
        clock_ms += status_latency;
    }
    assert(midi_length <= capacity);
    memcpy(out, midi_reply, midi_length);
    *n = midi_length;
    midi_length = 0;
    return ZOIB_OK;
}

static zoib_result now(void *ctx, uint64_t *ms)
{
    (void)ctx;
    *ms = clock_ms;
    return ZOIB_OK;
}

/* The synchronous SDK yields to the test scheduler between exchanges. */
static void (*on_delay)(void);

static zoib_result delay(void *ctx, unsigned ms)
{
    (void)ctx;
    clock_ms += ms;
    if (pedal.borrowed && on_delay) on_delay();
    return ZOIB_OK;
}

static unsigned outgoing[ZPATCH_WORDS], received[ZPATCH_WORDS];

static void setup(void *ctx)
{
    (void)ctx;
    boot();
    on_delay = complete_activation;
    assert(router_handlers[ZPM_SERVICE] == command);
    router_handlers[ZPM_SERVICE] = intercept;
    fault = CLEAN;
    begin_sends = commit_sends = status_sends = status_latency = 0;
    last_status_size = status_replays = 0;
    clock_ms = raw_blocks = compressed_blocks = 0;
    memset(outgoing, 0, sizeof outgoing);
    outgoing[0] = 9;
    memcpy(outgoing + 1, "From editor", 11);
    memset(received, 0xa5, sizeof received);
    const struct zoib_io io = {NULL, send_frame, receive, now, delay};
    assert(zoib_create(&io, 100, 3, &session) == ZOIB_OK);
    assert(zoib_patch_create(session, &patch) == ZOIB_OK);
}

static void teardown(void *ctx)
{
    (void)ctx;
    zoib_patch_destroy(patch);
    zoib_destroy(session);
}

static void wait_for_clear(void)
{
    graph_tick(); /* teardown callback has not run yet */
    on_delay = complete_activation;
}

TEST backup_replace_and_read_back(void)
{
    ASSERT_RC(ZOIB_OK, zoib_ping(session));
    ASSERT_RC(ZOIB_OK, zoib_patch_get(patch, received, sizeof received));
    ASSERT_MEM_EQ(pedal.image, received, sizeof received);
    outgoing[ZPATCH_WORDS - 1] = 123; /* unused file padding must never travel */
    on_delay = wait_for_clear;
    ASSERT_RC(ZOIB_OK, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(2u, pedal.polls);
    ASSERT_EQ(1u, pedal.replacements);
    outgoing[ZPATCH_WORDS - 1] = 0;
    ASSERT_MEM_EQ(outgoing, pedal.image, sizeof outgoing);
    ASSERT_RC(ZOIB_OK, zoib_patch_get(patch, received, sizeof received));
    ASSERT_MEM_EQ(outgoing, received, sizeof received);
    PASS();
}

static void finish_before_poll(void)
{
    assert(!pedal.polls && pedal.borrowed == s.image);
    complete_activation();
    assert(!pedal.borrowed && pedal.publications == 1);
}

TEST completion_precedes_first_status(void)
{
    on_delay = finish_before_poll;
    ASSERT_RC(ZOIB_OK, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(1u, pedal.polls);
    ASSERT_EQ(1u, pedal.replacements);
    ASSERT_EQ(1u, pedal.publications);
    ASSERT_MEM_EQ(outgoing, pedal.image, sizeof outgoing);
    PASS();
}

TEST raw_and_compressed_chunks_round_trip(void)
{
    /* Largest legal prefix. Alternate zeroes with incompressible words,
     * including a short final chunk and enough fragments to wrap sequence IDs. */
    outgoing[0] = ZPATCH_WORDS - 1;
    noise_reset();
    for (unsigned i = 1; i < outgoing[0]; ++i) {
        if ((i * 4 / ZTRANSFER_CHUNK) & 1) outgoing[i] = (int32_t)(noise() * 0x1p31);
    }
    ASSERT_RC(ZOIB_OK, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT(raw_blocks && compressed_blocks);
    ASSERT_RC(ZOIB_OK, zoib_patch_get(patch, received, sizeof received));
    ASSERT_MEM_EQ(outgoing, received, sizeof received);
    PASS();
}

TEST bad_block_never_replaces_patch_and_next_upload_recovers(void)
{
    /* A short uncompressible block must take the raw checksum path. */
    noise_reset();
    for (unsigned i = 1; i < outgoing[0]; ++i) outgoing[i] = (int32_t)(noise() * 0x1p31);
    fault = BAD_BLOCK;
    ASSERT_RC(ZOIB_EINTEGRITY, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(1u, raw_blocks);
    ASSERT_EQ(0u, pedal.replacements);
    fault = CLEAN;
    ASSERT_RC(ZOIB_OK, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(2u, pedal.begins);
    ASSERT_MEM_EQ(outgoing, pedal.image, sizeof outgoing);
    PASS();
}

TEST damaged_staged_image_is_rejected_at_commit(void)
{
    fault = BAD_IMAGE;
    ASSERT_RC(ZOIB_EINTEGRITY, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(0u, pedal.replacements);
    ASSERT_RC(ZOIB_OK, zoib_patch_get(patch, received, sizeof received));
    ASSERT_MEM_EQ("Original", &received[1], 8);
    PASS();
}

TEST bad_download_leaves_caller_buffer_untouched(void)
{
    fault = BAD_DOWNLOAD;
    memcpy(outgoing, received, sizeof outgoing);
    ASSERT_RC(ZOIB_EINTEGRITY, zoib_patch_get(patch, received, sizeof received));
    ASSERT_MEM_EQ(outgoing, received, sizeof received);
    PASS();
}

TEST lost_commit_reply_does_not_apply_twice(void)
{
    fault = LOST_COMMIT;
    ASSERT_RC(ZOIB_OK, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(2u, commit_sends);
    ASSERT_EQ(1u, status_sends);
    ASSERT_EQ(102u, clock_ms); /* lost ACK plus one pending interval */
    ASSERT_EQ(1u, pedal.publications);
    ASSERT_EQ(1u, pedal.replacements);
    ASSERT_MEM_EQ(outgoing, pedal.image, sizeof outgoing);
    PASS();
}

TEST lost_final_status_replays_done_after_pending(void)
{
    on_delay = wait_for_clear;
    fault = LOST_FINAL_ONCE;
    ASSERT_RC(ZOIB_OK, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(104u, clock_ms);
    ASSERT_EQ(1u, begin_sends);
    ASSERT_EQ(1u, commit_sends);
    ASSERT_EQ(3u, status_sends); /* PENDING, lost DONE, cached DONE */
    ASSERT_EQ(1u, status_replays);
    ASSERT_EQ(2u, pedal.polls);
    ASSERT_EQ(1u, pedal.replacements);
    ASSERT_EQ(1u, pedal.publications);
    ASSERT_RC(ZOIB_OK, zoib_patch_get(patch, received, sizeof received));
    ASSERT_MEM_EQ(outgoing, received, sizeof outgoing);
    PASS();
}

TEST status_receive_timeouts_exhaust_only_the_exchange(void)
{
    fault = LOST_STATUS;
    ASSERT_RC(ZOIB_ETIMEDOUT, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(302u, clock_ms); /* first poll delay plus three 100 ms waits */
    ASSERT_EQ(1u, commit_sends);
    ASSERT_EQ(3u, status_sends);
    ASSERT_EQ(2u, status_replays);
    ASSERT_EQ(1u, begin_sends);
    ASSERT_EQ(1u, pedal.polls); /* the router replays the cached result */
    ASSERT_EQ(1u, pedal.replacements);
    ASSERT_EQ(1u, pedal.publications);
    unsigned old = s.ticket;
    fault = CLEAN;
    ASSERT_RC(ZOIB_OK, zoib_patch_get(patch, received, sizeof received));
    ASSERT_MEM_EQ(outgoing, received, sizeof outgoing);

    /* Only after readback, start a distinct user edit. */
    memcpy(outgoing + 1, "Next upload", 11);
    ASSERT_RC(ZOIB_OK, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT(s.ticket != old);
    ASSERT_EQ(2u, begin_sends);
    ASSERT_EQ(2u, commit_sends);
    ASSERT_EQ(4u, status_sends);
    ASSERT_EQ(2u, status_replays);
    ASSERT_EQ(2u, pedal.replacements);
    ASSERT_EQ(2u, pedal.publications);
    ASSERT_MEM_EQ(outgoing, pedal.image, sizeof outgoing);
    PASS();
}

TEST refused_begin_invalidates_an_uncommitted_ticket(void)
{
    fault = WRONG_COMMIT;
    ASSERT_RC(ZOIB_ETICKET, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(1u, begin_sends);
    ASSERT_EQ(1u, commit_sends);
    ASSERT_EQ(0u, status_sends);
    ASSERT(s.phase == UPLOAD && s.received == s.length);
    unsigned old = s.ticket;

    /* A remote timeout error is an explicit refusal, not a lost reply. */
    fault = CLEAN;
    pedal.begin_error = ZOIB_ETIMEDOUT;
    ASSERT_RC(ZOIB_ETIMEDOUT, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(2u, begin_sends);
    ASSERT_EQ(2u, pedal.begins);
    ASSERT_EQ(1u, commit_sends);
    ASSERT_EQ(0u, clock_ms);
    ASSERT_EQ(old, s.ticket);
    ASSERT_EQ(IDLE, s.phase);
    /* Probe the old ticket directly without creating another SDK operation. */
    uint8_t stale[ZL_MAX_PAYLOAD] = {ZPM_PROTO, COMMIT};
    unsigned size;
    zput_le(stale + 2, old, 4);
    ASSERT_RC(ZOIB_ETICKET, command(stale, 6, &size));
    ASSERT_EQ(0u, pedal.replacements);
    ASSERT_MEM_EQ("Original", &pedal.image[1], 8);

    pedal.begin_error = ZOIB_OK;
    memcpy(outgoing + 1, "Fresh image", 11);
    ASSERT_RC(ZOIB_OK, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT(s.ticket != old);
    ASSERT_EQ(3u, begin_sends);
    ASSERT_EQ(2u, commit_sends);
    ASSERT_EQ(1u, status_sends);
    ASSERT_EQ(1u, pedal.replacements);
    ASSERT_EQ(1u, pedal.publications);
    ASSERT_MEM_EQ(outgoing, pedal.image, sizeof outgoing);
    PASS();
}

static int check_status_ticket_error(zoib_result expected, unsigned polls)
{
    on_delay = NULL;
    ASSERT_RC(expected, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(1u, begin_sends);
    ASSERT_EQ(1u, commit_sends);
    ASSERT_EQ(1u, status_sends);
    ASSERT_EQ(polls, pedal.polls);
    ASSERT_EQ(2u, clock_ms);
    ASSERT(s.phase == ACTIVATING && pedal.borrowed == s.image);
    ASSERT_EQ(0u, pedal.publications);
    fault = CLEAN;
    complete_activation();
    ASSERT_RC(ZOIB_OK, zoib_patch_get(patch, received, sizeof received));
    ASSERT_MEM_EQ(outgoing, received, sizeof outgoing);
    ASSERT_EQ(1u, pedal.replacements);
    ASSERT_EQ(1u, pedal.publications);
    PASS();
}

TEST wrong_status_request_ticket_is_refused(void)
{
    fault = WRONG_STATUS;
    return check_status_ticket_error(ZOIB_ETICKET, 0);
}

TEST wrong_pending_reply_ticket_stops_polling(void)
{
    fault = WRONG_PENDING;
    return check_status_ticket_error(ZOIB_EBADMSG, 1);
}

TEST timed_out_activation_keeps_its_image_until_complete(void)
{
    on_delay = NULL;
    ASSERT_RC(ZOIB_ETIMEDOUT, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(15000u, clock_ms);
    ASSERT_EQ(1u, commit_sends);
    ASSERT_EQ(7499u, status_sends);
    ASSERT_EQ(status_sends, pedal.polls);
    ASSERT(pedal.borrowed == s.image);
    ASSERT_EQ(0u, pedal.publications);
    ASSERT_MEM_EQ("Original", &pedal.image[1], 8);
    unsigned ticket = s.ticket;
    ASSERT_RC(ZOIB_EBUSY, zoib_patch_get(patch, received, sizeof received));
    received[0] = 9;
    ASSERT_RC(ZOIB_EBUSY, zoib_patch_put(patch, received, sizeof received));
    ASSERT_EQ(ticket, s.ticket);
    ASSERT_EQ(1u, pedal.begins);
    ASSERT(pedal.borrowed == s.image);
    ASSERT_MEM_EQ(outgoing, pedal.borrowed, sizeof outgoing);
    complete_activation(); /* no host request in flight */
    ASSERT(!pedal.borrowed);
    ASSERT_MEM_EQ(outgoing, pedal.image, sizeof outgoing);
    graph_tick();
    ASSERT_EQ(1u, pedal.publications);
    ASSERT_RC(ZOIB_OK, zoib_patch_get(patch, received, sizeof received));
    ASSERT_MEM_EQ(outgoing, received, sizeof received);
    ASSERT_EQ(1u, pedal.replacements);
    PASS();
}

static void regress_activation_clock(void)
{
    clock_ms = 99; /* 1 ms before the first PENDING reply */
    on_delay = NULL;
}

TEST backward_activation_clock_stops_before_status(void)
{
    clock_ms = 100;
    on_delay = regress_activation_clock;
    ASSERT_RC(ZOIB_EIO, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(99u, clock_ms);
    ASSERT_EQ(1u, commit_sends);
    ASSERT_EQ(0u, status_sends);
    ASSERT(pedal.borrowed == s.image && !pedal.publications);
    clock_ms = 103;
    complete_activation();
    ASSERT_RC(ZOIB_OK, zoib_patch_get(patch, received, sizeof received));
    ASSERT_MEM_EQ(outgoing, received, sizeof outgoing);
    ASSERT_EQ(1u, pedal.replacements);
    PASS();
}

/* Simulate a delayed wakeup just inside the activation budget. The STATUS
 * exchange is well within its own 100 ms reply budget. */
static void wake_near_deadline(void)
{
    clock_ms += 14996;
    status_latency = 5;
    on_delay = NULL;
}

static void finish_near_deadline(void)
{
    wake_near_deadline();
    complete_activation();
}

TEST done_reply_crossing_activation_deadline_is_accepted(void)
{
    fault = LOST_COMMIT; /* first PENDING reaches the host at 100 ms */
    on_delay = finish_near_deadline;
    ASSERT_RC(ZOIB_OK, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(15103u, clock_ms);
    ASSERT_EQ(2u, commit_sends);
    ASSERT_EQ(1u, status_sends);
    ASSERT_EQ(1u, pedal.replacements);
    ASSERT_EQ(1u, pedal.publications);
    ASSERT_MEM_EQ(outgoing, pedal.image, sizeof outgoing);
    PASS();
}

TEST pending_reply_crossing_activation_deadline_times_out(void)
{
    on_delay = wake_near_deadline;
    ASSERT_RC(ZOIB_ETIMEDOUT, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(15005u, clock_ms); /* 14998 + 5 for STATUS + 2 before recheck */
    ASSERT_EQ(1u, commit_sends);
    ASSERT_EQ(1u, status_sends);
    ASSERT(pedal.borrowed == s.image && !pedal.publications);
    complete_activation();
    ASSERT_RC(ZOIB_OK, zoib_patch_get(patch, received, sizeof received));
    ASSERT_MEM_EQ(outgoing, received, sizeof outgoing);
    ASSERT_EQ(1u, pedal.replacements);
    PASS();
}

TEST failed_activation_reports_restored_patch(void)
{
    pedal.fail_build = 1;
    ASSERT_RC(ZOIB_ERESTORED, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(1u, pedal.polls);
    ASSERT_RC(ZOIB_OK, zoib_patch_get(patch, received, sizeof received));
    ASSERT_MEM_EQ("Original", &received[1], 8);
    ASSERT(!pedal.borrowed && pedal.replacements == 1 && !pedal.publications);
    pedal.fail_build = 0;
    ASSERT_RC(ZOIB_OK, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_MEM_EQ(outgoing, pedal.image, sizeof outgoing);
    PASS();
}

TEST failed_restore_reports_loss(void)
{
    pedal.fail_build = pedal.fail_restore = 1;
    ASSERT_RC(ZOIB_ELOST, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT(!pedal.borrowed && pedal.replacements == 1 && !pedal.publications);
    ASSERT_EQ(0u, pedal.image[0]);
    /* Simulate loading a known good program before the next edit. */
    memcpy(pedal.image, pedal.previous, sizeof pedal.image);
    pedal.fail_build = pedal.fail_restore = 0;
    ASSERT_RC(ZOIB_OK, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_MEM_EQ(outgoing, pedal.image, sizeof outgoing);
    PASS();
}

static void switch_program(void)
{
    graph_cleared();
    ++fake_slot;
    pedal.image[0] = 9;
    memcpy(pedal.image + 1, "New slot", 8);
    graph_tick();
}

TEST program_change_supersedes_activation(void)
{
    on_delay = switch_program;
    ASSERT_RC(ZOIB_ESUPERSEDED, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT(!pedal.borrowed && pedal.replacements == 1 && !pedal.publications);
    graph_tick();
    ASSERT_EQ(41u, fw_current_slot());
    ASSERT_RC(ZOIB_OK, zoib_patch_get(patch, received, sizeof received));
    ASSERT_MEM_EQ("New slot", &received[1], 8);
    on_delay = complete_activation;
    ASSERT_RC(ZOIB_OK, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(1u, pedal.publications);
    ASSERT_MEM_EQ(outgoing, pedal.image, sizeof outgoing);
    PASS();
}

TEST invalid_image_sizes_fail_before_midi(void)
{
    ASSERT_RC(ZOIB_EINVAL, zoib_patch_get(patch, received, sizeof received - 1));
    ASSERT_RC(ZOIB_EINVAL, zoib_patch_put(patch, outgoing, sizeof outgoing - 1));
    outgoing[0] = ZPATCH_WORDS;
    ASSERT_RC(ZOIB_EINVAL, zoib_patch_put(patch, outgoing, sizeof outgoing));
    outgoing[0] = ZPATCH_MIN - 1;
    ASSERT_RC(ZOIB_EINVAL, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(0u, zmon_counts.frames);
    PASS();
}

SUITE(transfers)
{
    SET_SETUP(setup, NULL);
    SET_TEARDOWN(teardown, NULL);
    RUN_TEST(backup_replace_and_read_back);
    RUN_TEST(completion_precedes_first_status);
    RUN_TEST(raw_and_compressed_chunks_round_trip);
    RUN_TEST(bad_block_never_replaces_patch_and_next_upload_recovers);
    RUN_TEST(damaged_staged_image_is_rejected_at_commit);
    RUN_TEST(bad_download_leaves_caller_buffer_untouched);
    RUN_TEST(lost_commit_reply_does_not_apply_twice);
    RUN_TEST(lost_final_status_replays_done_after_pending);
    RUN_TEST(refused_begin_invalidates_an_uncommitted_ticket);
    RUN_TEST(wrong_status_request_ticket_is_refused);
    RUN_TEST(wrong_pending_reply_ticket_stops_polling);
    RUN_TEST(status_receive_timeouts_exhaust_only_the_exchange);
    RUN_TEST(timed_out_activation_keeps_its_image_until_complete);
    RUN_TEST(backward_activation_clock_stops_before_status);
    RUN_TEST(done_reply_crossing_activation_deadline_is_accepted);
    RUN_TEST(pending_reply_crossing_activation_deadline_times_out);
    RUN_TEST(failed_activation_reports_restored_patch);
    RUN_TEST(failed_restore_reports_loss);
    RUN_TEST(program_change_supersedes_activation);
    RUN_TEST(invalid_image_sizes_fail_before_midi);
}

/* Optional desktop Librarian test. One length-prefixed SysEx frame per
 * direction, with the same simulated pedal alive across SDK sessions. */
static int serve(zoib_result result)
{
    boot();
    pedal.fail_build = result == ZOIB_ERESTORED;
    int n;
    uint8_t frame[ZL_MAX_WIRE];
    while ((n = getchar()) != EOF) {
        if (!n || n > ZL_MAX_WIRE || fread(frame, 1, n, stdin) != (size_t)n) return 1;
        monitor_input(frame, n);
        if (pedal.borrowed) complete_activation();
        if (putchar(midi_length) == EOF || fwrite(midi_reply, 1, midi_length, stdout) != midi_length ||
            fflush(stdout)) return 1;
    }
    return ferror(stdin) != 0;
}

GREATEST_MAIN_DEFS();

int main(int argc, char **argv)
{
    if (argc == 2 && !strcmp(argv[1], "--midi")) return serve(ZOIB_OK);
    if (argc == 2 && !strcmp(argv[1], "--restore")) return serve(ZOIB_ERESTORED);
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(transfers);
    GREATEST_MAIN_END();
}
