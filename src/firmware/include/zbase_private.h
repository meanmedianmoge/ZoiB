/* ZBASE implementation and native harness, not a module or package API. */
#ifndef ZBASE_PRIVATE_H
#define ZBASE_PRIVATE_H

#include "zmod_api.h"

#define ZREG_VERSION    2
struct zreg {
    uint32_t version;           /* ZREG_VERSION once initialized */
    uint32_t live;              /* instances of sub-modules that exist (all versions) */
    const struct zmod *by_fid[ZMOD_MAX_FID + 1];  /* null = unregistered */
};
ZOIB_ASSERT(__builtin_offsetof(struct zreg, by_fid) == 8, zreg_entries_offset);

/* Bind zero-initialized storage. Rebinding preserves its entries; changing
 * storage is not allowed. Only ZMOD publishes or replaces an entry. */
zoib_result zbase_init(struct zreg *r);

/* Picker and proxy internals. */
extern const struct zoib_SCHED_v1 *load_sched;
void zpick_open(void);
void zpick_load_sd(void);
int zpick_sd_selected(void);
void zpick_sd_status(const char *title);
void zpick_resume_status(const char *title);
const char *zresume_label(void);
int zresume_enabled(void);
void zresume_set(int enabled);
const zdesc_t *zmod_proxy_desc(void);
extern volatile uint32_t zmod_bad_blocks;
int zmod_count(void);                      /* registered sub-modules */
int zmod_rank(unsigned fid);               /* number of occupied lower FIDs */
const struct zmod *zmod_nth(int i);         /* by ascending FID; null if none */
void zmod_defaults(const struct zmod *m, uint8_t *opts); /* defaults and raw FID */

/* Resident CALL target before ZBASE activation. */
const zdesc_t *zoib_null_get(void);

/* Bind validates but never initializes or clears an existing registry.
 * A bootstrap cannot switch to a different registry. */
#define ZTIME_VERSION 0x35524d54u /* TMR5, private registry layout */
struct ztime_registry;
unsigned zbase_time_size(void);
struct ztime_block zbase_time_block(int previous);
zoib_result zbase_time_bind(struct ztime_registry *r);
zoib_result zbase_time_init(void);
void zbase_clock_block(void);
void zbase_clock_release(uint32_t owner);
#ifdef ZOIB_HOST
extern int (*zbase_clock_tx)(unsigned length, const uint8_t *bytes);
void zbase_clock_byte(unsigned byte);
zoib_result zbase_time_begin_block(void);
#endif

/* 5.41 predecessor veto, also exercised on the host. Require a real ping-
 * pong transition and forward time less than two nominal 64-sample periods
 * at 393.216 MHz. Not a timing window around a single nominal period. */
static inline int ztime_continuous(struct ztime_block now, struct ztime_block prev,
                                   unsigned half, unsigned prev_half)
{
    const uint32_t delta = now.lo - prev.lo;
    return (half ^ prev_half) == 1u && half <= 1u &&
           now.hi >= prev.hi && now.hi - prev.hi == (uint32_t)(now.lo < prev.lo) &&
           delta && delta < 2u * 524288u;
}

#endif
