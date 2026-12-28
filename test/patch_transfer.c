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
    unsigned begins, replacements, polls, wait;
    zoib_result result;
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
    ++pedal.begins;
    return ZOIB_OK;
}

static zoib_result finish(int *pending)
{
    assert(pedal.borrowed);
    if (pedal.wait) {
        *pending = 1;
        return ZOIB_OK;
    }
    if (pedal.result == ZOIB_OK) {
        memcpy(pedal.image, pedal.borrowed, sizeof pedal.image);
        *pending = 0;
    }
    pedal.borrowed = NULL;
    return pedal.result;
}

static zoib_result replace(unsigned *image, unsigned words, int *pending)
{
    assert(!pedal.borrowed && image[0] == words && words < ZPATCH_WORDS);
    ++pedal.replacements;
    pedal.borrowed = image;
    return finish(pending);
}

static zoib_result status(int *pending)
{
    ++pedal.polls;
    return finish(pending);
}

static void boot(void)
{
    static const struct zoib_PATCH_v9 provider = {
        .capture = capture, .observe = observe_patch, .begin = begin,
        .replace = replace, .status = status
    };
    monitor_boot();
    memset(&pedal, 0, sizeof pedal);
    pedal.image[0] = 9; /* header, no modules, cables, pages or starred parameters */
    memcpy(pedal.image + 1, "Original", 8);
    memset(&s, 0, sizeof s);
    zpm_imports.graph = &provider;
    zpm_imports.midi = &zoib_exports;
    assert(zoib_init(NULL) == ZOIB_OK);
    assert(patchmid_init(NULL) == ZOIB_OK);
}

/* Inject faults inside the framing layer. The router still supplies a
 * valid frame CRC, so the patch checksums must catch the damage. */
static enum { CLEAN, BAD_BLOCK, BAD_IMAGE, BAD_DOWNLOAD, LOST_COMMIT } fault;
static unsigned raw_blocks, compressed_blocks;
static uint64_t clock_ms;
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
    zoib_result rc = command(p, length, size);
    if (rc == ZOIB_OK && op == SNAPSHOT && fault == BAD_DOWNLOAD) p[6] ^= 1;
    return rc;
}

static zoib_result send_frame(void *ctx, const uint8_t *p, size_t n)
{
    (void)ctx;
    monitor_input(p, n);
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

static zoib_result delay(void *ctx, unsigned ms)
{
    (void)ctx;
    clock_ms += ms;
    if (pedal.borrowed && pedal.wait) --pedal.wait;
    return ZOIB_OK;
}

static unsigned outgoing[ZPATCH_WORDS], received[ZPATCH_WORDS];

static void setup(void *ctx)
{
    (void)ctx;
    boot();
    assert(router_handlers[ZPM_SERVICE] == command);
    router_handlers[ZPM_SERVICE] = intercept;
    fault = CLEAN;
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

TEST backup_replace_and_read_back(void)
{
    ASSERT_RC(ZOIB_OK, zoib_ping(session));
    ASSERT_RC(ZOIB_OK, zoib_patch_get(patch, received, sizeof received));
    ASSERT_MEM_EQ(pedal.image, received, sizeof received);
    outgoing[ZPATCH_WORDS - 1] = 123; /* unused file padding must never travel */
    pedal.wait = 2;
    ASSERT_RC(ZOIB_OK, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(2u, pedal.polls);
    ASSERT_EQ(1u, pedal.replacements);
    outgoing[ZPATCH_WORDS - 1] = 0;
    ASSERT_MEM_EQ(outgoing, pedal.image, sizeof outgoing);
    ASSERT_RC(ZOIB_OK, zoib_patch_get(patch, received, sizeof received));
    ASSERT_MEM_EQ(outgoing, received, sizeof received);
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
    ASSERT_EQ(100u, clock_ms);
    ASSERT_EQ(1u, pedal.replacements);
    ASSERT_MEM_EQ(outgoing, pedal.image, sizeof outgoing);
    PASS();
}

TEST timed_out_activation_keeps_its_image_until_complete(void)
{
    pedal.wait = 10000;
    ASSERT_RC(ZOIB_ETIMEDOUT, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_RC(ZOIB_EBUSY, zoib_patch_get(patch, received, sizeof received));
    received[0] = 9;
    ASSERT_RC(ZOIB_EBUSY, zoib_patch_put(patch, received, sizeof received));
    pedal.wait = 0;
    ASSERT_RC(ZOIB_OK, zoib_patch_get(patch, received, sizeof received));
    ASSERT_MEM_EQ(outgoing, received, sizeof received);
    ASSERT_EQ(1u, pedal.replacements);
    PASS();
}

TEST failed_activation_reports_restored_patch(void)
{
    pedal.wait = 1;
    pedal.result = ZOIB_ERESTORED;
    ASSERT_RC(ZOIB_ERESTORED, zoib_patch_put(patch, outgoing, sizeof outgoing));
    ASSERT_EQ(1u, pedal.polls);
    ASSERT_RC(ZOIB_OK, zoib_patch_get(patch, received, sizeof received));
    ASSERT_MEM_EQ("Original", &received[1], 8);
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
    RUN_TEST(raw_and_compressed_chunks_round_trip);
    RUN_TEST(bad_block_never_replaces_patch_and_next_upload_recovers);
    RUN_TEST(damaged_staged_image_is_rejected_at_commit);
    RUN_TEST(bad_download_leaves_caller_buffer_untouched);
    RUN_TEST(lost_commit_reply_does_not_apply_twice);
    RUN_TEST(timed_out_activation_keeps_its_image_until_complete);
    RUN_TEST(failed_activation_reports_restored_patch);
    RUN_TEST(invalid_image_sizes_fail_before_midi);
}

/* Optional desktop Librarian test. One length-prefixed SysEx frame per
 * direction, with the same simulated pedal alive across SDK sessions. */
static int serve(zoib_result result)
{
    boot();
    pedal.result = result;
    int n;
    uint8_t frame[ZL_MAX_WIRE];
    while ((n = getchar()) != EOF) {
        if (!n || n > ZL_MAX_WIRE || fread(frame, 1, n, stdin) != (size_t)n) return 1;
        monitor_input(frame, n);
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
