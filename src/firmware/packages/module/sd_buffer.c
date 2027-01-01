#include "zbuffer.h"
#include "zpackage.h"

const struct zoib_SCHED_v1 *buffer_sched ZOIB_IMPORTS;

void zbuffer_schedule(struct zsched_work *work)
{
    buffer_sched->arm_at(work, buffer_sched->now() + zsched_ms(25));
}

void zbuffer_cancel(struct zsched_work *work)
{
    buffer_sched->cancel(work);
}
