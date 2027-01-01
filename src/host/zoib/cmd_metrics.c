#include "device.h"

static zoib_result print_metric(void *ctx, const struct zoib_metric *m)
{
    (void)ctx;
    int n = m->instance ? printf("%s.%s %u %u:%u %s\n", m->package.text, m->name.text, m->module, m->page,
                                 m->cell, m->value.text)
                        : printf("%s.%s %s\n", m->package.text, m->name.text, m->value.text);
    return n < 0 ? ZOIB_EIO : ZOIB_OK;
}

static zoib_result metrics(struct device *d, const struct invocation *cmd)
{
    return zoib_metrics(d->session, cmd->argc ? cmd->argv[0] : NULL, print_metric, NULL);
}

const struct command cmd_metrics = {
    .name = "metrics", .connected = metrics, .summary = "package and live module metrics",
    .notes = "Missing services are skipped.\n"
             "POWF and SRAM report counters. NAM and CONV use PATCHMID CV outputs.\n"
             "Instance rows include the graph index and page:cell, all zero based.",
    .operands = (const struct operand[]){ { "<filter>", .summary = "Case-insensitive substring of PACKAGE.name.", .optional = 1 }, {0} },
};
