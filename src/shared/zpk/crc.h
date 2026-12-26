#ifndef ZPK_CRC_H
#define ZPK_CRC_H

#include "zint.h"

/* Fingerprint the complete wire file, including its Adler checksum field. */
static inline uint32_t zpk_crc32(uint32_t crc, const uint8_t *p, unsigned n)
{
    crc = ~crc;
    while (n--) {
        crc ^= *p++;
        for (unsigned bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320u & -(crc & 1u));
    }
    return ~crc;
}

#endif
