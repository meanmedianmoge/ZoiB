#ifndef ZPATCHOPTIONS_H
#define ZPATCHOPTIONS_H
#include "zint.h"

/* 5.41 sequencer SAVE at 0x5f840 narrows the total step count to a byte. */
static inline int zpm_options_fit(unsigned code, const uint8_t *options)
{
    return code != 4 || (options[0] + 1) * (options[1] + 1) <= 255;
}

#endif
