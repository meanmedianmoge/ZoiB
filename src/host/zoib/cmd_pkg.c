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

static zoib_result interface_row(void *context, const struct zoib_pkg_interface *id)
{
    return fprintf(context, "%-9s %s v%u (%u slot%s)\n", id->provided ? "provides" : "requires",
                   id->name.text, id->version, id->slots, id->slots == 1 ? "" : "s") < 0 ? ZOIB_EIO : ZOIB_OK;
}

static int info(const struct invocation *cmd)
{
    const char *path = cmd->argv[0];
    struct zoib_blob blob;
    zoib_result rc = load(path, ZOIB_PKG_FILE_LIMIT, &blob);
    if (rc != ZOIB_OK) return exit_code(rc);
    struct zoib_package_info pkg;
    rc = zoib_pkg_info_with_interfaces(&blob, &pkg, interface_row, stdout);
    free((void *)blob.bytes);
    if (rc != ZOIB_OK) {
        diagnose(path, rc);
        return exit_code(rc);
    }
    printf("name      %s\nkind      %s\nfile      %u bytes\nRAM       %u bytes\n"
           "CRC32     %08x\nAdler32   %08x\nresident  ",
           pkg.name.text, pkg.kind.text, pkg.size, pkg.image_size, pkg.crc, pkg.checksum);
    for (size_t i = 0; i < sizeof pkg.build_id; ++i) printf("%02x", pkg.build_id[i]);
    printf("\nfixups    %u\nhooks     %u\n", pkg.fixups, pkg.hooks);
    return ferror(stdout) ? exit_code(ZOIB_EIO) : 0;
}

const struct command cmd_pkg = {
    .name = "pkg", .summary = "inspect packages or load them into RAM",
    .children = (const struct command[]){
        { .name = "info", .run = info, .summary = "inspect a local .zpk file offline",
          .notes = "Check metadata and checksums without MIDI. Each required interface\n"
                   "needs a provider with the same name, version and slot count.\n"
                   "The loader makes the final compatibility checks.",
          .example = "zoib pkg info extras/plan.zpk",
          .operands = (const struct operand[]){ { "<file>", .summary = "Local .zpk file." }, {0} } },
        { .name = "load", .connected = run, .summary = "load .zpk files into RAM until reboot",
          .operands = (const struct operand[]){
              { "<file>", .repeat = INT_MAX, .summary = "Local .zpk files in load order, dependencies first." }, {0} },
          .notes = "The alias 'zoib install' also loads packages into RAM. For startup,\n"
                   "copy matching files to /ZOIB/ on the SD card." },
        {0}
    }
};
