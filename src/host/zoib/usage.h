#ifndef ZOIB_CLI_USAGE_H
#define ZOIB_CLI_USAGE_H
#include "commands.h"

enum help_mode help_token(const struct invocation *, const char *word);
void command_index(FILE *);
void describe(FILE *, struct path);
void manual_start(FILE *);
void manual_commands(FILE *);
#endif
