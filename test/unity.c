/* Model the stock Q29 unity multiply with signed floor division. */
#include <assert.h>
#include <stdint.h>
#include "../src/firmware/packages/system/unity/unity.c"

static int32_t quarter(int32_t x)
{
    return x / 4 - (x % 4 < 0);
}

static int32_t clamp(int64_t x)
{
    return x > INT32_MAX ? INT32_MAX : x < INT32_MIN ? INT32_MIN : (int32_t)x;
}

int main(void)
{
    static const int32_t edges[] = {
        INT32_MIN, INT32_MIN + 1, -7, -4, -3, -1, 0, 1, 3, 4, 7, INT32_MAX
    };
    int32_t src[ZOIA_BLOCK], dst[ZOIA_BLOCK], expected[ZOIA_BLOCK];
    zlist_t next = {0};
    uint32_t seed = 1;
    for (unsigned pass = 0; pass < 128; ++pass) {
        for (unsigned i = 0; i < ZOIA_BLOCK; ++i) {
            seed = seed * 1664525u + 1013904223u;
            src[i] = i < sizeof edges / sizeof *edges ? edges[i] : (int32_t)seed;
            expected[i] = quarter(src[i]);
        }
        assert(unity_mix(src, 1, NULL, dst) == 0x2bf10);
        for (unsigned i = 0; i < ZOIA_BLOCK; ++i) assert(dst[i] == expected[i] * 4);

        /* A first cable with more sources overwrites the prior destination.
         * Saturate after each addition, including before a polarity reversal. */
        assert(unity_mix(src, 1, &next, dst) == 0x2be50);
        for (unsigned i = 0; i < ZOIA_BLOCK; ++i) assert(dst[i] == expected[i]);
        for (unsigned j = 0; j < 10; ++j) {
            if (j == 5)
                for (unsigned i = 0; i < ZOIA_BLOCK; ++i) src[i] = ~src[i];
            assert(unity_mix(src, 0, j == 9 ? NULL : &next, dst) == 0x2be50);
            for (unsigned i = 0; i < ZOIA_BLOCK; ++i) {
                expected[i] = clamp((int64_t)expected[i] + quarter(src[i]));
                assert(dst[i] == expected[i]);
            }
        }
    }
    return 0;
}
