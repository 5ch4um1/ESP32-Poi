#include "palettes.h"

/* --- stop lists (a handful of anchor colours each, evenly spaced) --- */
static const rgb_t S_RAINBOW[] = {
    {255, 0, 0}, {255, 128, 0}, {255, 255, 0}, {0, 255, 0},
    {0, 255, 255}, {0, 0, 255}, {128, 0, 255}, {255, 0, 160},
};
static const rgb_t S_PARTY[] = {
    {160, 40, 255}, {255, 60, 170}, {255, 40, 40}, {255, 140, 0},
    {255, 255, 0}, {60, 255, 60}, {0, 220, 255},
};
static const rgb_t S_OCEAN[] = {
    {0, 20, 80}, {0, 80, 180}, {0, 170, 220}, {120, 230, 255}, {255, 255, 255},
};
static const rgb_t S_FOREST[] = {
    {4, 40, 8}, {20, 110, 30}, {60, 170, 50}, {150, 210, 80},
};
static const rgb_t S_LAVA[] = {
    {0, 0, 0}, {120, 0, 0}, {230, 50, 0}, {255, 150, 0}, {255, 240, 120},
};
static const rgb_t S_HEAT[] = {
    {0, 0, 0}, {170, 0, 0}, {255, 90, 0}, {255, 200, 0}, {255, 255, 190},
};
static const rgb_t S_CLOUD[] = {
    {40, 60, 110}, {140, 170, 210}, {240, 245, 255}, {255, 255, 255},
};
static const rgb_t S_SUNSET[] = {
    {40, 4, 60}, {150, 20, 70}, {240, 80, 40}, {255, 160, 40}, {255, 230, 130},
};
static const rgb_t S_SUNRISE[] = {
    {30, 20, 70}, {170, 50, 120}, {250, 120, 90}, {255, 190, 110}, {255, 245, 210},
};
static const rgb_t S_AUTUMN[] = {
    {60, 10, 5}, {150, 40, 10}, {220, 100, 20}, {245, 170, 40}, {255, 220, 110},
};
static const rgb_t S_WINTER[] = {
    {10, 30, 70}, {60, 130, 210}, {170, 220, 255}, {255, 255, 255},
};
static const rgb_t S_CANDY[] = {
    {230, 20, 40}, {255, 255, 255}, {255, 110, 140}, {255, 255, 255},
};
static const rgb_t S_AURORA[] = {
    {0, 255, 170}, {60, 255, 120}, {40, 140, 255}, {150, 80, 255}, {255, 80, 220},
};
static const rgb_t S_CYBER[] = {
    {10, 0, 40}, {0, 220, 255}, {255, 0, 200}, {120, 0, 255}, {255, 230, 0},
};
static const rgb_t S_MONO[] = {
    {255, 255, 255},
};
static const rgb_t S_FIREICE[] = {
    {0, 80, 255}, {0, 220, 255}, {255, 255, 255}, {255, 120, 0}, {255, 30, 0},
};

const palette_t PALETTES[] = {
    {"Rainbow",  S_RAINBOW,  sizeof S_RAINBOW / sizeof *S_RAINBOW},
    {"Party",    S_PARTY,    sizeof S_PARTY / sizeof *S_PARTY},
    {"Ocean",    S_OCEAN,    sizeof S_OCEAN / sizeof *S_OCEAN},
    {"Forest",   S_FOREST,   sizeof S_FOREST / sizeof *S_FOREST},
    {"Lava",     S_LAVA,     sizeof S_LAVA / sizeof *S_LAVA},
    {"Heat",     S_HEAT,     sizeof S_HEAT / sizeof *S_HEAT},
    {"Cloud",    S_CLOUD,    sizeof S_CLOUD / sizeof *S_CLOUD},
    {"Sunset",   S_SUNSET,   sizeof S_SUNSET / sizeof *S_SUNSET},
    {"Sunrise",  S_SUNRISE,  sizeof S_SUNRISE / sizeof *S_SUNRISE},
    {"Autumn",   S_AUTUMN,   sizeof S_AUTUMN / sizeof *S_AUTUMN},
    {"Winter",   S_WINTER,   sizeof S_WINTER / sizeof *S_WINTER},
    {"Candy",    S_CANDY,    sizeof S_CANDY / sizeof *S_CANDY},
    {"Aurora",   S_AURORA,   sizeof S_AURORA / sizeof *S_AURORA},
    {"Cyber",    S_CYBER,    sizeof S_CYBER / sizeof *S_CYBER},
    {"White",    S_MONO,     sizeof S_MONO / sizeof *S_MONO},
    {"FireIce",  S_FIREICE,  sizeof S_FIREICE / sizeof *S_FIREICE},
};
const int PALETTE_COUNT = sizeof PALETTES / sizeof *PALETTES;

static uint8_t lerp8(uint8_t a, uint8_t b, uint8_t t)
{
    return (uint8_t)(a + ((int)(b - a) * t >> 8));
}

rgb_t pal_sample(const palette_t *p, uint8_t pos)
{
    if (p->nstops == 1) return p->stops[0];
    /* map pos(0..255) onto nstops segments that wrap back to stop 0 */
    uint32_t span = 256u / p->nstops;
    uint32_t seg = pos / span;
    uint8_t  t   = (uint8_t)((pos - seg * span) * 255 / span);
    const rgb_t *a = &p->stops[seg % p->nstops];
    const rgb_t *b = &p->stops[(seg + 1) % p->nstops];
    return (rgb_t){ lerp8(a->r, b->r, t), lerp8(a->g, b->g, t), lerp8(a->b, b->b, t) };
}
