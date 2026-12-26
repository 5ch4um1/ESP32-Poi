#pragma once

#include "poi.h"
#include "palettes.h"

typedef struct {
    const char *name;
    void (*fn)(float t, uint8_t *buf, const palette_t *pal, int n);
} anim_t;

extern const anim_t ANIMS[];
extern const int ANIM_COUNT_REAL;
