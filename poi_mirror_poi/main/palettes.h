#pragma once

#include <stdint.h>

typedef struct {
    uint8_t r, g, b;
} rgb_t;

typedef struct {
    const char *name;
    const rgb_t *stops;
    uint8_t nstops;
} palette_t;

extern const palette_t PALETTES[];
extern const int PALETTE_COUNT;

/* pos 0..255 wraps around the palette, interpolating between stops */
rgb_t pal_sample(const palette_t *p, uint8_t pos);
