#include "simd.h"

#include <stdlib.h>
#include <string.h>

#if defined(__AVX2__)
#include <immintrin.h>
#else
#include <arm_neon.h>
#endif

#define SIMD_CHUNKS (SIMD_BLOCK / SIMD_WIDTH)

#if defined(__ARM_NEON)
static inline uint64_t
SimdNeonBits16(const int8_t *lanes)
{
    static const uint8_t weights[16] = { 1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128 };
    uint8x16_t t = vandq_u8(vld1q_u8((const uint8_t *)lanes), vld1q_u8(weights));

    return (uint64_t)vaddv_u8(vget_low_u8(t)) | (uint64_t)vaddv_u8(vget_high_u8(t)) << 8;
}
#endif

static inline uint64_t
SimdBitsOf(const int8_t *lanes, unsigned n)
{
    uint64_t bits = 0;

#if defined(__AVX512BW__)
    #pragma GCC unroll 8
    for (unsigned i = 0; i < n; i += 64) {
        bits |= (uint64_t)_mm512_movepi8_mask(_mm512_loadu_si512(lanes + i)) << i;
    }
#elif defined(__AVX2__)
    #pragma GCC unroll 8
    for (unsigned i = 0; i < n; i += 32) {
        bits |= (uint64_t)(uint32_t)_mm256_movemask_epi8(_mm256_loadu_si256((const __m256i *)(lanes + i))) << i;
    }
#else
    #pragma GCC unroll 8
    for (unsigned i = 0; i < n; i += 16) {
        bits |= SimdNeonBits16(lanes + i) << i;
    }
#endif
    return bits;
}

static inline uint64_t
SimdBits(simd_i8 m)
{
    int8_t lanes[SIMD_WIDTH];

    memcpy(lanes, &m, sizeof lanes);
    return SimdBitsOf(lanes, SIMD_WIDTH);
}

static inline simd_i8
SimdAtMost(simd_u8 a, uint8_t b)
{
#if SIMD_WIDTH == 64
    return (simd_i8)(a == (simd_u8)_mm512_min_epu8((__m512i)a, _mm512_set1_epi8((char)b)));
#elif SIMD_WIDTH == 32
    return (simd_i8)(a == (simd_u8)_mm256_min_epu8((__m256i)a, _mm256_set1_epi8((char)b)));
#else
    return (simd_i8)(a == (simd_u8)vminq_u8((uint8x16_t)a, vdupq_n_u8(b)));
#endif
}

static inline simd_i8
SimdAtLeast(simd_u8 a, uint8_t b)
{
#if SIMD_WIDTH == 64
    return (simd_i8)(a == (simd_u8)_mm512_max_epu8((__m512i)a, _mm512_set1_epi8((char)b)));
#elif SIMD_WIDTH == 32
    return (simd_i8)(a == (simd_u8)_mm256_max_epu8((__m256i)a, _mm256_set1_epi8((char)b)));
#else
    return (simd_i8)(a == (simd_u8)vmaxq_u8((uint8x16_t)a, vdupq_n_u8(b)));
#endif
}

static inline uint32_t
SimdCtz64(uint64_t x)
{
    return x ? (uint32_t)__builtin_ctzll(x) : 64;
}

static inline uint32_t
SimdTop64(uint64_t x)
{
    return 63 - (uint32_t)__builtin_clzll(x);
}

static inline uint64_t
SimdBelow(uint32_t n)
{
    return n >= 64 ? ~(uint64_t)0 : ((uint64_t)1 << n) - 1;
}

static inline bool
SimdMatches(simd_op op, uint8_t b, uint8_t x, uint8_t y)
{
    switch (op) {
    case SIMD_LESS_THAN:
        return b < x;
    case SIMD_GREATER_THAN:
        return b > x;
    case SIMD_EQUAL_EITHER:
        return b == x || b == y;
    case SIMD_OUT_RANGE:
        return b < x || b > y;
    }
    return false;
}

static inline uint32_t
SimdSkipUntil(simd_op op, str s, uint8_t x, uint8_t y)
{
    uint32_t off = 0;
    uint32_t len = (uint32_t)s.len;

    while (off + SIMD_WIDTH <= len) {
        simd_u8 chunk;
        uint64_t mask;

        memcpy(&chunk, s.ptr + off, sizeof chunk);
        switch (op) {
        case SIMD_LESS_THAN:
            mask = ~SimdBits(SimdAtLeast(chunk, x)) & SIMD_LANES;
            break;
        case SIMD_GREATER_THAN:
            mask = ~SimdBits(SimdAtMost(chunk, x)) & SIMD_LANES;
            break;
        case SIMD_EQUAL_EITHER:
            mask = SimdBits((simd_i8)((chunk == x) | (chunk == y)));
            break;
        default:
            mask = ~SimdBits(SimdAtLeast(chunk, x) & SimdAtMost(chunk, y)) & SIMD_LANES;
            break;
        }
        if (mask) {
            return off + SimdCtz64(mask);
        }
        off += SIMD_WIDTH;
    }
    while (off < len && !SimdMatches(op, (uint8_t)s.ptr[off], x, y)) {
        off++;
    }
    return off;
}

static uint32_t
SimdSkipToLowerThan(str s, uint8_t threshold)
{
    return SimdSkipUntil(SIMD_LESS_THAN, s, threshold, 0);
}

static uint32_t
SimdSkipToGreaterThan(str s, uint8_t threshold)
{
    return SimdSkipUntil(SIMD_GREATER_THAN, s, threshold, 0);
}

static uint32_t
SimdSkipEqualEither(str s, uint8_t a, uint8_t b)
{
    return SimdSkipUntil(SIMD_EQUAL_EITHER, s, a, b);
}

static uint32_t
SimdSkipOutRange(str s, uint8_t min, uint8_t max)
{
    return SimdSkipUntil(SIMD_OUT_RANGE, s, min, max);
}

static inline __attribute__((always_inline)) text_scan
SimdScanText(str s, str stops)
{
    uint32_t off = 0;
    uint32_t len = (uint32_t)s.len;
    uint32_t plain = UINT32_MAX;
    simd_u8 stopv[8];
    size_t n = stops.len < 8 ? stops.len : 8;

    #pragma GCC unroll 8
    for (size_t k = 0; k < n; k++) {
        stopv[k] = (simd_u8){ 0 } + (uint8_t)stops.ptr[k];
    }

    while (off + SIMD_WIDTH <= len) {
        simd_u8 chunk;
        simd_i8 matches = { 0 };
        uint64_t other;
        uint64_t mask;

        memcpy(&chunk, s.ptr + off, sizeof chunk);
        #pragma GCC unroll 8
        for (size_t k = 0; k < n; k++) {
            matches |= (simd_i8)(chunk == stopv[k]);
        }
        other = ~SimdBits(SimdAtMost((simd_u8)(chunk - 0x20), 0x7E - 0x20)) & SIMD_LANES;
        mask = SimdBits(matches);
        if (other) {
            plain = off + SimdCtz64(other);
            if (mask) {
                uint32_t stop = off + SimdCtz64(mask);

                return (text_scan){ stop, plain < stop ? plain : stop };
            }
            off += SIMD_WIDTH;
            break;
        }
        if (mask) {
            uint32_t stop = off + SimdCtz64(mask);

            return (text_scan){ stop, stop };
        }
        off += SIMD_WIDTH;
    }
    if (plain != UINT32_MAX) {
        while (off + SIMD_WIDTH <= len) {
            simd_u8 chunk;
            simd_i8 matches = { 0 };
            uint64_t mask;

            memcpy(&chunk, s.ptr + off, sizeof chunk);
            #pragma GCC unroll 8
            for (size_t k = 0; k < n; k++) {
                matches |= (simd_i8)(chunk == stopv[k]);
            }
            mask = SimdBits(matches);
            if (mask) {
                return (text_scan){ off + SimdCtz64(mask), plain };
            }
            off += SIMD_WIDTH;
        }
    }
    for (; off < len; off++) {
        uint8_t c = (uint8_t)s.ptr[off];

        if (plain == UINT32_MAX && (c < 0x20 || c > 0x7E)) {
            plain = off;
        }
        if (memchr(stops.ptr, c, stops.len)) {
            break;
        }
    }
    return (text_scan){ off, plain < off ? plain : off };
}

static inline uint8_t
SimdUtf8SeqLen(uint8_t lead)
{
    if (lead >= 0xC0 && lead <= 0xDF) {
        return 2;
    }
    if (lead >= 0xE0 && lead <= 0xEF) {
        return 3;
    }
    if (lead >= 0xF0 && lead <= 0xF7) {
        return 4;
    }
    return 1;
}

static inline bool
SimdUtf8DecodeSeq(str seq, uint32_t *cp)
{
    const uint8_t *b = (const uint8_t *)seq.ptr;
    uint32_t v;
    uint32_t min;

    for (size_t i = 1; i < seq.len; i++) {
        if ((b[i] & 0xC0) != 0x80) {
            return false;
        }
    }
    switch (seq.len) {
    case 2:
        v = ((uint32_t)(b[0] & 0x1F) << 6) | (b[1] & 0x3F);
        min = 0x80;
        break;
    case 3:
        v = ((uint32_t)(b[0] & 0x0F) << 12) | ((uint32_t)(b[1] & 0x3F) << 6) | (b[2] & 0x3F);
        min = 0x800;
        break;
    case 4:
        v = ((uint32_t)(b[0] & 0x07) << 18) | ((uint32_t)(b[1] & 0x3F) << 12) |
            ((uint32_t)(b[2] & 0x3F) << 6) | (b[3] & 0x3F);
        min = 0x10000;
        break;
    default:
        return false;
    }
    if (v > 0x10FFFF || v < min || (v >= 0xD800 && v <= 0xDFFF)) {
        return false;
    }
    *cp = v;
    return true;
}

static inline bool
SimdUtf8DecodeStep(str src, size_t *i, uint32_t *cp)
{
    uint8_t len = SimdUtf8SeqLen((uint8_t)src.ptr[*i]);
    bool ok;

    if (len == 1) {
        *i += 1;
        return false;
    }
    if (*i + len > src.len) {
        *i = src.len;
        return false;
    }
    ok = SimdUtf8DecodeSeq((str){ src.ptr + *i, len }, cp);
    *i += len;
    return ok;
}

static inline bool
SimdUtf8EndsRun(utf8_mode mode, uint8_t b)
{
    if (mode == UTF8_NON_ASCII) {
        return b < 0x80;
    }
    return b < 0x20 || b == 0x7F;
}

static inline size_t
SimdDecodeBlock(utf8_mode mode, const char *src, uint32_t *dst, size_t *written)
{
    uint64_t cont = 0, lead2 = 0, lead3 = 0, lead1 = 0;
    uint64_t over2 = 0, over3 = 0, surr = 0;
    uint64_t multi, leads, need, in_cut, sel, bad;
    uint32_t stop, cut;
    size_t n = *written;

    #pragma GCC unroll 8
    for (int k = 0; k < SIMD_CHUNKS; k++) {
        unsigned at = (unsigned)k * SIMD_WIDTH;
        simd_u8 v;

        memcpy(&v, src + at, sizeof v);
        cont |= SimdBits((simd_i8)((v & 0xC0) == 0x80)) << at;
        lead2 |= SimdBits((simd_i8)((v & 0xE0) == 0xC0)) << at;
        lead3 |= SimdBits((simd_i8)((v & 0xF0) == 0xE0)) << at;
        if (mode == UTF8_PRINTABLE) {
            lead1 |= SimdBits(SimdAtLeast(v, 0x20) & SimdAtMost(v, 0x7E)) << at;
        }
    }
    if (mode == UTF8_PRINTABLE && (lead1 & 0xFFFFFFFFu) == 0xFFFFFFFFu) {
        return SIMD_ASCII_STRETCH;
    }
    multi = lead2 | lead3;
    leads = lead1 | multi;
    stop = SimdCtz64(~(cont | leads));
    if (stop == 0) {
        return 0;
    }
    need = (multi << 1) | (lead3 << 2);
    cut = stop;
    if (stop == SIMD_BLOCK) {
        uint64_t tail = (lead3 >> 62) | ((multi >> 63) << 1);

        if (tail) {
            cut = (tail & 1) ? 62 : 63;
        }
    }
    while (cut < SIMD_BLOCK && ((need >> cut) & 1)) {
        uint64_t before = leads & SimdBelow(cut);

        if (!before) {
            return 0;
        }
        cut = SimdTop64(before);
    }
    if (cut == 0) {
        return 0;
    }
    bad = (need ^ cont) & SimdBelow(cut);
    if (bad) {
        uint32_t m = SimdCtz64(bad);

        if ((need >> m) & 1) {
            uint64_t before = leads & SimdBelow(m);

            if (!before) {
                return 0;
            }
            cut = SimdTop64(before);
        } else {
            cut = m;
        }
        if (cut == 0) {
            return 0;
        }
    }
    #pragma GCC unroll 8
    for (int k = 0; k < SIMD_CHUNKS; k++) {
        unsigned at = (unsigned)k * SIMD_WIDTH;
        simd_u8 v;
        simd_u8 next;

        memcpy(&v, src + at, sizeof v);
        memcpy(&next, src + at + 1, sizeof next);
        over2 |= (~SimdBits(SimdAtLeast(v, 0xC2)) & SIMD_LANES) << at;
        over3 |= (SimdBits((simd_i8)(v == 0xE0)) & ~SimdBits(SimdAtLeast(next, 0xA0))) << at;
        surr |= SimdBits((simd_i8)(v == 0xED) & SimdAtLeast(next, 0xA0)) << at;
    }
    bad = ((lead2 & over2) | over3 | surr) & SimdBelow(cut);
    if (bad) {
        cut = SimdCtz64(bad);
        if (cut == 0) {
            return 0;
        }
    }
    in_cut = SimdBelow(cut);
    sel = leads & in_cut;
    if (sel == (SIMD_PAT3 & in_cut) && sel == (lead3 & in_cut)) {
        static const simd_u8x16 zero = { 0 };

        #pragma GCC unroll 8
        for (int k = 0; k < 6; k++) {
            simd_u8x16 b;
            simd_u32x4 x;

            memcpy(&b, src + 12 * k, sizeof b);
            x = (simd_u32x4)__builtin_shufflevector(b, zero, 0, 1, 2, 16, 3, 4, 5, 16, 6, 7, 8, 16, 9, 10, 11, 16);
            x = ((x & 0x0F) << 12) | ((x >> 2) & 0xFC0) | ((x >> 16) & 0x3F);
            memcpy(dst + n + 4 * k, &x, sizeof x);
        }
        n += (size_t)__builtin_popcountll(sel);
    } else if (sel == (SIMD_PAT2 & in_cut) && sel == (lead2 & in_cut)) {
        #pragma GCC unroll 8
        for (int k = 0; k < 4; k++) {
            simd_u16x8 b;
            simd_u32x8 x;

            memcpy(&b, src + 16 * k, sizeof b);
            x = __builtin_convertvector(b, simd_u32x8);
            x = ((x & 0x1F) << 6) | ((x >> 8) & 0x3F);
            memcpy(dst + n + 8 * k, &x, sizeof x);
        }
        n += (size_t)__builtin_popcountll(sel);
    } else {
        uint16_t cps[SIMD_BLOCK];

        #pragma GCC unroll 8
        for (int at = 0; at < SIMD_BLOCK; at += SIMD_WIDTH / 2) {
            simd_u8h h0, h1, h2;
            simd_u16 b0, c1, c2, cp2, cp3, is3, cpv;

            memcpy(&h0, src + at, sizeof h0);
            memcpy(&h1, src + at + 1, sizeof h1);
            memcpy(&h2, src + at + 2, sizeof h2);
            b0 = __builtin_convertvector(h0, simd_u16);
            c1 = __builtin_convertvector(h1, simd_u16) & 0x3F;
            c2 = __builtin_convertvector(h2, simd_u16) & 0x3F;
            cp2 = ((b0 & 0x1F) << 6) | c1;
            cp3 = ((b0 & 0x0F) << 12) | (c1 << 6) | c2;
            is3 = (simd_u16)((b0 & 0xF0) == 0xE0);
            cpv = (cp3 & is3) | (cp2 & ~is3);
            if (mode == UTF8_PRINTABLE) {
                simd_u16 is1 = (simd_u16)((b0 & 0x80) == 0);

                cpv = (b0 & is1) | (cpv & ~is1);
            }
            memcpy(cps + at, &cpv, sizeof cpv);
        }
        for (uint64_t m = sel; m; m &= m - 1) {
            dst[n++] = cps[__builtin_ctzll(m)];
        }
    }
    *written = n;
    return cut;
}

static utf8_run
SimdUtf8DecodeRun(utf8_mode mode, str src, uint32_t *dst, size_t dst_len)
{
    size_t out = mode == UTF8_PRINTABLE ? SIMD_BLOCK : SIMD_BLOCK / 2;
    size_t i = 0;
    size_t n = 0;
    uint32_t cp;

    for (;;) {
        if (i + SIMD_BLOCK_READ <= src.len && dst_len - n >= out) {
            size_t took = SimdDecodeBlock(mode, src.ptr + i, dst, &n);

            if (took == SIMD_ASCII_STRETCH) {
                return (utf8_run){ i, n, true };
            }
            if (took) {
                i += took;
                continue;
            }
        }
        if (i >= src.len || SimdUtf8EndsRun(mode, (uint8_t)src.ptr[i])) {
            return (utf8_run){ i, n, true };
        }
        if (n == dst_len) {
            return (utf8_run){ i, n, false };
        }
        if (mode == UTF8_PRINTABLE && (uint8_t)src.ptr[i] < 0x80) {
            dst[n++] = (uint8_t)src.ptr[i++];
        } else if (SimdUtf8DecodeStep(src, &i, &cp)) {
            dst[n++] = cp;
        }
    }
}

static const uint8_t simd_base64_values[128] = {
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255,
    255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 255, 62,  255, 255, 255, 63,
    52,  53,  54,  55,  56,  57,  58,  59,  60,  61,  255, 255, 255, 255, 255, 255,
    255, 0,   1,   2,   3,   4,   5,   6,   7,   8,   9,   10,  11,  12,  13,  14,
    15,  16,  17,  18,  19,  20,  21,  22,  23,  24,  25,  255, 255, 255, 255, 255,
    255, 26,  27,  28,  29,  30,  31,  32,  33,  34,  35,  36,  37,  38,  39,  40,
    41,  42,  43,  44,  45,  46,  47,  48,  49,  50,  51,  255, 255, 255, 255, 255,
};

static inline size_t
SimdBase64Block(const char *src, size_t len, uint8_t *dst)
{
    size_t i = 0;

#if defined(__AVX2__)
    const __m256i lut_lo = _mm256_setr_epi8(0x15, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x13, 0x1A,
                                            0x1B, 0x1B, 0x1B, 0x1A, 0x15, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11, 0x11,
                                            0x11, 0x11, 0x13, 0x1A, 0x1B, 0x1B, 0x1B, 0x1A);
    const __m256i lut_hi = _mm256_setr_epi8(0x10, 0x10, 0x01, 0x02, 0x04, 0x08, 0x04, 0x08, 0x10, 0x10, 0x10, 0x10,
                                            0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x01, 0x02, 0x04, 0x08, 0x04, 0x08,
                                            0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10, 0x10);
    const __m256i lut_roll = _mm256_setr_epi8(0, 16, 19, 4, -65, -65, -71, -71, 0, 0, 0, 0, 0, 0, 0, 0, 0, 16, 19, 4,
                                              -65, -65, -71, -71, 0, 0, 0, 0, 0, 0, 0, 0);
    const __m256i mask_2f = _mm256_set1_epi8(0x2F);
    const __m256i pack = _mm256_setr_epi8(2, 1, 0, 6, 5, 4, 10, 9, 8, 14, 13, 12, -1, -1, -1, -1, 2, 1, 0, 6, 5, 4,
                                          10, 9, 8, 14, 13, 12, -1, -1, -1, -1);
    const __m256i lanes = _mm256_setr_epi32(0, 1, 2, 4, 5, 6, 3, 7);

    for (; i + 32 <= len; i += 32) {
        __m256i in = _mm256_loadu_si256((const __m256i *)(src + i));
        __m256i hi_nib = _mm256_and_si256(_mm256_srli_epi32(in, 4), mask_2f);
        __m256i lo_nib = _mm256_and_si256(in, mask_2f);
        __m256i out;

        if (!_mm256_testz_si256(_mm256_shuffle_epi8(lut_lo, lo_nib), _mm256_shuffle_epi8(lut_hi, hi_nib))) {
            break;
        }
        in = _mm256_add_epi8(in, _mm256_shuffle_epi8(lut_roll, _mm256_add_epi8(_mm256_cmpeq_epi8(in, mask_2f), hi_nib)));
        out = _mm256_madd_epi16(_mm256_maddubs_epi16(in, _mm256_set1_epi32(0x01400140)), _mm256_set1_epi32(0x00011000));
        out = _mm256_permutevar8x32_epi32(_mm256_shuffle_epi8(out, pack), lanes);
        _mm_storeu_si128((__m128i *)(dst + i / 4 * 3), _mm256_castsi256_si128(out));
        _mm_storel_epi64((__m128i *)(dst + i / 4 * 3 + 16), _mm256_extracti128_si256(out, 1));
    }
#else
    const uint8x16x4_t lo = vld1q_u8_x4(simd_base64_values);
    const uint8x16x4_t hi = vld1q_u8_x4(simd_base64_values + 64);

    for (; i + 64 <= len; i += 64) {
        uint8x16x4_t in = vld4q_u8((const uint8_t *)src + i);
        uint8x16x3_t out;
        uint8x16_t v[4];
        uint8x16_t any;

        for (int k = 0; k < 4; k++) {
            uint8x16_t c = in.val[k];
            uint8x16_t high = vreinterpretq_u8_s8(vshrq_n_s8(vreinterpretq_s8_u8(c), 7));

            v[k] = vorrq_u8(vqtbx4q_u8(vqtbl4q_u8(lo, c), hi, veorq_u8(c, vdupq_n_u8(0x40))), high);
        }
        any = vorrq_u8(vorrq_u8(v[0], v[1]), vorrq_u8(v[2], v[3]));
        if (vmaxvq_u8(any) > 63) {
            break;
        }
        out.val[0] = vorrq_u8(vshlq_n_u8(v[0], 2), vshrq_n_u8(v[1], 4));
        out.val[1] = vorrq_u8(vshlq_n_u8(v[1], 4), vshrq_n_u8(v[2], 2));
        out.val[2] = vorrq_u8(vshlq_n_u8(v[2], 6), v[3]);
        vst3q_u8(dst + i / 4 * 3, out);
    }
#endif
    return i;
}

static size_t
SimdBase64Decode(const char *src, size_t len, uint8_t *dst)
{
    size_t i, o, rest;
    uint32_t acc = 0;
    unsigned acc_len = 0;

    if (len % 4) {
        return SIZE_MAX;
    }
    i = SimdBase64Block(src, len, dst);
    o = i / 4 * 3;
    for (; i < len; i++) {
        uint8_t c = (uint8_t)src[i];
        uint8_t d = c < 128 ? simd_base64_values[c] : 255;

        if (d == 255) {
            break;
        }
        acc = (acc << 6 | d) & 0xFFF;
        acc_len += 6;
        if (acc_len >= 8) {
            acc_len -= 8;
            dst[o++] = (uint8_t)(acc >> acc_len);
        }
    }
    if (acc_len > 4 || (acc & ((1u << acc_len) - 1))) {
        return SIZE_MAX;
    }
    if (i == len) {
        return o;
    }
    for (rest = i; rest < len; rest++) {
        if (src[rest] != '=') {
            return SIZE_MAX;
        }
    }
    if (len - i != acc_len / 2) {
        return SIZE_MAX;
    }
    return o;
}

static uint8_t *
SimdBase64DecodeAlloc(str src, size_t *out_len)
{
    const char *s = src.ptr;
    size_t len = src.len, i = 0, o = 0, pads = 0, data = 0, scalar_until = 0, total;
    uint32_t acc = 0;
    unsigned acc_len = 0;
    uint8_t *out = malloc(len / 4 * 3 + 3);

    if (!out) {
        return NULL;
    }
    while (i < len) {
        uint8_t c, d;

        if (!acc_len && !pads && i >= scalar_until && len - i >= 32) {
            size_t n = SimdBase64Block(s + i, len - i, out + o);

            i += n;
            o += n / 4 * 3;
            data += n;
            scalar_until = i + 32;
            if (i == len) {
                break;
            }
        }
        c = (uint8_t)s[i++];
        if (c == ' ' || c == '\n' || c == '\r' || c == '\t') {
            scalar_until = 0;
            continue;
        }
        if (c == '=') {
            pads++;
            continue;
        }
        d = c < 128 ? simd_base64_values[c] : 255;
        if (pads || d == 255) {
            goto fail;
        }
        data++;
        acc = (acc << 6 | d) & 0xFFF;
        acc_len += 6;
        if (acc_len >= 8) {
            acc_len -= 8;
            out[o++] = (uint8_t)(acc >> acc_len);
        }
    }
    total = data + pads;
    pads += (4 - total % 4) % 4;
    if (!total || acc_len > 4 || (acc & ((1u << acc_len) - 1)) || pads != acc_len / 2) {
        goto fail;
    }
    *out_len = o;
    return out;
fail:
    free(out);
    return NULL;
}

static inline __attribute__((always_inline)) void
SimdWidenPairs(void *dst, const uint8_t *src, size_t n, uint32_t high)
{
    uint8_t *out = dst;
    size_t i = 0;

#if defined(__AVX2__)
    __m256i hi = _mm256_set1_epi64x((long long)((uint64_t)high << 32));

    for (; i + 8 <= n; i += 8) {
        __m128i b = _mm_loadl_epi64((const __m128i *)(src + i));

        _mm256_storeu_si256((__m256i *)(out + i * 8), _mm256_or_si256(_mm256_cvtepu8_epi64(b), hi));
        _mm256_storeu_si256((__m256i *)(out + i * 8 + 32), _mm256_or_si256(_mm256_cvtepu8_epi64(_mm_srli_si128(b, 4)), hi));
    }
#else
    uint32x4_t ids = vdupq_n_u32(high);

    for (; i + 8 <= n; i += 8) {
        uint16x8_t w = vmovl_u8(vld1_u8(src + i));

        vst2q_u32((uint32_t *)(out + i * 8), (uint32x4x2_t){ { vmovl_u16(vget_low_u16(w)), ids } });
        vst2q_u32((uint32_t *)(out + i * 8 + 32), (uint32x4x2_t){ { vmovl_u16(vget_high_u16(w)), ids } });
    }
#endif
    for (; i < n; i++) {
        uint64_t v = src[i] | (uint64_t)high << 32;

        memcpy(out + i * 8, &v, sizeof v);
    }
}
