/*
 * The sub-module picker opens on Shift + an empty key (grid.c).
 *
 * It is a vendor screen built from vendor parts, so it looks and works as
 * the browser lists ("Select Category", "Select Module"):
 *   - fw_screen_set (0x80a84) installs the handlers: knob turn, push, the
 *     buttons (back), the shift keys (fw_browser_shift: help, others to
 *     the default) and the key-mark LEDs (fw_browser_leds: the insert key
 *     in fw_browser_state[0]), as fw_browser_open does;
 *   - the generic list widget draws it (fw_list_draw_p, 0x0106dd14 ->
 *     0x3d510: count, name callback, title, cursor) and moves the cursor
 *     (fw_list_cursor_p, 0x0106dd18), as the browser lists do;
 *   - fw_inst_preview marks the keys that the module under the cursor
 *     takes, as the browser preview does.
 * Picker rows are the registered FIDs in ascending order, then ZoiB actions.
 * Push: fw_module_edit(0, <sub-module descriptor>, key, <its defaults with
 * the raw FID>): the vendor "Edit Module" of an ordinary module opens.
 * Back from the picker goes to categories on ZoiB. Back from a new edit
 * returns to the remembered stock module list (the vendor removes the
 * new instance, then calls fw_browser_open(key, 1)).
 */

#include "zoia.h"
#include "zbase_private.h"

#define BUTTON_BACK 42

static int pick_cursor;
static unsigned pick_fid;
static uint32_t pick_generation;
static const char *pick_title = "ZoiB";
static int push_seen;
static int resume_editing, resume_value;
enum { LOAD_SD = ZMOD_MAX_FID + 1, RESUME_PATCH };

static int pick_rows(void)
{
    return zmod_count() + 2;
}

static const char *pick_name(int i)
{
    const struct zmod *m = zmod_nth(i);
    if (m)
        return m->vdesc.name;
    if (i == zmod_count())
        return "Load modules from SD";
    if (resume_editing)
        return resume_value ? "Resume patch: On" : "Resume patch: Off";
    return zresume_label();
}

static void pick_preview(void)
{
    const struct zmod *m = zmod_nth(pick_cursor);
    uint8_t o[ZOIA_NOPTS];

    pick_fid = m ? m->fid : pick_cursor == zmod_count() ? LOAD_SD : RESUME_PATCH;
    if (!m) {
        fw_ui_mark_clear(0);
        return;
    }

    zmod_defaults(m, o);
    fw_inst_preview(o, &m->vdesc, m->vdesc.flag);
}

static void pick_draw(uint32_t generation)
{
    pick_generation = generation;
    pick_preview();
    fw_list_draw_p(pick_rows(), pick_name, pick_title, pick_cursor);
}

/* A MIDI install can shift a row or replace its descriptor. Refresh the
 * selection by FID and consume this input before accepting another action. */
static int pick_current(void)
{
    uint32_t generation;
    if (zmod_generation(&generation) != ZOIB_OK) {
        return 0;
    }
    if (generation != pick_generation) {
        pick_cursor = pick_fid < LOAD_SD ? zmod_rank(pick_fid) :
                      zmod_count() + (int)(pick_fid - LOAD_SD);
        pick_draw(generation);
        return 0;
    }
    return 1;
}

static void pick_turn(int delta)
{
    if (resume_editing && delta) {
        resume_value = delta > 0;
        zpick_resume_status("Click to save");
        return;
    }
    if (!delta || !pick_current()) {
        return;
    }

    /* The stock step helper narrows the sum to a signed byte. */
    int last = pick_rows() - 1;
    pick_cursor += (int8_t)delta;
    if (pick_cursor < 0) {
        pick_cursor = 0;
    } else if (pick_cursor > last) {
        pick_cursor = last;
    }
    pick_preview();
    fw_list_cursor_p(pick_cursor);
}

int zpick_sd_selected(void)
{
    return fw_screen_turn == (void (*)(void))pick_turn && pick_fid == LOAD_SD;
}

void zpick_sd_status(const char *title)
{
    uint32_t generation;

    if (zpick_sd_selected() && zmod_generation(&generation) == ZOIB_OK) {
        pick_title = title;
        pick_cursor = zmod_count();
        pick_draw(generation);
    }
}

void zpick_resume_status(const char *title)
{
    uint32_t generation;

    if (fw_screen_turn == (void (*)(void))pick_turn && pick_fid == RESUME_PATCH &&
        zmod_generation(&generation) == ZOIB_OK) {
        pick_title = title;
        pick_cursor = zmod_count() + 1;
        pick_draw(generation);
    }
}

static void pick_push(int arg)
{
    int release = arg == 1;
    int seen = push_seen;
    push_seen = !release;

    /* Some encoder events arrive only on release. Accept that event for
     * this setting and consume the release of a press we already saw. */
    if (pick_fid == RESUME_PATCH) {
        if (release && seen)
            return;
        if (resume_editing) {
            resume_editing = 0;
            zresume_set(resume_value);
        } else {
            resume_editing = 1;
            resume_value = zresume_enabled();
            zpick_resume_status("Turn to adjust");
        }
        return;
    }
    if (release || !pick_current())
        return;

    const struct zmod *m = zmod_nth(pick_cursor);
    if (!m) {
        zpick_load_sd();
        return;
    }

    uint8_t o[ZOIA_NOPTS];
    zmod_defaults(m, o);
    fw_module_edit(0, &m->vdesc, fw_browser_state[0], o);
}

static void pick_button(unsigned button, int down)
{
    if (down && button == BUTTON_BACK) {
        if (resume_editing) {
            resume_editing = 0;
            zpick_resume_status("ZoiB");
        } else {
            fw_browser_open(fw_browser_state[0], 0);
        }
    }
}

/* fw_browser_state[0] holds the insert key (the browser, or grid.c). */
void zpick_open(void)
{
    uint32_t generation;
    if (zmod_generation(&generation) != ZOIB_OK) {
        return;
    }
    pick_cursor = 0;
    push_seen = 0;
    resume_editing = 0;
    pick_title = "ZoiB";
    fw_screen_set(pick_turn, pick_push, pick_button, fw_browser_shift, fw_browser_leds, 0);
    pick_draw(generation);
}
