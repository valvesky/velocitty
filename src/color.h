#pragma once
/*
Colours, and packed pixels: 0xAARRGGBB in a uint32_t.
*/
#include "simd.h"

typedef struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
    uint8_t a;
} color;

typedef struct {
    uint8_t r;
    uint8_t g;
    uint8_t b;
} rgb;

static uint32_t ColorPack(color c);
static uint32_t ColorPackBytes(const uint8_t rgba[4]);

/* Blend over onto under, with alpha from 0 (all under) to 255 (all over). Rounds
   to the nearest value, and keeps the alpha of under. ColorMixVec does the same
   to 8 pixels, each with an alpha of its own. */
static uint32_t ColorMix(uint32_t under, uint32_t over, uint32_t alpha);
static simd_u32x8 ColorMixVec(simd_u32x8 under, simd_u32x8 over, simd_u32x8 alpha);
