#pragma once
/*
Integer helpers: limits, bit sets, big-endian bytes and hashing.
*/
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* These evaluate their arguments more than once. */
#define MIN(a, b)        ((a) < (b) ? (a) : (b))
#define MAX(a, b)        ((a) > (b) ? (a) : (b))
#define CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : (v) > (hi) ? (hi) : (v))

/* Results that do not fit become the nearest value that does. */
static uint16_t NumSat16(uint64_t v);
static int16_t NumSatI16(int64_t v);
static uint16_t NumSatAdd16(uint32_t a, uint32_t b);
static uint16_t NumSatSub16(uint16_t a, uint16_t b);

/* Sets of bits, kept in NumBitWords(n) words for n bits. */
static size_t NumBitWords(size_t n);
static bool NumBitGet(const uint64_t *words, size_t i);
static void NumBitSet(uint64_t *words, size_t i);
static void NumBitClear(uint64_t *words, size_t i);

static uint16_t NumBe16(const uint8_t *p);
static uint32_t NumBe32(const uint8_t *p);
static void NumPutBe32(uint8_t *p, uint32_t v);

/* Mix v into the hash h. All bits of the result are good, also the low ones. */
static uint64_t NumHash(uint64_t h, uint64_t v);
