#pragma once
/*
Backing memory. Zero is initialization: a zeroed arena is an empty one, and the
memory it hands out is zeroed. Structs are placed in there, and all go at once
when the arena does.

    glyph_cache_params params = { .capacity = 2048 };
    glyph_cache *cache = GlyphCachePlaceInMemory(params, ArenaPush(a, GlyphCacheMemory(params)));

Memory that runs out ends the program, so these do not fail. The Try ones
do: they are for sizes that come from outside.

An arena that needs more addresses than ARENA_RESERVE starts with their number as its
size. Some systems have only 512 GB of them, so the others are to be small.
*/
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define ARENA_ALIGN   16
#define ARENA_COMMIT  ((size_t)64 << 10)
#define ARENA_RESERVE ((size_t)2 << 30)  /* of addresses: only what is pushed takes memory */
#define ARENA_KEEP    ((size_t)1 << 20)  /* more than this goes back to the system */
#define ARENA_SPARES  4 /* released arenas kept for new ones, if they are no larger than that */

typedef struct {
    uint8_t *base;
    size_t   size;
    size_t   used;
    size_t   committed;
    size_t   dirty; /* up to where there may be other than zeros past used */
    bool     split; /* not all of committed is memory */
} arena;

static void *ArenaPush(arena *a, size_t size);
static void *ArenaTryPush(arena *a, size_t size);

/* An arena in a, for an array that grows: alone in there, it never has to move.
   ArenaGrow makes the array at its base at least size bytes long. */
static arena ArenaSplit(arena *a, size_t size);
static void ArenaGrow(arena *a, size_t size);
static bool ArenaTryGrow(arena *a, size_t size);

/* Take back what was pushed since used was this. The system gets the memory, unless
   it is little. */
static void ArenaRewind(arena *a, size_t used);

/* For what is over soon and needs no zeros, as with malloc. Dropping it is quicker
   than rewinding: only what ArenaPush hands out of it later is zeroed. */
static void *ArenaPushRaw(arena *a, size_t size);
static void ArenaDrop(arena *a, size_t used);

/* Not for those that were split off: they go with the arena they are in. */
static void ArenaRelease(arena *a);
