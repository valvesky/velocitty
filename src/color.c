#include "color.h"

#include <assert.h>

#define COLOR_RB 0x00FF00FFu

/* Red and blue are blended in one go, 16 bits apart, as x / 255 is rounded by
   (x + 128 + (x + 128) / 256) / 256 for all x that come up. */
#define COLOR_MIX(under, over, alpha)                                                                                  \
    rb = (under & COLOR_RB) * (255 - alpha) + (over & COLOR_RB) * alpha + 0x00800080u;                                 \
    g = (under >> 8 & 0xFF) * (255 - alpha) + (over >> 8 & 0xFF) * alpha + 0x80u;                                      \
    return (under & 0xFF000000u) | ((rb + (rb >> 8 & COLOR_RB)) >> 8 & COLOR_RB) | ((g + (g >> 8)) & 0xFF00u)

static inline uint32_t
ColorPack(color c)
{
    return (uint32_t)c.a << 24 | (uint32_t)c.r << 16 | (uint32_t)c.g << 8 | c.b;
}

static inline uint32_t
ColorPackBytes(const uint8_t rgba[4])
{
    return ColorPack((color){ rgba[0], rgba[1], rgba[2], rgba[3] });
}

static inline __attribute__((always_inline)) uint32_t
ColorMix(uint32_t under, uint32_t over, uint32_t alpha)
{
    uint32_t rb, g;

    assert(alpha <= 255);
    COLOR_MIX(under, over, alpha);
}

static inline __attribute__((always_inline)) simd_u32x8
ColorMixVec(simd_u32x8 under, simd_u32x8 over, simd_u32x8 alpha)
{
    simd_u32x8 rb, g;

    COLOR_MIX(under, over, alpha);
}
