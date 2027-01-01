#include "usage.h"
#include <string.h>

static const struct option options[] = {
    { "--all", NULL, "list all commands", .alias = "-a", .help = HELP_ALL },
    {0}
};

/* Help modifies the target path instead of consuming it as operands. */
enum help_mode help_token(const struct invocation *cmd, const char *word)
{
    if (!cmd->argc && !(cmd->help & HELP) && !strcmp(word, cmd_help.name)) return HELP;
    if (cmd->path.command == &cmd_zoib && !strcmp(word, "--help-all")) return HELP_ALL;
    return EXECUTE;
}

static int run(const struct invocation *cmd)
{
    if (cmd->help & HELP_ALL) command_index(stdout);
    else describe(stdout, cmd->path);
    return 0;
}

const struct command cmd_help = {
    .name = "help", .audience = HIDDEN, .run = run, .options = options,
};
