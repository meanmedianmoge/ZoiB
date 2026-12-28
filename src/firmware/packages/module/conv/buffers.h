#ifndef CONV_BUFFERS_H
#define CONV_BUFFERS_H

#include "room.h"
#include "engine.h"

/* The 5.41 fast allocator tries scratchpad, then L1 data A, then SDRAM.
 * Only the first two can meet the FFT deadline. */
static inline void *room_fast(unsigned bytes)
{
    void *p = fw_alloc(ZALLOC_FAST, bytes);
    uintptr_t base = (uintptr_t)p;
    if ((base >= 0xff800000u && base <= 0xff804000u - bytes) ||
        (base >= 0xffb00000u && base <= 0xffb01000u - bytes))
        return p;
    if (p) fw_free(p);
    return 0;
}

static inline void room_free_buffers(struct room *room)
{
    if (room->dsp) fw_free(room->dsp);
    if (room->twiddles) fw_free(room->twiddles);
    if (room->tile) fw_free(room->tile);
    room->dsp = 0;
    room->twiddles = room->tile = 0;
}

/* A freed NAM work block fits the 4096-byte tile but not the combined
 * 6144-byte request. Stock can only extend its heap in whole requests.
 * Allocate the tile first so the smaller table can use either L1 heap. */
static inline int room_alloc_buffers(struct room *room)
{
    room->tile = room_fast(TILE * sizeof(wide));
    if (room->tile) room->twiddles = room_fast(TILE * sizeof(packed));
    if (room->twiddles) room->dsp = fw_alloc(ZALLOC_SDRAM, sizeof *room->dsp);
    if (room->dsp) return 1;
    room_free_buffers(room);
    return 0;
}

#endif
