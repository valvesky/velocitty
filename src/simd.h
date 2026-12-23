#pragma once

#include "platform.h"

#if defined(__AVX512BW__)
#define SIMD_WIDTH 64
#elif defined(__AVX2__)
#define SIMD_WIDTH 32
#elif defined(__aarch64__) && defined(__ARM_NEON)
#define SIMD_WIDTH 16
#else
#error "Velocitty requires an x86-64 CPU with AVX2 (-march=x86-64-v3 or newer) or an ARM64 CPU"
#endif

#define SIMD_BLOCK         64
#define SIMD_BLOCK_READ    (SIMD_BLOCK + 16)
#define SIMD_LANES         (SIMD_WIDTH == 64 ? ~0ull : (1ull << (SIMD_WIDTH % 64)) - 1)
#define SIMD_ASCII_STRETCH SIZE_MAX
#define SIMD_PAT3          0x9249249249249249ull
#define SIMD_PAT2          0x5555555555555555ull

typedef uint8_t  simd_u8    __attribute__((vector_size(SIMD_WIDTH)));
typedef int8_t   simd_i8    __attribute__((vector_size(SIMD_WIDTH)));
typedef uint8_t  simd_u8h   __attribute__((vector_size(SIMD_WIDTH / 2)));
typedef uint16_t simd_u16   __attribute__((vector_size(SIMD_WIDTH)));
typedef uint8_t  simd_u8x16 __attribute__((vector_size(16)));
typedef uint16_t simd_u16x8 __attribute__((vector_size(16)));
typedef uint32_t simd_u32x4 __attribute__((vector_size(16)));
typedef uint32_t simd_u32x8 __attribute__((vector_size(32)));
typedef uint64_t simd_u64   __attribute__((vector_size(SIMD_WIDTH)));

typedef enum {
    SIMD_LESS_THAN,
    SIMD_GREATER_THAN,
    SIMD_EQUAL_EITHER,
    SIMD_OUT_RANGE,
} simd_op;

typedef struct {
    uint32_t stop;
    uint32_t plain;
} text_scan;

typedef enum {
    UTF8_NON_ASCII,
    UTF8_PRINTABLE,
} utf8_mode;

typedef struct {
    size_t read;
    size_t written;
    bool   done;
} utf8_run;

static uint64_t SimdBits(simd_i8 m);
static simd_i8 SimdAtMost(simd_u8 a, uint8_t b);
static simd_i8 SimdAtLeast(simd_u8 a, uint8_t b);

static uint32_t SimdSkipToLowerThan(str s, uint8_t threshold);
static uint32_t SimdSkipToGreaterThan(str s, uint8_t threshold);
static uint32_t SimdSkipEqualEither(str s, uint8_t a, uint8_t b);
static uint32_t SimdSkipOutRange(str s, uint8_t min, uint8_t max);

static text_scan SimdScanText(str s, str stops);
static uint8_t SimdUtf8SeqLen(uint8_t lead);
static bool SimdUtf8DecodeSeq(str seq, uint32_t *cp);
static bool SimdUtf8DecodeStep(str src, size_t *i, uint32_t *cp);

static utf8_run SimdUtf8DecodeRun(utf8_mode mode, str src, uint32_t *dst, size_t dst_len);
static size_t SimdBase64Decode(const char *src, size_t len, uint8_t *dst);

/* Skips white space and does without padding. dst has room for src.len / 4 * 3 + 3
   bytes, and may be where src is, or before it. SIZE_MAX if src is not valid. */
static size_t SimdBase64DecodeText(str src, uint8_t *dst);
static void SimdWidenPairs(void *dst, const uint8_t *src, size_t n, uint32_t high);
