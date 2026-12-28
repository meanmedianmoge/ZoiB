#ifndef ZASSET_H
#define ZASSET_H
#include "ztypes.h"
#include "zoib_result.h"

/* Linked privately into each SD-backed effect. Exactly one live owner per
 * package. begin/step run in foreground while muted, release also runs on
 * failure or cancellation. step returns an error or sets done (0 to yield,
 * 1 to publish). The file is borrowed until release or asset_drop_file. */
enum { READING, PREPARING, READY };
struct asset_format {
    const char *title, *default_name, *suffix, *empty_notice, *limit_notice;
    int (*accept)(unsigned bytes);
    void (*reset)(zinst_t *inst);
    zoib_result (*begin)(zinst_t *inst, const void *file, unsigned bytes);
    zoib_result (*step)(zinst_t *inst, int *done);
    void (*release)(void);
};
/* Short names are shared by the editor and the reader. The default file
 * has the all-zero stem in saved patches. */
#define ASSET_FILES(heading, stem, ext, plural) \
    .title = heading, .default_name = stem ext, .suffix = ext, \
    .empty_notice = "No " ext " in /ZOIB.\nBACK: return", \
    .limit_notice = "Max 128 " plural ".\nBACK: return"

extern const struct asset_format asset_format;
extern const struct zoib_SCHED_v1 *asset_sched;
zoib_result asset_attach(zinst_t *inst, volatile int *status);
void asset_detach(zinst_t *inst);
/* Optional during step, after copying the last byte needed from the file. */
void asset_drop_file(void);
int asset_can_pick(void);
void asset_selected(void);

/* Stock Edit Module callbacks. */
typedef void (*asset_done)(const uint8_t *opts);
int asset_browsing(void);
int asset_filename(const uint8_t *key, char *out);
int asset_special(zinst_t *inst, int index);
const char *asset_label(int instance, int index, int value);
void asset_pick(zinst_t *inst, int index, asset_done done);
#endif
