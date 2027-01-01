/* Host version of the PATCHMID package with stock UI globals and zlib. */
#ifndef TEST_FAKE_PATCHMID_H
#define TEST_FAKE_PATCHMID_H
#include "transfer.h"
#include "zpackage.h"

#ifndef TEST_STOCK_PATCH_H
static unsigned fake_slot = 40;
static unsigned fw_current_slot(void) { return fake_slot; }
static unsigned fw_graph_busy(void) { return 0; }
static void fw_jack_turn(void) {}
static void (*fw_screen_turn)(void);
static unsigned fw_load_state, fw_sort_index, fw_dsp_meter = 800, fw_dsp_cycles = 235930;
#endif

/* Stock miniz takes a 32-bit output length even on a 64-bit test host. */
static int mz_compress(uint8_t *out, unsigned *length, const uint8_t *in, unsigned size)
{
    uLongf n = *length;
    int rc = compress(out, &n, in, size);
    *length = (unsigned)n;
    return rc;
}

#define zoib_init patchmid_init
#include "../../src/firmware/packages/service/patchmid/patchmid.c"
#undef zoib_init
#endif
