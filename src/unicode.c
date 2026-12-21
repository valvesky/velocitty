#include "unicode.h"

#include <string.h>

#include "unicode_data.c"

#include "unicode_width.c"

static inline bool
UnicodeInRanges(uint32_t cp, const unicode_range *ranges, size_t len)
{
    size_t lo = 0;
    size_t hi = len;

    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;

        if (cp < ranges[mid].lo) {
            hi = mid;
        } else if (cp > ranges[mid].hi) {
            lo = mid + 1;
        } else {
            return true;
        }
    }
    return false;
}

static size_t
UnicodeUtf8Encode(uint32_t cp, char out[4])
{
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | cp >> 6);
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if ((cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF) {
        return 0;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | cp >> 12);
        out[1] = (char)(0x80 | (cp >> 6 & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | cp >> 18);
    out[1] = (char)(0x80 | (cp >> 12 & 0x3F));
    out[2] = (char)(0x80 | (cp >> 6 & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

static inline bool
UnicodeUriIsByte(uint8_t b)
{
    if ((b >= '0' && b <= '9') || (b >= 'a' && b <= 'z') || (b >= 'A' && b <= 'Z')) {
        return true;
    }
    return b != 0 && strchr("-._~:/?#[]@!$&'()*+,;=%", b) != NULL;
}

static inline bool
UnicodePlane1Has(const uint8_t *pages, const uint8_t *bits, uint32_t cp)
{
    uint8_t idx = pages[(cp >> 8) & 0xFF];

    return idx && (bits[(idx - 1) * 32 + ((cp & 0xFF) >> 3)] >> (cp & 7)) & 1;
}

static inline bool
UnicodeEastAsianIsEmoji(uint32_t cp)
{
    if (cp < 0x10000) {
        return unicode_bmp[cp] & UNICODE_EMOJI_BIT;
    }
    if (cp < 0x20000) {
        return UnicodePlane1Has(unicode_emoji1_pages, unicode_emoji1_bits, cp);
    }
    return false;
}

static inline uint8_t
UnicodeEastAsianCellWidth(uint32_t cp)
{
    if (cp < 0x10000) {
        return unicode_bmp[cp] ? 2 : 1;
    }
    if (cp < 0x20000) {
        return UnicodePlane1Has(unicode_cell_pages, unicode_cell_bits, cp) ? 2 : 1;
    }
    return UnicodeInRanges(cp, unicode_wide, sizeof unicode_wide / sizeof *unicode_wide) ? 2 : 1;
}

static inline grapheme_props
UnicodeGraphemeProps(uint32_t cp)
{
    uint32_t block;
    uint8_t v;

    if (cp > 0x1FFFFF) {
        cp = 0x1FFFFF;
    }
    block = unicode_stage1[cp >> UNICODE_TABLE_SHIFT];
    v = unicode_stage2[(block << UNICODE_TABLE_SHIFT) | (cp & ((1u << UNICODE_TABLE_SHIFT) - 1))];
    return (grapheme_props){ .width = v & 3, .klass = (v >> 2) & 31, .vs_base = v >> 7 };
}

static inline bool
UnicodeGraphemeIsExtend(grapheme_class c)
{
    return c == GRAPHEME_EXTEND || c == GRAPHEME_EXTEND_INCB || c == GRAPHEME_EXTEND_LINKER;
}

static inline bool
UnicodeGraphemeIsLinker(grapheme_class c)
{
    return c == GRAPHEME_EXTEND_LINKER || c == GRAPHEME_LINKER_OTHER || c == GRAPHEME_LINKER_SPACING;
}

static inline bool
UnicodeGraphemeIsControl(grapheme_class c)
{
    return c == GRAPHEME_CONTROL || c == GRAPHEME_CR || c == GRAPHEME_LF;
}

static inline grapheme_state
UnicodeGraphemeAdvance(grapheme_state s, grapheme_class c)
{
    return (grapheme_state){
        .pict = c == GRAPHEME_EXT_PICT || (UnicodeGraphemeIsExtend(c) && s.pict),
        .pict_zwj = c == GRAPHEME_ZWJ && s.pict,
        .ri = c == GRAPHEME_REGIONAL_INDICATOR && !s.ri,
        .linker = UnicodeGraphemeIsLinker(c) || ((c == GRAPHEME_EXTEND_INCB || c == GRAPHEME_ZWJ) && s.linker),
    };
}

static inline grapheme_state
UnicodeGraphemeStart(grapheme_class c)
{
    return UnicodeGraphemeAdvance((grapheme_state){ 0 }, c);
}

static inline bool
UnicodeGraphemeBreaks(grapheme_state s, grapheme_class c1, grapheme_class c2)
{
    if (c1 == GRAPHEME_CR && c2 == GRAPHEME_LF) {
        return false;
    }
    if (UnicodeGraphemeIsControl(c1) || UnicodeGraphemeIsControl(c2)) {
        return true;
    }
    switch (c1) {
    case GRAPHEME_L:
        if (c2 == GRAPHEME_L || c2 == GRAPHEME_V || c2 == GRAPHEME_LV || c2 == GRAPHEME_LVT) {
            return false;
        }
        break;
    case GRAPHEME_LV:
    case GRAPHEME_V:
        if (c2 == GRAPHEME_V || c2 == GRAPHEME_T) {
            return false;
        }
        break;
    case GRAPHEME_LVT:
    case GRAPHEME_T:
        if (c2 == GRAPHEME_T) {
            return false;
        }
        break;
    default:
        break;
    }
    if (UnicodeGraphemeIsExtend(c2) || c2 == GRAPHEME_ZWJ) {
        return false;
    }
    if (c2 == GRAPHEME_SPACING_MARK || c2 == GRAPHEME_LINKER_SPACING) {
        return false;
    }
    if (c1 == GRAPHEME_PREPEND) {
        return false;
    }
    if (s.linker && c2 == GRAPHEME_CONSONANT) {
        return false;
    }
    if (s.pict_zwj && c2 == GRAPHEME_EXT_PICT) {
        return false;
    }
    if (s.ri && c1 == GRAPHEME_REGIONAL_INDICATOR && c2 == GRAPHEME_REGIONAL_INDICATOR) {
        return false;
    }
    return true;
}

static inline bool
UnicodeGraphemeAlwaysBreaks(grapheme_class c1, grapheme_class c2)
{
    static const uint32_t always[32] = {
        0xFFF40FDF, 0xFFFFFFFF, 0xFFFFFFF7, 0xFFFFFFFF, 0x0000000E, 0xFFF40FDF, 0xFFF4091F, 0xFFF40E5F,
        0xFFF40EDF, 0xFFF40E5F, 0xFFF40EDF, 0xFFF407DF, 0xFFF40FDF, 0xFFF40FDF, 0xFFF40FDF, 0xFFF40FDF,
        0xFFF40FDF, 0xFFF40FDF, 0xFFF40FDF, 0xFFF40FDF, 0xFFF40FDF, 0xFFF40FDF, 0xFFF40FDF, 0xFFF40FDF,
        0xFFF40FDF, 0xFFF40FDF, 0xFFF40FDF, 0xFFF40FDF, 0xFFF40FDF, 0xFFF40FDF, 0xFFF40FDF, 0xFFF40FDF,
    };

    return (always[c1 & 31] >> (c2 & 31)) & 1;
}

static inline grapheme_effect
UnicodeGraphemeEffect(grapheme_props prev, uint32_t cp, grapheme_props p)
{
    if (cp == 0xFE0F || cp == 0xFE0E) {
        if (!prev.vs_base) {
            return GRAPHEME_EFFECT_IGNORE;
        }
        return cp == 0xFE0F ? GRAPHEME_EFFECT_WIDE : GRAPHEME_EFFECT_NARROW;
    }
    if (p.width != 0 && p.klass != GRAPHEME_PREPEND && !(cp >= 0x1F3FB && cp <= 0x1F3FF)) {
        return GRAPHEME_EFFECT_WIDE;
    }
    return GRAPHEME_EFFECT_KEEP;
}
