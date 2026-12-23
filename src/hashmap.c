#include "hashmap.h"

#include <assert.h>
#include <string.h>

#define HASHMAP_MIN_CAPACITY 32

/* At most half of them are used, so that few hashes share a place. */
static uint32_t
HashMapSlots(hashmap_params params)
{
    uint32_t slots = 2;

    assert(params.capacity <= 1u << 30); /* Or slots wraps to 0. */
    while (slots / 2 < params.capacity) {
        slots *= 2;
    }
    return slots;
}

static size_t
HashMapMemory(hashmap_params params)
{
    return sizeof(hashmap) + HashMapSlots(params) * sizeof(hashmap_slot);
}

static hashmap *
HashMapPlaceInMemory(hashmap_params params, void *memory)
{
    hashmap *m = memory;

    m->mask = HashMapSlots(params) - 1;
    m->capacity = params.capacity;
    return m;
}

static void
HashMapPut(hashmap *m, uint32_t hash, uint32_t id)
{
    uint32_t i = hash & m->mask;

    assert(m->len < m->capacity && id != HASHMAP_NONE);
    while (m->slots[i].id) {
        i = (i + 1) & m->mask;
    }
    m->slots[i] = (hashmap_slot){ hash, id + 1 };
    m->len++;
}

static inline __attribute__((always_inline)) uint32_t
HashMapNext(const hashmap *m, uint32_t hash, uint32_t *probe)
{
    while (m) {
        hashmap_slot s = m->slots[(hash + (*probe)++) & m->mask];

        if (!s.id) {
            break;
        }
        if (s.hash == hash) {
            return s.id - 1;
        }
    }
    return HASHMAP_NONE;
}

static void
HashMapClear(hashmap *m)
{
    if (m) {
        m->len = 0;
        memset(m->slots, 0, ((size_t)m->mask + 1) * sizeof *m->slots);
    }
}

static hashmap *
HashMapReserve(hashmap *m, arena *a)
{
    hashmap_params params = { .capacity = m ? m->capacity * 2 : HASHMAP_MIN_CAPACITY };
    hashmap *larger;

    if (m && m->len < m->capacity) {
        return m;
    }
    larger = HashMapPlaceInMemory(params, ArenaPush(a, HashMapMemory(params)));
    for (uint32_t i = 0; m && i <= m->mask; i++) {
        if (m->slots[i].id) {
            HashMapPut(larger, m->slots[i].hash, m->slots[i].id - 1);
        }
    }
    return larger;
}
