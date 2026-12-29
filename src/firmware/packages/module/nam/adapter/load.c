#include "nam.h"

static int accept(unsigned bytes) { return bytes == sizeof(struct nam_file); }

static zoib_result begin(zinst_t *inst, const void *data, unsigned bytes)
{
    struct nam_state *s = inst->state;
    if (!accept(bytes)) return ZOIB_EBADMSG;
    struct nam_file *file = nam_storage(s);
    memcpy(file, data, bytes);
    zoib_result r = nam_prepare(&s->model, file);
    if (r != ZOIB_OK) return r;
    nam_fast_clear(s->fast);
    memset(&s->history, 0, sizeof s->history);
    return ZOIB_OK;
}

const struct asset_format asset_format = {
    ASSET_FILES("NAM", "MODEL", ".ZNA", "models"),
    .accept = accept, .begin = begin
};
