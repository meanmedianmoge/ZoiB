/* Foreground-only Buffer resize work. A pending preview can be cancelled
 * without ever allocating a second, potentially multi-megabyte ring. */
#ifndef ZBUFFER_H
#define ZBUFFER_H
#include "zsched.h"

void zbuffer_schedule(struct zsched_work *work);
void zbuffer_cancel(struct zsched_work *work);
#ifdef ZOIB_HOST
void zbuffer_poll(void);
#endif
#endif
