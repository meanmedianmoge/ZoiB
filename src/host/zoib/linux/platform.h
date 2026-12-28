#ifndef ZOIB_CLI_PLATFORM_H
#define ZOIB_CLI_PLATFORM_H

#include "../posix.h"

#define MIDI_DEFAULT "raw"
#define MIDI_EXAMPLE "'jack:SOURCE|DESTINATION'"
#define MIDI_FORMAT "Raw MIDI path, unix:PATH or " MIDI_EXAMPLE
#define MIDI_DEVICE MIDI_FORMAT " (ZOIB_DEV; default: first raw port)"
#define MIDI_BACKENDS MIDI_DEFAULT "|jack"
#define MIDI_NOTES "Raw MIDI uses the first listed device unless --dev or ZOIB_DEV is set.\n" \
                   "JACK device order: pedal output, pedal input"

struct live_setting {
    int knob, index, value;
};

struct live_args {
    const struct audio_backend *backend;
    const char *name;
    int fid, count;
    struct live_setting *settings;
};

const struct audio_backend *live_backend(const char *name);
int live_setting(const char *text, int knob, struct live_setting *out);
int live_list(void);
int live_run(const struct live_args *args);

#endif
