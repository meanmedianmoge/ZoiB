#include "usage.h"
#include "result.h"

static int run(const struct invocation *cmd)
{
    if (!check_commands()) {
        diagnose(cmd->path.command->name, ZOIB_EINVAL);
        return 1;
    }
    printf("## SYNOPSIS\n\n    %s\n    %s\n", root_usage, help_usage);
    option_help(stdout, &(struct path){ NULL, &cmd_help }, MARKDOWN);
    puts("\nReplace `<name>` with a value. Brackets mark optional arguments,\n"
         "a vertical bar separates alternatives and `...` allows repetition.\n"
         "Omit the brackets and angle brackets when typing a command. Pass\n"
         "option values as `--name value` or `--name=value`. Use `--` before\n"
         "a filename that starts with a dash.");
    section("Getting started");
    puts("\nUse `zoib` to inspect a pedal, control its panel and edit the active patch.\n"
         "For MIDI requests, boot ZoiB with MONITOR active. Run `zoib midi list`,\n"
         "choose the pedal's port and check the active packages with `zoib status`.\n"
#ifdef _WIN32
         "Use the input ID from the pedal followed by the output ID to the pedal.\n"
         "Replace 2 and 10 with the IDs from your list.\n\n"
         "    .\\zoib.exe --dev winmm:2,10 status\n\n"
         "Set `ZOIB_DEV` to reuse the pair. Windows requires an explicit selection.\n"
         "Use `zoib help` or `zoib help patch commands` offline.\n"
#elif defined(__APPLE__)
         "Select the CoreMIDI input from the pedal and output to the pedal.\n"
         "Replace both example IDs, keeping any minus signs.\n\n"
         "    ./zoib-macos --dev coremidi:-123,456 status\n\n"
         "Set `ZOIB_DEV` to reuse the pair. Use `./zoib-macos help` offline.\n"
#else
         "Substitute your device path in this example.\n\n"
         "    zoib --dev /dev/snd/midiC1D0 status\n\n"
         "Set `ZOIB_DEV` to reuse that port. With no selection the CLI uses the first\n"
         "raw MIDI port. Use `zoib help` or `zoib help patch commands` offline.\n"
#endif
         "NAM and IR compilation also work without a pedal.");
    section(global_title);
    option_help(stdout, &(struct path){ NULL, &cmd_zoib }, MARKDOWN);
    all_commands(MARKDOWN);
    section("Exit status");
    puts("\n* `0` Success. In an interactive patch session, check each response for\n"
         "  `error` or `busy` even if the process exits successfully.\n"
         "* `1` I/O, transport or other failure.\n"
         "* `2` Invalid command or argument, including an out-of-range file size.\n"
         "* `3` Reply timeout. Check the pedal before repeating a write.\n"
         "* `4` Request refused, resource busy, missing package or unsupported input.\n"
         "* `5` Integrity check failed.");
    return 0;
}

const struct command cmd_manual = {
    .name = "manual", .audience = HIDDEN, .run = run,
};
