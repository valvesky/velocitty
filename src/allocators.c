#include "allocators.h"
#include "num.h"
#include "platform.h"

#include <assert.h>
#include <string.h>

/* Released arenas, each kept at its own base. Memory from the system takes longer
   to get than most images take to decode. */
static arena *arena_spares[ARENA_SPARES];

static size_t
ArenaRound(size_t size, size_t to)
{
    return (size + to - 1) / to * to;
}

static bool
ArenaTakeSpare(arena *a)
{
    for (size_t i = 0; i < ARENA_SPARES; i++) {
        arena *spare = __atomic_exchange_n(&arena_spares[i], NULL, __ATOMIC_ACQUIRE);

        if (spare) {
            *a = *spare;
            memset(spare, 0, sizeof *spare);
            return true;
        }
    }
    return false;
}

/* a is cleared. False if there are enough of them. */
static bool
ArenaKeepSpare(const arena *a)
{
    arena *spare = (arena *)a->base;

    *spare = *a;
    for (size_t i = 0; i < ARENA_SPARES; i++) {
        arena *none = NULL;

        if (__atomic_compare_exchange_n(&arena_spares[i], &none, spare, false, __ATOMIC_RELEASE, __ATOMIC_RELAXED)) {
            return true;
        }
    }
    return false;
}

/* Whether size bytes fit after the first at. */
static bool
ArenaFits(arena *a, size_t at, size_t size)
{
    if (!a->base && (a->size || !ArenaTakeSpare(a))) {
        a->size = a->size ? a->size : ARENA_RESERVE;
        a->base = PlatformMemoryReserve(a->size);
        a->size = a->base ? a->size : 0;
    }
    assert(at <= a->size);
    return size <= a->size - at;
}

static void *
ArenaTryPushRaw(arena *a, size_t size)
{
    size_t at = a->used, used, end;

    if (!ArenaFits(a, at, size)) {
        return NULL;
    }
    used = at + ArenaRound(size, ARENA_ALIGN);
    end = ArenaRound(used, ARENA_COMMIT);
    if (used > a->committed) {
        if (!PlatformMemoryCommit(a->base + a->committed, end - a->committed)) {
            return NULL;
        }
        a->committed = end;
    }
    a->used = used;
    return a->base + at;
}

static void *
ArenaTryPush(arena *a, size_t size)
{
    size_t at = a->used;
    void *p = ArenaTryPushRaw(a, size);

    if (p && at < a->dirty) {
        memset(p, 0, MIN(a->used, a->dirty) - at);
    }
    return p;
}

static void *
ArenaPush(arena *a, size_t size)
{
    void *p = ArenaTryPush(a, size);

    if (!p) {
        PlatformFatal("out of memory");
    }
    return p;
}

static void *
ArenaPushRaw(arena *a, size_t size)
{
    void *p = ArenaTryPushRaw(a, size);

    if (!p) {
        PlatformFatal("out of memory");
    }
    return p;
}

static arena
ArenaSplit(arena *a, size_t size)
{
    size_t at = a->committed;

    size = ArenaRound(size, ARENA_COMMIT);
    if (!ArenaFits(a, at, size)) {
        PlatformFatal("out of memory");
    }
    a->used = a->committed = at + size;
    a->split = true;
    return (arena){ .base = a->base + at, .size = size };
}

static bool
ArenaTryGrow(arena *a, size_t size)
{
    return size <= a->used || ArenaTryPush(a, size - a->used);
}

static void
ArenaGrow(arena *a, size_t size)
{
    if (size > a->used) {
        ArenaPush(a, size - a->used);
    }
}

static void
ArenaRewind(arena *a, size_t used)
{
    size_t keep = ArenaRound(used, ARENA_COMMIT);

    assert(used <= a->used);
    if (a->split || a->used - used > ARENA_KEEP) {
        PlatformMemoryDecommit(a->base + keep, a->committed - keep);
        a->committed = a->used = keep;
        a->dirty = MIN(a->dirty, keep);
        a->split = a->split && used;
    }
    if (used < a->used) {
        memset(a->base + used, 0, a->used - used);
        a->used = used;
    }
}

static void
ArenaDrop(arena *a, size_t used)
{
    assert(used <= a->used);
    if (a->split || a->used - used > ARENA_KEEP) {
        ArenaRewind(a, used);
        return;
    }
    a->dirty = MAX(a->dirty, a->used);
    a->used = used;
}

static void
ArenaRelease(arena *a)
{
    if (a->base) {
        bool small = a->size == ARENA_RESERVE && a->committed && !a->split && a->committed <= ARENA_KEEP;

        if (small) {
            ArenaRewind(a, 0);
        }
        if (!small || !ArenaKeepSpare(a)) {
            PlatformMemoryRelease(a->base, a->size);
        }
    }
    *a = (arena){ 0 };
}
