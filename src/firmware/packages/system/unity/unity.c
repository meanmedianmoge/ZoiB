/* Adapted from zevv/ZoiB b8b75e6 for the standalone C and ZPK v3 build. */
#include "zoia.h"
#include "zfix.h"
#include "zpackage.h"

ZOIB_QUALITY(ZOIB_UGLY);

// 5.41 audio mixer. A single source still loses its low two bits. For
// fan-in, truncate each source separately and saturate in list order;
// stock applies the final saturating left shift after the last cable.
unsigned unity_mix(const int32_t *src, unsigned first, const zlist_t *next, int32_t *dst)
{
#ifdef ZOIB_HOST
    const unsigned site = 0x2be74;
#else
    const unsigned site = (unsigned)fw_hook_audio_gain;
#endif
    if (first && !next) {
        for (unsigned i = 0; i < ZOIA_BLOCK; ++i) dst[i] = src[i] & ~3;
        return site + 0x9c; // next destination
    }
    if (first) {
        for (unsigned i = 0; i < ZOIA_BLOCK; ++i) dst[i] = src[i] >> 2;
    } else {
        for (unsigned i = 0; i < ZOIA_BLOCK; ++i) dst[i] = zf_add(dst[i], src[i] >> 2);
    }
    return site - 0x24; // next source
}

#ifndef ZOIB_HOST
// Mid-function bridge after stock ramp selection. Test the displaced load
// (current gain, Q29), not the requested gain. Only unity pays for a call.
// R1/R2 already hold first/next. Preserve R0 (ramp count) in R7 across it.
extern char unity_entry[];
__asm__(
    "    .text\n"
    "    .align 4\n"
    "    .global _unity_entry\n"
    "_unity_entry:\n"
    "    R3 = [P0 + 12]; R7 = 0; BITSET(R7, 29);\n"
    "    CC = R3 == R7; IF !CC JUMP .Lstock;\n"
    "    R7 = R0; R0 = P1;\n"
    "    [--SP] = P4; SP += -12;\n"
    "    P2.L = _unity_mix; P2.H = _unity_mix; CALL (P2);\n"
    "    SP += 16;\n"
    "    P2 = R0; R0 = R7; R1 = 0; JUMP (P2);\n"
    ".Lstock:\n"
    "    P2.L = _fw_hook_audio_gain + 4; P2.H = _fw_hook_audio_gain + 4;\n"
    "    CC = R1 == 0; JUMP (P2);\n");

zoib_result zoib_init(const void *previous)
{
    if (previous) return ZOIB_ENOTSUP;
    volatile uint32_t *site = (volatile uint32_t *)fw_hook_audio_gain;
    unsigned offset = (unsigned)unity_entry - (unsigned)site;
    if ((offset & 1) || offset >= (1u << 24)) return ZOIB_EINVAL;
    unsigned jump = (offset << 15) | 0xe200u | (offset >> 17);
    unsigned mask;
    __asm__ volatile("cli %0;" : "=d"(mask) :: "memory");
    int stock = *site == 0xa0c30c01u; // CC = R1 == 0; R3 = [P0 + 12];
    if (stock) {
        *site = jump;
        __asm__ volatile("ssync; flush [%0]; ssync; iflush [%0]; ssync; csync;"
                         :: "a"((unsigned)site & ~31u) : "memory");
    }
    __asm__ volatile("sti %0;" :: "d"(mask) : "memory");
    return stock ? ZOIB_OK : ZOIB_EGUARD;
}
#endif
