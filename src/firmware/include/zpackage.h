/* ZPK runtime ABI 3. Package-side declarations, independent of the loader. */
#ifndef ZOIB_ZPACKAGE_H
#define ZOIB_ZPACKAGE_H

#include "zint.h"
#include "zoib_result.h"

/* Build-only distribution policy. GOOD ships on SD, BAD and UGLY in extras.
 * Each package emits one non-loaded record. Zero is deliberately invalid. */
enum zoib_quality { ZOIB_GOOD = 1, ZOIB_BAD = 2, ZOIB_UGLY = 3 };
#ifdef ZOIB_HOST
#define ZOIB_QUALITY(grade)
/* Native tests link directly, without the pedal loader or its ELF sections. */
#define ZOIB_DATA(name)
#define ZOIB_IMPORTS
#else
#define ZOIB_DATA(name) __attribute__((section(".data." name)))
#define ZOIB_QUALITY(grade) \
    static const uint32_t zoib_package_quality __attribute__((section(".zquality"), used)) = (grade)

/* Define an externally linked typed pointer or a struct of typed pointers,
 * without an initializer. The loader binds these fields before zoib_init;
 * the package reads them directly throughout its lifetime. */
#define ZOIB_IMPORTS __attribute__((section(".zoib_imports"), used))
#endif

/* V4 package descriptors supplement the existing MIDI statistics services.
 * The linker collects these in file-backed DATA, in declaration order. */
#define ZMETRIC_NAME_SIZE 8
#define ZMETRIC_SIZE 16
struct zmetric {
    char name[ZMETRIC_NAME_SIZE];
    uint8_t format, scope, form, spare;
    union {
        const volatile uint32_t *variable;
        uint32_t (*function)(void);
    } at;
};
#ifndef ZOIB_HOST
ZOIB_ASSERT(sizeof(struct zmetric) == ZMETRIC_SIZE, metric_layout);
#endif
#define ZMETRIC_STR_(x) #x
#define ZMETRIC_STR(x) ZMETRIC_STR_(x)
#define ZMETRIC_RECORD(id, kind, member, target) \
    _Static_assert(sizeof(#id) <= ZMETRIC_NAME_SIZE + 1, "metric name too long"); \
    static const struct zmetric zmetric_##id \
        __attribute__((section(".zmetrics." ZMETRIC_STR(__COUNTER__)), used, aligned(4))) = \
        { #id, 0x11, 1, kind, 0, { .member = (target) } }
#define ZMETRIC_VAR(id, var) \
    _Static_assert(__builtin_types_compatible_p(__typeof__(var), uint32_t) && \
                   __alignof__(var) >= 4, "expected aligned uint32_t"); \
    ZMETRIC_RECORD(id, 1, variable, &(var))
#define ZMETRIC_FN(id, fn) \
    _Static_assert(__builtin_types_compatible_p(__typeof__(&(fn)), uint32_t (*)(void)), \
                   "expected uint32_t function(void)"); \
    ZMETRIC_RECORD(id, 2, function, &(fn))

/* Optional. Define zoib_exports as a typed table or a struct of tables. */
#define ZOIB_EXPORTS ZOIB_DATA("zoib_exports")

/* Optional. previous is the prior image's DATA for replacement, otherwise
 * NULL. Reject unsupported replacement. A failing init must publish nothing.
 * CALL/ENTRY owners prepare private state only: guards are checked again.
 * POWF and SRAM initialize after final validation with IRQs masked.
 * Such init must be bounded, never block, reenter or modify hooks or sites.
 * They and hookless consumers may register as their last fallible operation. */
typedef zoib_result zoib_initializer(const void *previous);
extern zoib_initializer zoib_init;

/* Optional. Invoked after successful replacement to retire package-owned
 * work, not live instances. Must not fail or initiate another install. */
typedef void zoib_retirement(void);
extern zoib_retirement zoib_retire;

#endif
