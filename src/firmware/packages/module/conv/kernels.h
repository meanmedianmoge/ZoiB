#ifndef CONV_KERNELS_H
#define CONV_KERNELS_H

#include "zfft.h"

/* Positive n. All operands limited to +/-32767. shift in [1,30]. */
static inline void accumulate(wide *z, const packed *x, const packed *h, int shift, int n)
{
#ifdef __bfin__
    int u, v, yr, yi;
    shift = -shift;
    __asm__ volatile(
        "LSETUP (1f, 2f) LC1 = %[n];\n\t"
        "1: %[u] = [%[x]++] || %[v] = [%[h]++];\n\t"
        "A1 = %[u].H * %[v].L, A0 = %[u].L * %[v].L (IS) || %[yr] = [%[z]++];\n\t"
        "R1 = (A1 += %[u].L * %[v].H), R0 = (A0 -= %[u].H * %[v].H) (IS) || %[yi] = [%[z]++];\n\t"
        "R0 = ASHIFT R0 BY %[s].L; R1 = ASHIFT R1 BY %[s].L;\n\t"
        "R0 = R0 + %[yr]; R1 = R1 + %[yi];\n\t"
        "[%[z]-8] = R0;\n\t"
        "2: [%[z]-4] = R1;"
        : [u] "=&d"(u), [v] "=&d"(v), [yr] "=&d"(yr), [yi] "=&d"(yi),
          [x] "+a"(x), [h] "+b"(h), [z] "+a"(z)
        : [s] "d"(shift), [n] "a"(n)
        : "R0","R1","A0","A1","LC1","LT1","LB1","memory");
#else
    for (int k = 0; k < n; ++k) {
        int xr = x[k].r, xi = x[k].i, hr = h[k].r, hi = h[k].i;
        z[k].r += (xr*hr - xi*hi) >> shift;
        z[k].i += (xi*hr + xr*hi) >> shift;
    }
#endif
}
#endif
