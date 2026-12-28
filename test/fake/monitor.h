/* Native MONITOR and byte-by-byte Z2 router shared by reset and PATCHMID.
 * Only stock hardware, the ROM and the miniz implementation are simulated. */
#ifndef TEST_FAKE_MONITOR_H
#define TEST_FAKE_MONITOR_H
#include "transfer.h"
#include "../stock/monitor.h"
#include "../stock/sd_busy.h"
#define ZHOOK_ENTRY(site, hook)
#include "../../src/firmware/packages/service/monitor/router.c"
#undef ZHOOK_ENTRY
/* zlib pulls in the system reboot() declaration on macOS. */
#define reboot monitor_reboot
#include "../../src/firmware/packages/service/monitor/zmon.c"
#undef reboot

const zinfo_t zoib_info = {0};

static void monitor_boot(void)
{
    stock_monitor_reset();
    stock_sd_busy_reset();
    memset(&zmon_counts, 0, sizeof zmon_counts);
    memset(&router_rx, 0, sizeof router_rx);
    memset(router_handlers, 0, sizeof router_handlers);
    router_request_length = router_reply_length = 0;
    reset_result = ZOIB_OK;
    reset_work = (struct zsched_work){ .run = monitor_reboot };
    zmon_buffered = zmon_continuation = 0;
}

static void monitor_input(const uint8_t *data, size_t n)
{
    midi_length = 0;
    for (size_t i = 0; i < n; ++i) hook_midi_rx(data[i]);
}
#endif
