#include "asset.h"

static int filename(struct invocation *cmd, int index)
{
    return asset_filename(ZOIB_ASSET_IR, "HALL.ZIR", cmd, index);
}

static int compile(const struct invocation *cmd)
{
    return asset_compile(ZOIB_ASSET_IR, cmd, NULL);
}

static const char notes[] =
    "8-192 kHz WAV, max 30 s and 64 MiB. Output is up to 4 s at 48 kHz.\n"
    "Copy the result to /ZOIB/ on your SD card.";
static const struct command children[] = {
    { .name = "compile", .run = compile, .detail = notes,
      .operands = (const struct operand[]){
          { "<impulse.wav>", .summary = "Input impulse response." }, { "<file.ZIR>", .summary = "Compiled impulse response.", .parse = filename }, {0} },
      .summary = "prepare a new IR file for SD" },
    {0}
};

const struct command cmd_ir = {
    .name = "ir", .summary = "compile impulse response", .notes = notes, .children = children,
};
