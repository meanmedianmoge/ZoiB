#include "device.h"
#include "files.h"
#include "graph.h"
#include <stdlib.h>

static int topic(int argc, char **argv)
{
    const char *problem;
    if (patch_guide(NULL, argc, argv, &problem) == ZOIB_OK) return 0;
    fprintf(stderr, "error: %s\n", problem);
    return 2;
}

static zoib_result edit(struct device *d, const struct invocation *cmd)
{
    (void)cmd;
    return patch_session(d->patch, d->session);
}

static zoib_result get(struct device *d, const struct invocation *cmd)
{
    uint8_t bytes[ZOIB_PATCH_SIZE];
    zoib_result rc = zoib_patch_get(d->patch, bytes, sizeof bytes);
    if (rc != ZOIB_OK) return rc;
    d->where = NULL;
    return save(cmd->argv[0], bytes, sizeof bytes, 0);
}

static zoib_result put(struct device *d, const struct invocation *cmd)
{
    struct zoib_blob data;
    zoib_result rc = load(cmd->argv[0], ZOIB_PATCH_SIZE, &data);
    if (rc != ZOIB_OK) {
        d->where = NULL;
        return rc;
    }
    rc = zoib_patch_put(d->patch, data.bytes, data.size);
    free((void *)data.bytes);
    return rc;
}

static const char transfer[] =
    "Return to the patch grid and leave the controls alone during transfer.\n"
    "Use Save on the pedal to keep changes.";

static const struct operand file[] = { { "<file>", .summary = "Local file path." }, {0} };
static const struct command children[] = {
    { .name = "get", .connected = get, .operands = file,
      .summary = "write the live patch to a 32768-byte file, overwriting the target",
      .detail = transfer },
    { .name = "put", .connected = put, .operands = file,
      .summary = "replace the live patch from a trusted 32768-byte file, discarding unsaved edits",
      .detail = transfer },
    {0}
};

const struct command cmd_patch = {
    .name = "patch", .connected = edit, .service = LIVE_PATCH, .topic = topic,
    .summary = "read commands from stdin and write patch events to stdout",
    .notes = "Requires MONITOR, ZBASE and PATCHMID. Live edits work in the\n"
             "patch and page lists and while inspecting a jack. Finish or cancel\n"
             "the module option editor before changing modules or connections.\n"
             "Return to the patch grid for get and put. Neither command saves a slot.\n"
             "Use Save on the pedal to keep changes. For offline help, run\n"
             "zoib help patch commands.",
    .brief = "live editing and transfer; see zoib help patch for the editor and modules",
    .children = children,
};
