/* SPDX-License-Identifier: MIT
 * Validated rate input and little-endian PCM WAV output. */
#ifndef BREAD_PROVIDER_IO_H
#define BREAD_PROVIDER_IO_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>

static int provider_rate(const char *text, int *rate) {
    if (!*text) return -1;
    int value = 0;
    for (const unsigned char *p = (const unsigned char *)text; *p; ++p) {
        if (*p < '0' || *p > '9' || value > 450) return -1;
        value = value * 10 + *p - '0';
    }
    if (value < 80 || value > 450) return -1;
    *rate = value; return 0;
}

static int provider_wav(const int16_t *pcm, size_t count, int rate) {
    if (count > (UINT32_MAX - 36) / 2 || rate <= 0) return -1;
    unsigned char header[44] = "RIFF\0\0\0\0WAVEfmt \20\0\0\0\1\0\1\0";
    uint32_t values[] = {(uint32_t)(count * 2 + 36), (uint32_t)rate,
                         (uint32_t)rate * 2, (uint32_t)count * 2};
    const unsigned offsets[] = {4, 24, 28, 40};
    for (unsigned i = 0; i < 4; ++i) for (unsigned j = 0; j < 4; ++j)
        header[offsets[i] + j] = (unsigned char)(values[i] >> (8 * j));
    header[32] = 2; header[34] = 16; memcpy(header + 36, "data", 4);
    if (fwrite(header, 1, sizeof header, stdout) != sizeof header) return -1;
    unsigned char bytes[8192]; size_t used = 0;
    for (size_t i = 0; i < count; ++i) {
        bytes[used++] = (unsigned char)pcm[i]; bytes[used++] = (unsigned char)((uint16_t)pcm[i] >> 8);
        if (used == sizeof bytes) { if (fwrite(bytes, 1, used, stdout) != used) return -1; used = 0; }
    }
    if (used && fwrite(bytes, 1, used, stdout) != used) return -1;
    return fflush(stdout) == 0 ? 0 : -1;
}
#endif
