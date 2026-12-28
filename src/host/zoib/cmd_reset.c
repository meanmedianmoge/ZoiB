#include "device.h"

static zoib_result reset(struct device *d, const struct invocation *cmd)
{
    (void)cmd;
    d->where = "reset";
    return zoib_reset(d->session);
}

const struct command cmd_reset = {
    .name = "reset", .connected = reset,
    .summary = "reboot the pedal",
    .notes = "Save the patch and wait for SD activity to finish first. Reboot interrupts\n"
             "audio and discards unsaved edits and RAM-only package installs.\n"
             "The CLI sends reset once and checks for restart for about 30 seconds.\n"
             "After a timeout, check the pedal with zoib status before trying again.",
};
