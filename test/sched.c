/* Real foreground queue, deterministic platform clock and enable result. */
#include <assert.h>
#include <string.h>
#include "test.h"
#include "../src/firmware/boot/zoib_sched.h"

static struct zsched_work work[4];
#define A (&work[0])
#define B (&work[1])
#define C (&work[2])
#define D (&work[3])
static uint64_t now;
static unsigned samples, calls;
static char trace[16];
static zoib_result enable_result;
static void (*first_action)(void);

uint64_t zoib_clock_now(void)
{
    ++samples;
    return now;
}

zoib_result zoib_sched_enable(void) { return enable_result; }

static void record(struct zsched_work *item)
{
    assert(!item->link && !item->next);
    assert(calls + 1 < sizeof trace);
    trace[calls++] = 'A' + (item - work);
    trace[calls] = 0;
    if (calls == 1 && first_action) first_action();
}

static void setup(void *ctx)
{
    (void)ctx;
    for (unsigned i = 0; i < 4; ++i)
        work[i] = (struct zsched_work){.run = record};
    now = 100;
    calls = samples = 0;
    trace[0] = 0;
    enable_result = ZOIB_OK;
    first_action = NULL;
}

static void teardown(void *ctx)
{
    (void)ctx;
    for (unsigned i = 0; i < 4; ++i) assert(zoib_sched_cancel(&work[i]) == ZOIB_OK);
}

static void cancel_peer_and_rearm_self(void)
{
    assert(zoib_sched_cancel(B) == ZOIB_OK);
    assert(zoib_sched_arm_at(A, now) == ZOIB_OK);
    zoib_sched_dispatch();
    assert(calls == 1 && samples == 1);
}

TEST due_peer_cancellation_and_nested_dispatch(void)
{
    first_action = cancel_peer_and_rearm_self;
    ASSERT_RC(ZOIB_OK, zoib_sched_arm_at(A, now));
    ASSERT_RC(ZOIB_OK, zoib_sched_arm_at(B, now));
    ASSERT_RC(ZOIB_OK, zoib_sched_arm_at(C, now));
    zoib_sched_dispatch();
    ASSERT_STR_EQ("AC", trace);
    ASSERT_EQ(1u, samples);
    ASSERT(A->link && !B->link && !B->next && !C->link);
    zoib_sched_dispatch();
    ASSERT_STR_EQ("ACA", trace);
    ASSERT_EQ(2u, samples);
    zoib_sched_dispatch();
    ASSERT_STR_EQ("ACA", trace);
    PASS();
}

TEST equal_deadlines_follow_arm_order(void)
{
    static const char *orders[] = {"ABC", "ACB", "BAC", "BCA", "CAB", "CBA"};
    for (unsigned i = 0; i < sizeof orders / sizeof *orders; ++i) {
        calls = 0;
        for (const char *p = orders[i]; *p; ++p)
            ASSERT_RC(ZOIB_OK, zoib_sched_arm_at(&work[*p - 'A'], now));
        zoib_sched_dispatch();
        ASSERT_STR_EQ(orders[i], trace);
        ASSERT_EQ(i + 1, samples);
    }
    PASS();
}

TEST deadlines_then_fifo_after_rearm(void)
{
    ASSERT_RC(ZOIB_OK, zoib_sched_arm_at(D, 102));
    ASSERT_RC(ZOIB_OK, zoib_sched_arm_at(C, 101));
    ASSERT_RC(ZOIB_OK, zoib_sched_arm_at(A, 101));
    ASSERT_RC(ZOIB_OK, zoib_sched_arm_at(B, 101));
    ASSERT_RC(ZOIB_OK, zoib_sched_arm_at(A, 101));
    zoib_sched_dispatch();
    ASSERT_STR_EQ("", trace);
    now = 102;
    zoib_sched_dispatch();
    ASSERT_STR_EQ("CBAD", trace);
    ASSERT_EQ(2u, samples);
    PASS();
}

static void change_both_queues(void)
{
    /* B has already been detached. D is still in the future queue. */
    assert(zoib_sched_arm_at(B, now - 1) == ZOIB_OK);
    assert(zoib_sched_cancel(D) == ZOIB_OK);
    assert(zoib_sched_cancel(D) == ZOIB_OK);
    now += 10;
}

TEST moved_ready_peer_and_newly_due_work_wait_one_pass(void)
{
    first_action = change_both_queues;
    ASSERT_RC(ZOIB_OK, zoib_sched_arm_at(A, now));
    ASSERT_RC(ZOIB_OK, zoib_sched_arm_at(B, now));
    ASSERT_RC(ZOIB_OK, zoib_sched_arm_at(D, now + 1));
    ASSERT_RC(ZOIB_OK, zoib_sched_arm_at(C, now + 2));
    zoib_sched_dispatch();
    ASSERT_STR_EQ("A", trace);
    ASSERT_EQ(1u, samples);
    ASSERT(!D->link && !D->next);
    zoib_sched_dispatch();
    ASSERT_STR_EQ("ABC", trace);
    ASSERT_EQ(2u, samples);
    PASS();
}

TEST refused_rearm_preserves_deadline_and_position(void)
{
    ASSERT_RC(ZOIB_OK, zoib_sched_arm_at(B, 101));
    ASSERT_RC(ZOIB_OK, zoib_sched_arm_at(A, 101));
    enable_result = ZOIB_EGUARD;
    ASSERT_RC(ZOIB_EGUARD, zoib_sched_arm_at(B, now));
    ASSERT_EQ(101u, B->deadline);
    zoib_sched_dispatch();
    ASSERT_STR_EQ("", trace);
    enable_result = ZOIB_OK;
    ++now;
    zoib_sched_dispatch();
    ASSERT_STR_EQ("BA", trace);
    ASSERT_RC(ZOIB_OK, zoib_sched_arm_at(B, now));
    zoib_sched_dispatch();
    ASSERT_STR_EQ("BAB", trace);
    PASS();
}

SUITE(scheduler)
{
    SET_SETUP(setup, NULL);
    SET_TEARDOWN(teardown, NULL);
    RUN_TEST(due_peer_cancellation_and_nested_dispatch);
    RUN_TEST(equal_deadlines_follow_arm_order);
    RUN_TEST(deadlines_then_fifo_after_rearm);
    RUN_TEST(moved_ready_peer_and_newly_due_work_wait_one_pass);
    RUN_TEST(refused_rearm_preserves_deadline_and_position);
}

GREATEST_MAIN_DEFS();
int main(int argc, char **argv)
{
    GREATEST_MAIN_BEGIN();
    RUN_SUITE(scheduler);
    GREATEST_MAIN_END();
}
