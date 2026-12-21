#pragma once

#include "simd.h"

#define URI_MAX_LEN 8192

typedef struct {
    uint32_t lo;
    uint32_t hi;
} unicode_range;

typedef enum {
    GRAPHEME_OTHER,
    GRAPHEME_CONTROL,
    GRAPHEME_CR,
    GRAPHEME_LF,
    GRAPHEME_PREPEND,
    GRAPHEME_SPACING_MARK,
    GRAPHEME_L,
    GRAPHEME_V,
    GRAPHEME_T,
    GRAPHEME_LV,
    GRAPHEME_LVT,
    GRAPHEME_REGIONAL_INDICATOR,
    GRAPHEME_EXT_PICT,
    GRAPHEME_ZWJ,
    GRAPHEME_EXTEND,
    GRAPHEME_EXTEND_INCB,
    GRAPHEME_EXTEND_LINKER,
    GRAPHEME_CONSONANT,
    GRAPHEME_LINKER_OTHER,
    GRAPHEME_LINKER_SPACING,
} grapheme_class;

typedef struct {
    uint8_t width   : 2;
    uint8_t klass   : 5;
    uint8_t vs_base : 1;
} grapheme_props;

typedef struct {
    uint8_t pict     : 1;
    uint8_t pict_zwj : 1;
    uint8_t ri       : 1;
    uint8_t linker   : 1;
} grapheme_state;

typedef enum {
    GRAPHEME_EFFECT_IGNORE,
    GRAPHEME_EFFECT_KEEP,
    GRAPHEME_EFFECT_WIDE,
    GRAPHEME_EFFECT_NARROW,
} grapheme_effect;

static bool UnicodeUriIsByte(uint8_t b);
static size_t UnicodeUtf8Encode(uint32_t cp, char out[4]);
static bool UnicodeEastAsianIsEmoji(uint32_t cp);
static uint8_t UnicodeEastAsianCellWidth(uint32_t cp);
static grapheme_props UnicodeGraphemeProps(uint32_t cp);
static bool UnicodeGraphemeIsExtend(grapheme_class c);
static grapheme_state UnicodeGraphemeStart(grapheme_class c);
static grapheme_state UnicodeGraphemeAdvance(grapheme_state s, grapheme_class c);
static bool UnicodeGraphemeBreaks(grapheme_state s, grapheme_class c1, grapheme_class c2);
static bool UnicodeGraphemeAlwaysBreaks(grapheme_class c1, grapheme_class c2);
static grapheme_effect UnicodeGraphemeEffect(grapheme_props prev, uint32_t cp, grapheme_props p);
