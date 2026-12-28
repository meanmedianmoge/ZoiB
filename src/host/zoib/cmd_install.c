#include "device.h"
#include "files.h"
#include "result.h"
#include <limits.h>
#include <stdlib.h>

static zoib_result install(struct device *d, const char *path)
{
    struct zoib_blob blob;
    zoib_result rc = load(path, ZOIB_PKG_FILE_LIMIT, &blob);
    if (rc != ZOIB_OK) {
        d->where = NULL;
        return rc;
    }
    d->where = path;
    struct zoib_install_item item;
    rc = zoib_pkg_install(d->session, &blob, &item);
    free((void *)blob.bytes);
    if (rc != ZOIB_OK) return rc;
    const char *action;
    switch (item.action) {
    case ZOIB_UNCHANGED: action = "already active"; break;
    case ZOIB_LOADED: action = "loaded"; break;
    case ZOIB_REPLACED: action = "replaced"; break;
    default: return ZOIB_EBADMSG;
    }
    const struct zoib_live_package *p = &item.package;
    if (printf("%s: %s at %08x, %u bytes\n", p->name.text, action, p->base, p->size) < 0) {
        return ZOIB_EIO;
    }
    return flush_output();
}

static zoib_result run(struct device *d, const struct invocation *cmd)
{
    for (int i = 0; i < cmd->argc; ++i) {
        zoib_result rc = install(d, cmd->argv[i]);
        if (rc != ZOIB_OK) return rc;
    }
    return ZOIB_OK;
}

const struct command cmd_install = {
    .name = "install", .connected = run,
    .operands = (const struct operand[]){ { "<file>", .repeat = INT_MAX }, {0} },
    .summary = "install one or more .zpk packages in RAM",
    .notes = "Install dependencies first. A RAM install lasts until reboot. To load\n"
             "packages at startup, copy matching files to /ZOIB/ on the SD card.",
};
