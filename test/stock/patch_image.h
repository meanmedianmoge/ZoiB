/* Stock SAVE/LOAD callbacks for a fixed, already sorted LFO -> oscillator.
 * The firmware owns validation, guard calculation, teardown and recovery. */
static uint32_t mz_adler32(uint32_t sum, const uint8_t *p, unsigned n)
{
    return adler32(sum, p, n);
}

static void fw_decode_opts(const uint8_t *a, uint8_t *b, const zdesc_t *d)
{
    assert(!d->nopts);
    memcpy(b, a, ZOIA_NOPTS);
}

static zlist_t *fw_sorted(zlist_t *list, int (*before)(const void *, const void *))
{
    (void)before;
    return list;
}

static void fw_free_nodes(zlist_t **list) { *list = NULL; }

zlist_t *fw_list_append(zlist_t **head, void *item)
{
    static zlist_t temp[3];
    unsigned index = item == &modulator ? 0 : item == &osc ? 1 : 2;
    assert(index != 2 || item == &connection);
    while (*head) head = &(*head)->next;
    temp[index] = (zlist_t){.item = item};
    return *head = &temp[index];
}

static const char *fw_patch_name(unsigned slot, int live)
{
    assert(slot == live_slot && live);
    return live_name;
}

static void fw_patch_set_name(unsigned slot, int live, const char *name)
{
    assert(slot == live_slot && live);
    memcpy(live_name, name, sizeof live_name);
    ++published;
}

static const char *fw_page_name(unsigned i) { assert(!i); return "Page"; }
static void fw_set_page_name(unsigned i, const char *name) { assert(!i && !strcmp(name, "Page")); }
static void fw_set_page(unsigned i) { assert(!i); }
static void fw_legacy_color(zinst_t *m) { assert(m->color <= 15); }

static unsigned fw_encode_module(zinst_t *m, unsigned *p, unsigned size)
{
    assert(size >= 16 && (m == &osc || m == &modulator));
    p[0] = 16;
    p[1] = m->desc->id;
    p[3] = m->page;
    p[4] = m->color;
    p[5] = m->key;
    if (m == &osc) {
        p[6] = 1;
        p[7] = sizeof osc_state;
        p[10] = frequency.knob;
        p[11] = osc_state;
    } else {
        p[7] = sizeof lfo_state;
        memcpy(p + 10, lfo_state, sizeof lfo_state);
    }
    return p[0];
}

static unsigned fw_encode_wires(unsigned *p, zlist_t *wires, zlist_t *mods)
{
    assert(mods == &mod_node && !!wires == connected);
    *p = connected;
    if (!connected) return 1;
    assert(wires->item == &connection && connection.source == &output_jack &&
           connection.target == &frequency);
    p[1] = 0;
    p[2] = 3;
    p[3] = 1;
    p[4] = 0;
    p[5] = connection.strength;
    return 6;
}

static unsigned fw_encode_stars(unsigned *p, zlist_t *mods, zlist_t *wires)
{
    (void)mods;
    (void)wires;
    *p = 0;
    return 1;
}

static unsigned fw_decode_stars(unsigned *p, zlist_t *mods, zlist_t *wires)
{
    (void)mods;
    (void)wires;
    assert(!*p);
    return 1;
}

static void fw_clear_graph(void (*done)(void))
{
    assert(!clear_done && done);
    ++clears;
    clear_done = done;
}

static unsigned fw_patch_load_module(zinst_t **m, unsigned *p, uint8_t *ok)
{
    assert(!modules && p[0] == 16);
    if (p[1] == oscillator.id) {
        *m = &osc;
        frequency.knob = p[10];
        osc_state = p[11];
    } else {
        assert(p[1] == lfo.id);
        *m = &modulator;
        memcpy(lfo_state, p + 10, sizeof lfo_state);
    }
    (*m)->key = p[5];
    (*m)->page = p[3];
    *ok = 1;
    return p[0];
}

static void fw_inst_free(zinst_t *m)
{
    assert(!modules && (m == &osc || m == &modulator));
    ++discarded;
}

static unsigned fw_decode_wire(void **w, unsigned *p, zlist_t *mods)
{
    assert(mods->item == &modulator && mods->next->item == &osc);
    assert(!p[0] && p[1] == 3 && p[2] == 1 && !p[3]);
    *w = fw_wire_new(&output_jack, &frequency);
    fw_set_strength(*w, p[4]);
    return 5;
}
