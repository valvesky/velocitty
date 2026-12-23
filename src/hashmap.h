#pragma once
/*
Map from a hash to ids, for finding items the caller keeps in an array. The caller
compares the keys: the map never sees them. No map at all is an empty one.

    uint32_t probe = 0, id;

    while ((id = HashMapNext(map, hash, &probe)) != HASHMAP_NONE) {
        if (StrEq(names[id], name)) {
            return id;
        }
    }
*/
#include "allocators.h"

#define HASHMAP_NONE UINT32_MAX

typedef struct {
    uint32_t capacity; /* the most ids it will hold */
} hashmap_params;

typedef struct {
    uint32_t hash;
    uint32_t id; /* plus one; 0 is an empty slot */
} hashmap_slot;

typedef struct {
    uint32_t     capacity;
    uint32_t     len;
    uint32_t     mask;
    hashmap_slot slots[];
} hashmap;

static size_t HashMapMemory(hashmap_params params);
static hashmap *HashMapPlaceInMemory(hashmap_params params, void *memory);
static void HashMapPut(hashmap *m, uint32_t hash, uint32_t id);
static uint32_t HashMapNext(const hashmap *m, uint32_t hash, uint32_t *probe);
static void HashMapClear(hashmap *m);

/* A map with room for another id: m, or one twice as large in a, with the same
   ids. */
static hashmap *HashMapReserve(hashmap *m, arena *a);
