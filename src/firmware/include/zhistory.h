/* Mono history shared only within the audio graph. No sample ownership
 * crosses the package boundary. */
#ifndef ZHISTORY_H
#define ZHISTORY_H
#include "ztime.h"

#define ZHISTORY_OPTION { .name = "buffer", .help = "", \
    .values = ZMOD_VALUES("A", "B", "C", "D", "E", "F", "G", "H", \
                   "I", "J", "K", "L", "M", "N", "O", "P") }

struct zhistory_view {
    const int32_t *audio;  /* capacity + ZOIA_BLOCK samples */
    unsigned capacity, owner;
    unsigned next, valid;  /* half-open interval [next - valid, next) modulo ring size */
};

struct zhistory_publication {
    struct ztime_block block;
    unsigned id;
    struct zhistory_view view;
};

/* Embedded in zeroed Buffer state. Only ZBASE modifies the links and views. */
struct zhistory_writer {
    struct zhistory_writer *next;
    struct zhistory_publication slots[2];
};

/* Foreground only. Keep both allocations at fixed addresses until detach. */
zoib_result zhistory_attach(struct zhistory_writer *w, const int32_t *audio, unsigned capacity);
void zhistory_detach(struct zhistory_writer *w);
/* After time_enter, write only the spare block starting at next, then publish.
 * Read borrows the preceding publication until this process callback returns.
 * No match (including a gap or duplicate writer) returns null. */
void zhistory_publish(struct zhistory_writer *w, unsigned id, unsigned next, unsigned valid);
const struct zhistory_view *zhistory_read(unsigned id);

struct zoib_ZHISTORY_v2 {
    __typeof__(zhistory_attach) *attach;
    __typeof__(zhistory_detach) *detach;
    __typeof__(zhistory_publish) *publish;
    __typeof__(zhistory_read) *read;
};
#endif
