#include <math.h>
#include <string.h>
#include "animations.h"

#define PI  3.14159265f
#define TAU (2.0f * PI)

static inline float fractf_(float x) { return x - floorf(x); }
static inline uint8_t clamp8(int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); }

/* Wrap an unbounded float (usually t * rate) into 0..255 safely; plain
 * (uint8_t) casts are undefined for out-of-range values and t only grows. */
static inline uint8_t u8w(float x)
{
    x = fmodf(x, 256.0f);
    if (x < 0) x += 256.0f;
    return (uint8_t)x;
}

/* deterministic pseudo-random 0..1 */
static inline float hashf(float n) { return fractf_(sinf(n) * 43758.5453f); }
static inline float hash2f(int a, float b)
{
    return fractf_(sinf(a * 127.1f + b * 311.7f) * 43758.5453f);
}

static inline rgb_t hsv(float h, float s, float v) /* h 0..1 */
{
    h = fractf_(h) * 6.0f;
    int i = (int)h;
    float f = h - i;
    float p = v * (1 - s), q = v * (1 - s * f), t = v * (1 - s * (1 - f));
    switch (i % 6) {
    case 0: return (rgb_t){ (uint8_t)(v * 255), (uint8_t)(t * 255), (uint8_t)(p * 255) };
    case 1: return (rgb_t){ (uint8_t)(q * 255), (uint8_t)(v * 255), (uint8_t)(p * 255) };
    case 2: return (rgb_t){ (uint8_t)(p * 255), (uint8_t)(v * 255), (uint8_t)(t * 255) };
    case 3: return (rgb_t){ (uint8_t)(p * 255), (uint8_t)(q * 255), (uint8_t)(v * 255) };
    case 4: return (rgb_t){ (uint8_t)(t * 255), (uint8_t)(p * 255), (uint8_t)(v * 255) };
    default:return (rgb_t){ (uint8_t)(v * 255), (uint8_t)(p * 255), (uint8_t)(q * 255) };
    }
}

static inline void put(uint8_t *buf, int i, rgb_t c)
{
    if (i < 0 || i >= LED_COUNT) return;
    buf[i * 3]     = c.r;
    buf[i * 3 + 1] = c.g;
    buf[i * 3 + 2] = c.b;
}

static inline rgb_t scale(rgb_t c, float k)
{
    return (rgb_t){ clamp8((int)(c.r * k)), clamp8((int)(c.g * k)), clamp8((int)(c.b * k)) };
}

static inline rgb_t mixc(rgb_t a, rgb_t b, float t)
{
    return (rgb_t){ clamp8((int)(a.r + (b.r - a.r) * t)),
                    clamp8((int)(a.g + (b.g - a.g) * t)),
                    clamp8((int)(a.b + (b.b - a.b) * t)) };
}

/* --- 0 Flow: palette gradient slowly rotating around the ring --- */
static void a_flow(float t, uint8_t *buf, const palette_t *pal, int N)
{
    for (int i = 0; i < N; i++)
        put(buf, i, pal_sample(pal, u8w(i * 256.0f / N - t * 30)));
}

/* --- 1 Rainbow: classic rotating HSV wheel --- */
static void a_rainbow(float t, uint8_t *buf, const palette_t *pal, int N)
{
    (void)pal;
    for (int i = 0; i < N; i++)
        put(buf, i, hsv((i * 1.0f / N) + t * 0.10f, 1.0f, 1.0f));
}

/* --- 2 Plasma: layered sine waves sampled through the palette --- */
static void a_plasma(float t, uint8_t *buf, const palette_t *pal, int N)
{
    for (int i = 0; i < N; i++) {
        float v = sinf(i * 0.85f + t * 2.0f)
                + sinf(i * 1.70f - t * 1.5f + 1.3f)
                + sinf(i * 0.45f + t * 1.1f + 4.1f);
        put(buf, i, pal_sample(pal, (uint8_t)(128 + 127 * v / 3.0f)));
    }
}

/* --- 3 Fire: heat diffusion with wrap (stateful, stepped on t) --- */
static void a_fire(float t, uint8_t *buf, const palette_t *pal, int N)
{
    static uint8_t heat[LED_COUNT];
    static float last_t = -1.0f;
    static int heat_n = LED_COUNT;
    if (last_t < 0 || heat_n != N) { memset(heat, 0, sizeof heat); heat_n = N; last_t = t; }
    float dt = t - last_t;
    if (dt >= 0.030f) {           /* ~33 Hz simulation step */
        last_t = t;
        for (int i = 0; i < N; i++) {
            int prev = (i + N - 1) % N, next = (i + 1) % N;
            /* diffuse both ways (the ring has no "up") */
            float avg = (heat[i] * 2 + heat[prev] + heat[next]) * 0.25f;
            float cool = 8 + 26 * hash2f(i, floorf(t * 30));
            float h = avg - cool;
            if (h < 0) h = 0;
            heat[i] = (uint8_t)h;
        }
        /* sparks keep the fire alive */
        for (int k = 0; k < 3; k++) {
            int i = (int)(hashf(t * 7.3f + k) * N) % N;
            heat[i] = 255;
        }
    }
    for (int i = 0; i < N; i++) {
        uint8_t h = heat[i];
        rgb_t c = pal_sample(pal, h);
        put(buf, i, scale(c, h / 255.0f + 0.15f));
    }
}

/* --- 4 Ocean: soft swells rising and falling --- */
static void a_ocean(float t, uint8_t *buf, const palette_t *pal, int N)
{
    for (int i = 0; i < N; i++) {
        float w = 0.5f + 0.5f * sinf(i * 0.9f - t * 1.6f)
                       * sinf(i * 0.35f + t * 0.7f);
        rgb_t c = pal_sample(pal, (uint8_t)(w * 200));
        put(buf, i, scale(c, 0.35f + 0.65f * w));
    }
}

/* --- 5 Aurora: soft overlapping blobs drifting around the ring --- */
static void a_aurora(float t, uint8_t *buf, const palette_t *pal, int N)
{
    float centers[3] = { fractf_(t * 0.13f) * N,
                         fractf_(t * 0.09f + 0.4f) * N,
                         fractf_(t * 0.17f + 0.7f) * N };
    float widths[3] = { 3.2f, 4.5f, 2.6f };
    for (int i = 0; i < N; i++) {
        rgb_t acc = { 0, 0, 0 };
        for (int k = 0; k < 3; k++) {
            float d = fabsf(i - centers[k]);
            if (d > N / 2.0f) d = N - d;              /* ring wrap distance */
            float g = expf(-(d * d) / (2 * widths[k] * widths[k]));
            rgb_t c = pal_sample(pal, u8w(k * 80 + t * 12));
            acc = (rgb_t){ clamp8(acc.r + (int)(c.r * g)),
                           clamp8(acc.g + (int)(c.g * g)),
                           clamp8(acc.b + (int)(c.b * g)) };
        }
        put(buf, i, acc);
    }
}

/* --- 6 Comet: white-hot head, palette tail circling the ring --- */
static void a_comet(float t, uint8_t *buf, const palette_t *pal, int N)
{
    float head = fractf_(t * 0.6f) * N;
    for (int i = 0; i < N; i++) {
        float d = i - head;
        if (d < 0) d += N;
        if (d > N / 2.0f) d = N - d;                  /* tail both ways */
        float v = expf(-d * d / 4.5f);                /* sharp core, soft glow */
        rgb_t base = pal_sample(pal, u8w(i * 256.0f / N + t * 20));
        rgb_t c = mixc(base, (rgb_t){ 255, 255, 255 }, v * 0.85f);
        put(buf, i, scale(c, 0.10f + 0.90f * v));
    }
}

/* --- 7 Stripes: rotating candy stripes through the palette --- */
static void a_stripes(float t, uint8_t *buf, const palette_t *pal, int N)
{
    const int arms = 3;
    for (int i = 0; i < N; i++) {
        float ph = fractf_(i * (float)arms / N - t * 0.5f);
        rgb_t c = ph < 0.5f ? pal_sample(pal, u8w(t * 40))
                            : pal_sample(pal, u8w(t * 40 + 128));
        float edge = ph < 0.5f ? 1.0f : 0.45f;         /* dark gap between stripes */
        put(buf, i, scale(c, edge));
    }
}

/* --- 8 Sparkle: dim palette base with twinkling highlights --- */
static void a_sparkle(float t, uint8_t *buf, const palette_t *pal, int N)
{
    float bucket = floorf(t * 8.0f);
    float ph = fractf_(t * 8.0f);
    for (int i = 0; i < N; i++) {
        rgb_t base = scale(pal_sample(pal, (uint8_t)(i * 256 / N)), 0.18f);
        float r = hash2f(i, bucket);
        if (r > 0.80f) {                               /* this pixel twinkles */
            float fade = 1.0f - ph;
            float k = (r - 0.80f) / 0.20f * fade * fade;
            rgb_t hot = pal_sample(pal, (uint8_t)(r * 255));
            base = (rgb_t){ clamp8(base.r + (int)(hot.r * k)),
                            clamp8(base.g + (int)(hot.g * k)),
                            clamp8(base.b + (int)(hot.b * k)) };
        }
        put(buf, i, base);
    }
}

/* --- 9 Breathe: whole ring swelling gently --- */
static void a_breathe(float t, uint8_t *buf, const palette_t *pal, int N)
{
    float v = 0.5f - 0.5f * cosf(t * TAU * 0.35f);
    v = v * v * (3 - 2 * v);                          /* smoothstep */
    rgb_t c = pal_sample(pal, u8w(t * 8));
    rgb_t d = scale(c, 0.06f + 0.94f * v);
    for (int i = 0; i < N; i++) put(buf, i, d);
}

/* --- 10 Party: theatre-marquee chase -------------------------------
 * A block of lit LEDs steps around the ring like a marquee sign, and the
 * block colour hops through the palette on every step. Pure integer and
 * modular geometry — no trig. (Replaces the old sinf-hash "colour pops"
 * version, which hung the system shortly after it started rendering;
 * see the repo history for the debugging notes.) */
static void a_party(float t, uint8_t *buf, const palette_t *pal, int N)
{
    const int width = 4;                            /* marquee block length */
    uint32_t step = (uint32_t)(t * 10.0f);          /* 10 steps per second */
    int head = (int)(step % (uint32_t)N);
    rgb_t c = pal_sample(pal, (uint8_t)((step * 53u) & 0xFFu));
    for (int i = 0; i < N; i++) {
        int d = (head - i + N) % N;                 /* 0 at head, grows backwards */
        if (d < width) put(buf, i, c);
        else           put(buf, i, (rgb_t){ 0, 0, 0 });
    }
}

/* --- 11 Vortex: three bright arms spinning --- */
static void a_vortex(float t, uint8_t *buf, const palette_t *pal, int N)
{
    const int arms = 3;
    for (int i = 0; i < N; i++) {
        float v = 0.5f + 0.5f * sinf(TAU * (i * (float)arms / N - t * 1.2f));
        v = powf(v, 3.0f);
        put(buf, i, scale(pal_sample(pal, u8w(i * 256.0f / N + t * 25)),
                          0.08f + 0.92f * v));
    }
}

/* --- 12 Ghosts: slow pale colours drifting in the dark --- */
static void a_ghosts(float t, uint8_t *buf, const palette_t *pal, int N)
{
    for (int i = 0; i < N; i++) {
        float w = 0.5f + 0.5f * sinf(i * 0.7f + t * 0.9f + hashf(i) * TAU);
        w = powf(w, 2.2f);
        rgb_t c = pal_sample(pal, (uint8_t)(hashf(i * 3.7f) * 255));
        put(buf, i, scale(c, 0.04f + 0.55f * w));
    }
}

/* --- 13 Strobe: short palette-tinted flashes --- */
static void a_strobe(float t, uint8_t *buf, const palette_t *pal, int N)
{
    float ph = fractf_(t * 3.0f);
    float v = ph < 0.10f ? 1.0f : 0.0f;
    rgb_t c = pal_sample(pal, u8w(t * 40));
    if (v == 0.0f) {                                  /* tiny afterglow */
        for (int i = 0; i < N; i++) put(buf, i, scale(c, 0.05f));
        return;
    }
    for (int i = 0; i < N; i++) put(buf, i, scale(c, 1.0f));
}

const anim_t ANIMS[] = {
    { "Flow",    a_flow },
    { "Rainbow", a_rainbow },
    { "Plasma",  a_plasma },
    { "Fire",    a_fire },
    { "Ocean",   a_ocean },
    { "Aurora",  a_aurora },
    { "Comet",   a_comet },
    { "Stripes", a_stripes },
    { "Sparkle", a_sparkle },
    { "Breathe", a_breathe },
    { "Party",   a_party },
    { "Vortex",  a_vortex },
    { "Ghosts",  a_ghosts },
    { "Strobe",  a_strobe },
};
const int ANIM_COUNT_REAL = sizeof ANIMS / sizeof *ANIMS;
