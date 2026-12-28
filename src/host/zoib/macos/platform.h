#ifndef ZOIB_CLI_PLATFORM_H
#define ZOIB_CLI_PLATFORM_H

#include "../posix.h"

#define MIDI_DEFAULT "coremidi"
#define MIDI_FORMAT "coremidi:INPUT_ID,OUTPUT_ID"
#define MIDI_DEVICE MIDI_FORMAT " (ZOIB_DEV)"
#define MIDI_BACKENDS MIDI_DEFAULT
#define MIDI_NOTES "Use the signed input ID from the pedal, then the output ID to it.\n" \
                   "Select both with --dev " MIDI_FORMAT " or ZOIB_DEV."

#endif
