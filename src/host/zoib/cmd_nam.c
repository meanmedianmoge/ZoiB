#include "asset.h"
#include <stdlib.h>

static int peak(struct invocation *cmd, const struct option *o, const char *value)
{
    char *end;
    double db = strtod(value, &end);
    if (end == value || *end || !(db >= o->lo && db <= o->hi)) return 0;
    struct zoib_setting *setting = cmd->local;
    *setting = (struct zoib_setting){ "peak-db", db };
    return 1;
}

static const struct option options[] = {
    { "--peak-db", "<dBFS>", "Expected input peak", "0", .lo = -18, .hi = 0, .scale = 1, .parse = peak },
    {0}
};

static int filename(struct invocation *cmd, int index)
{
    return asset_filename(ZOIB_ASSET_NAM, "MODEL.ZNA", cmd, index);
}

static int compile(const struct invocation *cmd)
{
    return asset_compile(ZOIB_ASSET_NAM, cmd, cmd->local);
}

static const char notes[] =
    "48 kHz A2-Lite or a container with one Lite model.\n"
    "Use --peak-db -12 only if the signal at the NAM input stays below -12 dBFS.\n"
    "This improves quiet-signal precision. Louder peaks may clip internally.\n"
    "Copy the result to /ZOIB/ on your SD card.";
static const struct command children[] = {
    { .name = "compile", .run = compile, .detail = notes, .options = options,
      .operands = (const struct operand[]){
          { "<capture.nam>", .summary = "Input NAM capture." }, { "<file.ZNA>", .summary = "Compiled NAM model.", .parse = filename }, {0} },
      .summary = "prepare a new A2-Lite file for SD" },
    {0}
};

const struct command cmd_nam = {
    .name = "nam", .size = sizeof(struct zoib_setting), .summary = "compile A2-Lite model",
    .notes = notes, .children = children,
};
