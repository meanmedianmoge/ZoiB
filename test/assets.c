/* Exercise the real offline command handlers against the shared SDK. */
#include "device.h"
#include "usage.h"
#include <stdlib.h>

extern const struct command cmd_ir, cmd_nam;
const char root_usage[] = "assets <command> [args]";
const char global_title[] = "Global options";
const struct command cmd_zoib = { .name = "zoib", .options = (const struct option[]){{0}} };
const struct command *const commands[] = { &cmd_ir, &cmd_nam, &cmd_help, NULL };

int device_run(const struct invocation *cmd)
{
    (void)cmd;
    abort();  /* Offline compilation must never open a MIDI session. */
}

int main(int argc, char **argv)
{
    return dispatch(argc - 1, argv + 1);
}
