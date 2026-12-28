/* Packed Q15 twiddles and block-floating spectra, 32-bit FFT scratch.
 * The two MACs compute real and imaginary parts together. */
#ifndef ZFFT_H
#define ZFFT_H

#include "zmod_io.h"

typedef struct { int32_t r, i; } wide;
typedef struct { int16_t r, i; } packed;

/* v = 65536 high + 2 low, discarding one bit. low is positive 15-bit.
 * Two dual MAC pairs multiply v by a twiddle without 64-bit arithmetic. */
static inline void span(wide *u, wide *v, const packed *t, int h)
{
#ifdef __bfin__
        __asm__ volatile(
            "LSETUP (1f, 2f) LC1 = %[h];\n\t"
            "1: R4 = [%[v]++] || R6 = [%[t]++];\n\t"
            "R5 = [%[v]++];\n\t"
            "R2 = PACK (R5.L,R4.L);\n\t"
            "R3 = PACK (R5.H,R4.H);\n\t"
            "R2 = R2 >> 1 (V);\n\t"
            "A1 = R3.H * R6.L, A0 = R3.L * R6.L || R4 = [%[u]++];\n\t"
            "R1 = (A1 += R3.L * R6.H), R0 = (A0 -= R3.H * R6.H) || R5 = [%[u]++];\n\t"
            "A1 = R2.H * R6.L, A0 = R2.L * R6.L (IS);\n\t"
            "R3 = (A1 += R2.L * R6.H), R2 = (A0 -= R2.H * R6.H) (IS);\n\t"
            "R2 >>>= 14; R3 >>>= 14; R0 = R0 + R2; R1 = R1 + R3;\n\t"
            "R2 = R4 + R0, R0 = R4 - R0;\n\t"
            "R3 = R5 + R1, R1 = R5 - R1;\n\t"
            "[%[u]-8] = R2; [%[u]-4] = R3; [%[v]-8] = R0;\n\t"
            "2: [%[v]-4] = R1;"
            : [u] "+a"(u), [v] "+a"(v), [t] "+b"(t)
            : [h] "a"(h)
            : "R0","R1","R2","R3","R4","R5","R6","A0","A1","LC1","LT1","LB1","memory");
#else
        for (int j = 0; j < h; ++j) {
            int xr = v[j].r >> 16, xi = v[j].i >> 16;
            int lr = (v[j].r >> 1) & 32767, li = (v[j].i >> 1) & 32767;
            int r = (xr*t[j].r - xi*t[j].i)*2 + ((lr*t[j].r - li*t[j].i) >> 14);
            int i = (xr*t[j].i + xi*t[j].r)*2 + ((lr*t[j].i + li*t[j].r) >> 14);
            v[j] = (wide){u[j].r - r, u[j].i - i};
            u[j] = (wide){u[j].r + r, u[j].i + i};
        }
#endif
}

static void butterflies(wide *a, int b, int h, const packed *w)
{
    if (h == 1) {
        for (int k = 0; k < 2*b; k += 2) {
            wide u = a[k], v = a[k+1];
            a[k] = (wide){u.r + v.r, u.i + v.i};
            a[k+1] = (wide){u.r - v.r, u.i - v.i};
        }
        return;
    }
    for (int k = 0; k < 2*b; k += 2*h)
        span(a+k, a+k+h, w+h, h);
}

#endif
