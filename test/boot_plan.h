/* Stage 1 integration for zpk.c. Use the real discovery callbacks, resolver,
 * scheduler, metadata checks, loader and binder. Replace SD and the install.c
 * address bookkeeping: host pointers cannot live in 32-bit pedal links. */
enum { MAX_FILES = 8 };
static struct {
    unsigned prefixes[512];
    struct zgraph_node nodes[MAX_FILES];
} arena;

static void fw_display_send(unsigned cmd, unsigned size, const void *data, unsigned arg)
{
    assert(cmd == 0x11 && size == 32 && data && !arg);
}

#define zoib_load_base arena.prefixes
#include "../src/firmware/boot/stage1.c"
#undef zoib_load_base

static struct {
    struct pkg files[MAX_FILES];
    unsigned count, order[MAX_FILES];
    unsigned reads, installs, active;
    unsigned current;
    uint8_t loaded[MAX_FILES][1024];
    uint8_t scratch[1024];
} card;

zoib_result zoib_sd_discover(zoib_sd_visit_fn visit, void *context, unsigned *out)
{
    struct sd_boot *boot = context;
    boot->high = (address_t)(arena.nodes + card.count);
    for (unsigned i = 0; i < card.count; ++i) {
        unsigned id = card.order[i];
        const struct pkg *p = &card.files[id];
        struct zoib_sd_file f = {.first_cluster = id, .size = p->size};
        memcpy(f.name, p->b + ZPK_NAME_OFFSET, sizeof f.name);
        zoib_result rc = visit(context, &f);
        if (rc != ZOIB_OK) return rc;
    }
    *out = card.count;
    return ZOIB_OK;
}

enum change { UNCHANGED, PREFIX_RACE, NEW_HEADER, NEW_CONTRACT, BAD_METADATA, BAD_BODY };
static enum change reread;

zoib_result zoib_sd_read_prefix(const struct zoib_sd_file *file, void *dst, unsigned length)
{
    assert(length <= file->size);
    memcpy(dst, card.files[file->first_cluster].b, length);
    if (!file->first_cluster && reread == PREFIX_RACE && length > ZPK_HEADER)
        ((uint8_t *)dst)[ZPK_NAME_OFFSET] = 'Z';
    return ZOIB_OK;
}

void zoib_install_start(void) {}

zoib_result zoib_install_target(const uint8_t header[ZPK_HEADER], uint8_t **file, uint32_t high)
{
    (void)high;
    assert(get32(header + ZPK_SIZE_OFFSET) <= sizeof card.scratch);
    *file = card.scratch;
    return ZOIB_OK;
}


zoib_result zoib_sd_read_package(const struct zoib_sd_file *file, void *dst, unsigned capacity)
{
    unsigned id = file->first_cluster;
    const struct pkg *p = &card.files[id];
    assert(dst == card.scratch && capacity == p->size && !(card.reads & (1u << id)));
    card.current = id;
    card.reads |= 1u << id;
    memcpy(dst, p->b, p->size);
    if (!id) {
        uint8_t *bytes = dst;
        switch (reread) {
        case UNCHANGED: break;
        case PREFIX_RACE: abort(); /* refused before the full read */
        case NEW_HEADER: {
            struct pkg replacement = *p;
            replacement.b[ZPK_NAME_OFFSET] = 'Z';
            seal(&replacement); /* a valid, same-sized replacement */
            memcpy(dst, replacement.b, replacement.size);
            break;
        }
        /* Leave the original header intact to isolate the contract comparison.
         * A checksum check alone would fail later, at LOAD rather than RECHECK. */
        case NEW_CONTRACT: bytes[ZPK_CONTRACT_HEADER] = 'Z'; break;
        case BAD_METADATA: bytes[ZPK_MAGIC_OFFSET] ^= 1; break;
        case BAD_BODY: bytes[p->body + 12] ^= 1; break;
        }
    }
    return ZOIB_OK;
}

zoib_result zoib_package_open(struct zoib_package *out, const void *bytes, unsigned size)
{
    zoib_result rc = zpk_parse_metadata(bytes, size, size, zoib_info.build_id, &out->meta);
    if (rc == ZOIB_OK) out->bytes = bytes;
    return rc;
}

/* Use native-sized import slots. Never execute the fixture's target code. */
zoib_result zoib_install(const struct zoib_package *package, const uint32_t *crc, uint32_t high,
                         uint32_t *destination, enum zoib_stage1_error_stage *stage)
{
    (void)high;
    unsigned id = card.current;
    assert(!crc && package->bytes == card.scratch);
    card.installs |= 1u << id;
    zoib_result rc = zpk_load(package->bytes, package->meta.size, zoib_info.build_id,
                              card.loaded[id], sizeof card.loaded[id], BASE + id * 1024,
                              &zoib_package_platform, &layout);
    if (rc != ZOIB_OK) {
        *stage = ZOIB_DETAIL_LOAD;
        return rc;
    }

    const struct zpk_contract *c = &package->meta.contract;
    struct zoib_publication pub = {.id = id + 1};
    init_result = !memcmp(package->meta.name.text, "FAIL", 4) ? ZOIB_EBUSY : ZOIB_OK;
    unsigned before = fake_resident.publications;
    rc = zoib_bind(&pub, c, imports, init, NULL, NULL);
    if (rc != ZOIB_OK) {
        assert(fake_resident.publications == before);
        *stage = ZOIB_DETAIL_BIND;
        return rc;
    }
    assert(fake_resident.publications == before + 1 && fake_resident.published == pub.id);
    card.active |= 1u << id;
    for (unsigned i = 0; i < c->provides; ++i) {
        assert(fake_resident.nprovider < 2);
        struct zoib_provider *provider = &fake_resident.providers[fake_resident.nprovider++];
        zpk_interface_at(c->interfaces, i, &provider->id);
        provider->table = foo_table;
    }
    *destination = BASE + id * 1024;
    return ZOIB_OK;
}

static void directory(const struct spec *specs, unsigned count)
{
    assert(count <= MAX_FILES);
    card.count = count;
    reread = UNCHANGED;
    for (unsigned i = 0; i < count; ++i) {
        build(&card.files[i], &specs[i]);
        card.order[i] = i;
    }
}

static void start_boot(void)
{
    fake_resident_reset();
    card.active = card.reads = card.installs = 0;
    zoib_stage1_status = ZOIB_STAGE1_WAITING;
    zoib_stage1_start();
}

/* Locate the diagnostic by stable file identity, never discovery position. */
static const struct zgraph_node *row(unsigned id)
{
    for (unsigned i = 0; i < card.count; ++i) {
        if (arena.nodes[i].file.first_cluster == id) return &arena.nodes[i];
    }
    abort();
}

static int next_order(void)
{
    unsigned *a = card.order, n = card.count, i = n - 1;
    while (i && a[i - 1] > a[i]) --i;
    if (!i) return 0;
    unsigned j = n - 1;
    while (a[j] < a[i - 1]) --j;
    unsigned temp = a[j];
    a[j] = a[i - 1];
    a[i - 1] = temp;
    for (j = n - 1; i < j; ++i, --j) {
        temp = a[i];
        a[i] = a[j];
        a[j] = temp;
    }
    return 1;
}

struct expected_row {
    unsigned result, attempt, stage;
    zoib_result detail;
};

static int check_orders(const struct expected_row *expected, unsigned permutations)
{
    unsigned runs = 0;
    do {
        start_boot();
        ASSERT_EQ(ZOIB_STAGE1_ACTIVE, zoib_stage1_status);
        ASSERT_EQ(card.count, zoib_stage1_discovered);
        unsigned loaded = 0;
        for (unsigned i = 0; i < card.count; ++i) {
            const struct zgraph_node *n = row(i);
            const struct expected_row *e = &expected[i];
            int active = e->result == ZGRAPH_LOADED;
            ASSERT_MEM_EQ(card.files[i].b + ZPK_NAME_OFFSET, n->file.name, ZPK_NAME_SIZE);
            ASSERT_EQ(e->result, n->result);
            ASSERT_EQ(e->attempt, n->attempt);
            ASSERT_EQ(e->stage, n->error_stage);
            ASSERT_RC(e->detail, n->detail);
            ASSERT_EQ(active, !!n->destination);
            ASSERT_EQ(active, !!(card.active & (1u << i)));
            ASSERT_EQ(!!e->attempt, !!(card.reads & (1u << i)));
            loaded += active;
        }
        ASSERT_EQ(loaded, fake_resident.publications);
        ++runs;
    } while (next_order());
    ASSERT_EQ(permutations, runs);
    PASS();
}

TEST boot_order_and_failures_are_independent_of_directory_order(void)
{
    static const struct spec files[] = {
        {.name="BASE", .provides={{"API",1,1}}},
        {.name="ALPHA", .requires={{"API",1,1}}},
        {.name="SOLO"},
        {.name="FAIL", .provides={{"BAD",1,1}}},
        {.name="CHILD", .requires={{"BAD",1,1}}},
        {.name="LOOPA", .provides={{"A",1,1}}, .requires={{"B",1,1}}},
        {.name="LOOPB", .provides={{"B",1,1}}, .requires={{"A",1,1}}},
        {.name="TAIL", .requires={{"B",1,1}}},
    };
    static const struct expected_row expected[] = {
        {ZGRAPH_LOADED,1,0,0}, {ZGRAPH_LOADED,2,0,0}, {ZGRAPH_LOADED,4,0,0},
        {ZGRAPH_LOAD_FAILED,3,ZOIB_DETAIL_BIND,ZOIB_EBUSY}, {ZGRAPH_BLOCKED,0,0,0},
        {ZGRAPH_CYCLE,0,0,0}, {ZGRAPH_CYCLE,0,0,0}, {ZGRAPH_BLOCKED,0,0,0},
    };
    directory(files, 8);
    return check_orders(expected, 40320);
}

TEST competing_providers_and_duplicate_names_have_no_winner(void)
{
    static const struct spec files[] = {
        {.name="ONE", .provides={{"FOO",1,1}}},
        {.name="TWO", .provides={{"FOO",2,1}}},
        {.name="USER", .requires={{"FOO",1,1}}},
        {.name="COPY"}, {.name="COPY"}, {.name="SOLO"},
    };
    static const struct expected_row expected[] = {
        {ZGRAPH_INTERFACE_ERROR,0,ZOIB_DETAIL_RESOLVE,ZOIB_EPROVIDER},
        {ZGRAPH_INTERFACE_ERROR,0,ZOIB_DETAIL_RESOLVE,ZOIB_EPROVIDER},
        {ZGRAPH_INTERFACE_ERROR,0,ZOIB_DETAIL_RESOLVE,ZOIB_EPROVIDER},
        {ZGRAPH_DUPLICATE_NAME,0,0,0}, {ZGRAPH_DUPLICATE_NAME,0,0,0},
        {ZGRAPH_LOADED,1,0,0},
    };
    directory(files, 6);
    return check_orders(expected, 720);
}

TEST missing_and_incompatible_dependencies_block_their_consumers(void)
{
    static const struct spec files[] = {
        {.name="BASE", .provides={{"API",1,1}}},
        {.name="OLD", .requires={{"API",2,1}}},
        {.name="BROKEN", .provides={{"MID",1,1}}, .requires={{"ABSENT",1,1}}},
        {.name="CHILD", .provides={{"NEXT",1,1}}, .requires={{"MID",1,1}}},
        {.name="LEAF", .requires={{"NEXT",1,1}}},
    };
    static const struct expected_row expected[] = {
        {ZGRAPH_LOADED,1,0,0},
        {ZGRAPH_INTERFACE_ERROR,0,ZOIB_DETAIL_RESOLVE,ZOIB_EABI},
        {ZGRAPH_INTERFACE_ERROR,0,ZOIB_DETAIL_RESOLVE,ZOIB_EMISSING},
        {ZGRAPH_BLOCKED,0,0,0}, {ZGRAPH_BLOCKED,0,0,0},
    };
    directory(files, 5);
    return check_orders(expected, 120);
}

TEST changed_discovery_header_never_reaches_full_read(void)
{
    static const struct spec files[] = {
        {.name="ROOT", .provides={{"API",1,1}}},
        {.name="USER", .requires={{"API",1,1}}},
    };
    directory(files, 2);
    reread = PREFIX_RACE;
    start_boot();
    ASSERT_EQ(ZOIB_STAGE1_ALL_FAILED, zoib_stage1_status);
    ASSERT_EQ(ZGRAPH_MALFORMED, row(0)->result);
    ASSERT_EQ(ZOIB_DETAIL_RECHECK, row(0)->error_stage);
    ASSERT_RC(ZOIB_ESTALE, row(0)->detail);
    ASSERT_EQ(ZGRAPH_INTERFACE_ERROR, row(1)->result);
    ASSERT_RC(ZOIB_EMISSING, row(1)->detail);
    ASSERT(!card.reads && !card.installs && !card.active && !fake_resident.publications);
    reread = UNCHANGED;
    start_boot();
    ASSERT_EQ(3u, card.active);
    ASSERT_EQ(2u, fake_resident.publications);
    PASS();
}

TEST refused_reread_never_publishes(enum change change)
{
    static const struct spec files[] = {
        {.name="ROOT", .provides={{"API",1,1}}},
        {.name="USER", .requires={{"API",1,1}}},
        {.name="ALONE", .provides={{"KEEP",1,1}}},
    };
    directory(files, 3);
    reread = change;
    start_boot();
    ASSERT_EQ(ZOIB_STAGE1_ACTIVE, zoib_stage1_status);
    ASSERT_EQ(ZGRAPH_LOADED, row(2)->result);
    ASSERT_EQ(1u, row(2)->attempt);
    ASSERT_EQ(2u, row(0)->attempt);
    ASSERT_EQ(ZGRAPH_LOAD_FAILED, row(0)->result);
    ASSERT_EQ(change == BAD_BODY ? ZOIB_DETAIL_LOAD : ZOIB_DETAIL_RECHECK, row(0)->error_stage);
    zoib_result expected = change == BAD_BODY ? ZOIB_EINTEGRITY :
                           change == BAD_METADATA ? ZOIB_EBADMSG : ZOIB_ESTALE;
    ASSERT_RC(expected, row(0)->detail);
    ASSERT_EQ(0u, row(0)->destination);
    ASSERT_EQ(ZGRAPH_BLOCKED, row(1)->result);
    ASSERT_EQ(0u, row(1)->attempt);
    ASSERT_EQ(5u, card.reads); /* Both ALONE and ROOT reached provisional storage. */
    ASSERT_EQ(change == BAD_BODY ? 5u : 4u, card.installs);
    ASSERT_EQ(4u, card.active);
    ASSERT_EQ(1u, fake_resident.publications);
    ASSERT_EQ(3u, fake_resident.published);
    ASSERT_EQ(1u, fake_resident.nprovider);
    ASSERT_MEM_EQ("KEEP", fake_resident.providers[0].id.name.text, 4);

    /* A new boot with the original bytes can satisfy the same consumer. */
    reread = UNCHANGED;
    start_boot();
    ASSERT_EQ(7u, card.active);
    ASSERT_EQ(3u, fake_resident.publications);
    ASSERT_EQ(ZGRAPH_LOADED, row(1)->result);
    ASSERT_EQ(3u, row(1)->attempt);
    PASS();
}

SUITE(boot_plan)
{
    RUN_TEST(boot_order_and_failures_are_independent_of_directory_order);
    RUN_TEST(competing_providers_and_duplicate_names_have_no_winner);
    RUN_TEST(missing_and_incompatible_dependencies_block_their_consumers);
    RUN_TEST(changed_discovery_header_never_reaches_full_read);
    RUN_TESTp(refused_reread_never_publishes, NEW_HEADER);
    RUN_TESTp(refused_reread_never_publishes, NEW_CONTRACT);
    RUN_TESTp(refused_reread_never_publishes, BAD_METADATA);
    RUN_TESTp(refused_reread_never_publishes, BAD_BODY);
}
