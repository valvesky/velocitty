#include "num.h"

static inline uint16_t
NumSat16(uint64_t v)
{
    return (uint16_t)MIN(v, UINT16_MAX);
}

static inline int16_t
NumSatI16(int64_t v)
{
    return (int16_t)CLAMP(v, INT16_MIN, INT16_MAX);
}

static inline uint16_t
NumSatAdd16(uint32_t a, uint32_t b)
{
    return NumSat16((uint64_t)a + b);
}

static inline uint16_t
NumSatSub16(uint16_t a, uint16_t b)
{
    return a > b ? (uint16_t)(a - b) : 0;
}

static inline size_t
NumBitWords(size_t n)
{
    return (n + 63) / 64;
}

static inline bool
NumBitGet(const uint64_t *words, size_t i)
{
    return words[i / 64] >> (i % 64) & 1;
}

static inline void
NumBitSet(uint64_t *words, size_t i)
{
    words[i / 64] |= 1ull << (i % 64);
}

static inline void
NumBitClear(uint64_t *words, size_t i)
{
    words[i / 64] &= ~(1ull << (i % 64));
}

static inline uint16_t
NumBe16(const uint8_t *p)
{
    return (uint16_t)(p[0] << 8 | p[1]);
}

static inline uint32_t
NumBe32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static inline void
NumPutBe32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static inline __attribute__((always_inline)) uint64_t
NumHash(uint64_t h, uint64_t v)
{
    h = (h ^ v) * 0x9E3779B97F4A7C15ull;
    return h ^ h >> 32;
}
