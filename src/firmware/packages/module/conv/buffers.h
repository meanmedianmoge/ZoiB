#ifndef CONV_BUFFERS_H
#define CONV_BUFFERS_H

#include "room.h"
#include "engine.h"

static inline void room_free_buffers(struct room *room)
{
    if (room->dsp) fw_free(room->dsp);
    if (room->twiddles) fw_free(room->twiddles);
    if (room->tile) fw_free(room->tile);
    room->dsp = 0;
    room->twiddles = room->tile = 0;
}

/* Keep the 4096-byte tile and 2048-byte twiddle table separate so they
 * can reuse different heaps after NAM. Accept the allocator's SDRAM
 * fallback when L1 is full. Monitor peak load on the pedal. */
static inline int room_alloc_buffers(struct room *room)
{
    room->tile = fw_alloc(ZALLOC_FAST, TILE * sizeof(wide));
    if (room->tile) room->twiddles = fw_alloc(ZALLOC_FAST, TILE * sizeof(packed));
    if (room->twiddles) room->dsp = fw_alloc(ZALLOC_SDRAM, sizeof *room->dsp);
    if (room->dsp) return 1;
    room_free_buffers(room);
    return 0;
}

#endif
