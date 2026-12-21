#include "grid.h"
#include "simd.h"

typedef char grid_cell_is_8_bytes[sizeof(cell) == 8 ? 1 : -1];
typedef char grid_style_is_16_bytes[sizeof(style) == 16 ? 1 : -1];

static const color vga_palette[16] = {
    { 0, 0, 0, 255 },      { 170, 0, 0, 255 },    { 0, 170, 0, 255 },    { 170, 85, 0, 255 },
    { 0, 0, 170, 255 },    { 170, 0, 170, 255 },  { 0, 170, 170, 255 },  { 170, 170, 170, 255 },
    { 85, 85, 85, 255 },   { 255, 85, 85, 255 },  { 85, 255, 85, 255 },  { 255, 255, 85, 255 },
    { 85, 85, 255, 255 },  { 255, 85, 255, 255 }, { 85, 255, 255, 255 }, { 255, 255, 255, 255 },
};

static color
GridColorSchemeColor(const color_scheme *s, uint8_t i)
{
    static const uint8_t levels[6] = { 0, 95, 135, 175, 215, 255 };
    uint8_t v;

    if (i < 16) {
        return s->palette[i];
    }
    if (i < 232) {
        uint8_t x = (uint8_t)(i - 16);

        return (color){ levels[x / 36], levels[(x % 36) / 6], levels[x % 6], 255 };
    }
    v = (uint8_t)(8 + 10 * (i - 232));
    return (color){ v, v, v, 255 };
}

static void
GridColorSchemeDefault(color_scheme *s)
{
    s->fg = vga_palette[7];
    s->bg = vga_palette[0];
    s->cursor = vga_palette[7];
    memcpy(s->palette, vga_palette, sizeof s->palette);
}

static bool
GridColorSchemeDark(const color_scheme *s)
{
    return (unsigned)s->bg.r + s->bg.g + s->bg.b < 384;
}

static pen
GridPenOf(const color_scheme *s)
{
    return (pen){ .fg = s->fg, .bg = s->bg, .fg_index = -1 };
}

static inline __attribute__((always_inline)) style
GridStyleDefault(void)
{
    return (style){ .fg = vga_palette[7], .bg = vga_palette[0] };
}

static inline __attribute__((always_inline)) void
GridStyleKey(style s, uint64_t *lo, uint64_t *hi)
{
    uint32_t fg, bg;

    memcpy(&fg, &s.fg, 4);
    memcpy(&bg, &s.bg, 4);
    *lo = fg | (uint64_t)bg << 32;
    *hi = s.ul.r | (uint32_t)s.ul.g << 8 | (uint32_t)s.ul.b << 16 | (uint64_t)s.attrs << 24 | (uint64_t)s.image_lo << 40 |
          (uint64_t)s.image_hi << 56;
}

static inline __attribute__((always_inline)) style
GridStyleFromKey(uint64_t lo, uint64_t hi)
{
    style s;
    uint32_t fg = (uint32_t)lo, bg = (uint32_t)(lo >> 32);

    memcpy(&s.fg, &fg, 4);
    memcpy(&s.bg, &bg, 4);
    s.ul = (rgb){ (uint8_t)hi, (uint8_t)(hi >> 8), (uint8_t)(hi >> 16) };
    s.attrs = (attrs)(hi >> 24);
    s.image_lo = (uint16_t)(hi >> 40);
    s.image_hi = (uint8_t)(hi >> 56);
    return s;
}

static inline __attribute__((always_inline)) underline
GridAttrsUnderline(attrs a)
{
    return (underline)((a & ATTR_UNDERLINE) >> ATTR_UNDERLINE_SHIFT);
}

static inline __attribute__((always_inline)) attrs
GridAttrsWithUnderline(attrs a, underline u)
{
    return (attrs)((a & ~ATTR_UNDERLINE) | (unsigned)u << ATTR_UNDERLINE_SHIFT);
}

static inline __attribute__((always_inline)) bool
GridStyleEqual(style a, style b)
{
    uint64_t alo, ahi, blo, bhi;

    GridStyleKey(a, &alo, &ahi);
    GridStyleKey(b, &blo, &bhi);
    return alo == blo && ahi == bhi;
}

static inline uint32_t
GridStyleImage(style s)
{
    return s.image_lo | (uint32_t)s.image_hi << 16;
}

static inline __attribute__((always_inline)) void
GridStyleSetImage(style *s, uint32_t image)
{
    s->image_lo = (uint16_t)image;
    s->image_hi = (uint8_t)(image >> 16);
}

static inline uint32_t
GridStyleLinkId(style s)
{
    return (s.attrs & ATTR_LINK) ? GridStyleImage(s) : 0;
}

static inline uint32_t
GridStylePlaceholderImage(style s)
{
    return (s.attrs & ATTR_LINK) ? 0 : GridStyleImage(s);
}

static inline __attribute__((always_inline)) bool
GridCellIsCluster(cell c)
{
    return c.codepoint >= CLUSTER_BASE;
}

static inline uint64_t
GridCellBits(cell c)
{
    return (uint64_t)c.codepoint | (uint64_t)c.style << 32;
}

static inline __attribute__((always_inline)) cell
GridBitsCell(uint64_t bits)
{
    return (cell){ (uint32_t)bits, (uint32_t)(bits >> 32) };
}

static inline __attribute__((always_inline)) void
GridFillCells(cell *dst, size_t n, cell value)
{
    uint64_t bits = GridCellBits(value);
    simd_u64 pat = (simd_u64){ 0 } + bits;
    size_t i = 0;

    for (; i + 8 <= n; i += 8) {
#pragma GCC unroll 8
        for (unsigned k = 0; k < 64 / SIMD_WIDTH; k++) {
            memcpy(dst + i + k * (SIMD_WIDTH / 8), &pat, sizeof pat);
        }
    }
    for (; i < n; i++) {
        memcpy(dst + i, &bits, 8);
    }
}

static uint32_t
GridGrownLimit(uint32_t limit, uint32_t live, uint32_t max)
{
    uint64_t doubled = (uint64_t)limit * 2;

    if ((uint64_t)live * 2 <= limit) {
        return limit;
    }
    return (uint32_t)(doubled < max ? doubled : max);
}

static inline uint64_t
GridMix(uint64_t h)
{
    h ^= h >> 32;
    h *= 0xD6E8FEB86659FD93ull;
    h ^= h >> 32;
    return h;
}

static uint64_t
GridClustersHash(const uint32_t *cps, size_t len)
{
    uint64_t h = 0x9E3779B97F4A7C15ull ^ len;

    for (size_t i = 0; i < len; i++) {
        h = (h ^ cps[i]) * 0x100000001B3ull;
        h ^= h >> 29;
    }
    return GridMix(h);
}

static void
GridClustersFree(clusters *c)
{
    free(c->cps);
    free(c->spans);
    free(c->map);
    memset(c, 0, sizeof *c);
    c->limit = CLUSTERS_DEFAULT_LIMIT;
}

static inline const uint32_t *
GridClustersGet(const clusters *c, uint32_t id, size_t *len)
{
    cluster_span s = c->spans[id];

    *len = s.len;
    return c->cps + s.off;
}

static void
GridClustersMapPut(clusters *c, uint32_t id)
{
    uint32_t mask = c->map_cap - 1;
    uint32_t i = (uint32_t)c->spans[id].hash & mask;

    while (c->map[i]) {
        i = (i + 1) & mask;
    }
    c->map[i] = id + 1;
    c->map_len++;
}

static int
GridClustersMapReserve(clusters *c)
{
    uint32_t cap = c->map_cap ? c->map_cap : 16;
    uint32_t *old = c->map;
    uint32_t old_cap = c->map_cap;

    while ((uint64_t)(c->map_len + 1) * 5 > (uint64_t)cap * 4) {
        cap *= 2;
    }
    if (cap == c->map_cap) {
        return 0;
    }
    c->map = calloc(cap, sizeof *c->map);
    if (!c->map) {
        c->map = old;
        return -1;
    }
    c->map_cap = cap;
    c->map_len = 0;
    for (uint32_t i = 0; i < old_cap; i++) {
        if (old[i]) {
            GridClustersMapPut(c, old[i] - 1);
        }
    }
    free(old);
    return 0;
}

static uint32_t
GridClustersFind(const clusters *c, const uint32_t *cps, size_t len, uint64_t h)
{
    uint32_t mask = c->map_cap - 1;
    uint32_t i;

    if (!c->map_cap) {
        return UINT32_MAX;
    }
    for (i = (uint32_t)h & mask; c->map[i]; i = (i + 1) & mask) {
        uint32_t id = c->map[i] - 1;
        cluster_span s = c->spans[id];

        if (s.hash == h && s.len == len && !memcmp(c->cps + s.off, cps, len * sizeof *cps)) {
            return id;
        }
    }
    return UINT32_MAX;
}

static int
GridGrow(void **ptr, size_t *cap, size_t need, size_t size)
{
    size_t n = *cap ? *cap : 16;
    void *p;

    if (need <= *cap) {
        return 0;
    }
    while (n < need) {
        n *= 2;
    }
    p = realloc(*ptr, n * size);
    if (!p) {
        return -1;
    }
    *ptr = p;
    *cap = n;
    return 0;
}

static bool
GridClustersIntern(clusters *c, const uint32_t *cps, size_t len, uint32_t *out)
{
    size_t n = c->spans_len;
    uint64_t h = GridClustersHash(cps, len);
    uint32_t id = GridClustersFind(c, cps, len, h);

    if (id != UINT32_MAX) {
        *out = id;
        return true;
    }
    if (n >= CLUSTERS_MAX_IDS) {
        return false;
    }
    if (GridGrow((void **)&c->cps, &c->cps_cap, c->cps_len + len, sizeof *c->cps) ||
        GridGrow((void **)&c->spans, &c->spans_cap, n + 1, sizeof *c->spans) || GridClustersMapReserve(c)) {
        return false;
    }
    c->spans[n] = (cluster_span){ (uint32_t)c->cps_len, (uint32_t)len, h };
    memcpy(c->cps + c->cps_len, cps, len * sizeof *cps);
    c->cps_len += len;
    c->spans_len = n + 1;
    GridClustersMapPut(c, (uint32_t)n);
    *out = (uint32_t)n;
    return true;
}

static void
GridClustersRebuildMap(clusters *c)
{
    if (c->map_cap) {
        memset(c->map, 0, c->map_cap * sizeof *c->map);
    }
    c->map_len = 0;
    for (size_t i = 0; i < c->spans_len; i++) {
        if (GridClustersMapReserve(c)) {
            break;
        }
        GridClustersMapPut(c, (uint32_t)i);
    }
}

static inline uint32_t
GridStylesHash(uint64_t lo, uint64_t hi)
{
    return (uint32_t)GridMix(lo * 0x9E3779B97F4A7C15ull ^ hi);
}

static void
GridStylesMapPut(styles *s, uint64_t lo, uint64_t hi, uint32_t id)
{
    uint32_t mask = s->map_cap - 1;
    uint32_t i;

    for (i = GridStylesHash(lo, hi) & mask; s->map[i]; i = (i + 1) & mask) {
        uint64_t klo, khi;

        GridStyleKey(s->list[s->map[i] - 1], &klo, &khi);
        if (klo == lo && khi == hi) {
            s->map[i] = id + 1;
            return;
        }
    }
    s->map[i] = id + 1;
    s->map_len++;
}

static int
GridStylesMapReserve(styles *s)
{
    uint32_t cap = s->map_cap ? s->map_cap : 64;
    uint32_t *old = s->map;
    uint32_t old_cap = s->map_cap;

    while ((uint64_t)(s->map_len + 1) * 2 > cap) {
        cap *= 2;
    }
    if (cap == s->map_cap) {
        return 0;
    }
    s->map = calloc(cap, sizeof *s->map);
    if (!s->map) {
        s->map = old;
        return -1;
    }
    s->map_cap = cap;
    s->map_len = 0;
    for (uint32_t i = 0; i < old_cap; i++) {
        if (old[i]) {
            uint64_t lo, hi;

            GridStyleKey(s->list[old[i] - 1], &lo, &hi);
            GridStylesMapPut(s, lo, hi, old[i] - 1);
        }
    }
    free(old);
    return 0;
}

static uint32_t
GridStylesFind(const styles *s, uint64_t lo, uint64_t hi)
{
    uint32_t mask = s->map_cap - 1;

    for (uint32_t i = GridStylesHash(lo, hi) & mask; s->map[i]; i = (i + 1) & mask) {
        uint64_t klo, khi;

        GridStyleKey(s->list[s->map[i] - 1], &klo, &khi);
        if (klo == lo && khi == hi) {
            return s->map[i] - 1;
        }
    }
    return UINT32_MAX;
}

static void
GridStylesForget(styles *s)
{
    for (unsigned i = 0; i < STYLES_CACHE_LEN; i++) {
        s->cache[i] = (styles_entry){ UINT64_MAX, UINT64_MAX, 0 };
    }
    s->last = (styles_entry){ UINT64_MAX, UINT64_MAX, 0 };
}

static void
GridStylesRebuildMap(styles *s)
{
    memset(s->map, 0, s->map_cap * sizeof *s->map);
    s->map_len = 0;
    for (size_t i = 0; i < s->list_len; i++) {
        uint64_t lo, hi;

        if (GridStylesMapReserve(s)) {
            break;
        }
        GridStyleKey(s->list[i], &lo, &hi);
        GridStylesMapPut(s, lo, hi, (uint32_t)i);
    }
    GridStylesForget(s);
    s->gen++;
}

static styles *
GridStylesCreate(void)
{
    styles *s = calloc(1, sizeof *s);
    uint64_t lo, hi;

    if (!s) {
        return NULL;
    }
    s->limit = STYLES_DEFAULT_LIMIT;
    s->clusters.limit = CLUSTERS_DEFAULT_LIMIT;
    GridStylesForget(s);
    if (GridGrow((void **)&s->list, &s->list_cap, 1, sizeof *s->list) || GridStylesMapReserve(s)) {
        free(s->list);
        free(s);
        return NULL;
    }
    s->list[0] = GridStyleDefault();
    s->list_len = 1;
    GridStyleKey(s->list[0], &lo, &hi);
    GridStylesMapPut(s, lo, hi, 0);
    return s;
}

static void
GridStylesDestroy(styles *s)
{
    free(s->list);
    free(s->map);
    GridClustersFree(&s->clusters);
    free(s);
}

static inline const uint32_t *
GridStylesText(const styles *s, cell c, uint32_t *one, size_t *len)
{
    if (GridCellIsCluster(c)) {
        return GridClustersGet(&s->clusters, c.codepoint - CLUSTER_BASE, len);
    }
    *one = c.codepoint;
    *len = 1;
    return one;
}

static inline uint32_t
GridStylesBase(const styles *s, cell c)
{
    size_t len;

    if (!GridCellIsCluster(c)) {
        return c.codepoint;
    }
    return GridClustersGet(&s->clusters, c.codepoint - CLUSTER_BASE, &len)[0];
}

static uint64_t *
GridBitsAlloc(size_t n)
{
    return calloc((n + 63) / 64 ? (n + 63) / 64 : 1, sizeof(uint64_t));
}

static void
GridStylesCompactClusters(styles *s)
{
    clusters *c = &s->clusters;
    size_t n = c->spans_len;
    uint64_t *live = GridBitsAlloc(n);
    uint32_t *remap = malloc((n ? n : 1) * sizeof *remap);
    uint32_t next = 0;
    uint32_t off = 0;

    if (!live || !remap) {
        free(live);
        free(remap);
        return;
    }
    for (int r = 0; r < 2; r++) {
        styles_root root = s->roots[r];

        for (size_t i = 0; i < root.cells_len; i++) {
            if (GridCellIsCluster(root.cells[i])) {
                uint32_t id = root.cells[i].codepoint - CLUSTER_BASE;

                live[id / 64] |= 1ull << (id % 64);
            }
        }
        for (size_t i = 0; i < root.tail_len; i++) {
            cell t = GridBitsCell(root.tail[i]);

            if (GridCellIsCluster(t)) {
                uint32_t id = t.codepoint - CLUSTER_BASE;

                live[id / 64] |= 1ull << (id % 64);
            }
        }
    }
    for (size_t i = 0; i < n; i++) {
        cluster_span sp;

        if (!((live[i / 64] >> (i % 64)) & 1)) {
            continue;
        }
        sp = c->spans[i];
        remap[i] = next;
        memmove(c->cps + off, c->cps + sp.off, sp.len * sizeof *c->cps);
        c->spans[next] = (cluster_span){ off, sp.len, sp.hash };
        off += sp.len;
        next++;
    }
    c->spans_len = next;
    c->cps_len = off;
    for (int r = 0; r < 2; r++) {
        styles_root root = s->roots[r];

        for (size_t i = 0; i < root.cells_len; i++) {
            if (GridCellIsCluster(root.cells[i])) {
                root.cells[i].codepoint = CLUSTER_BASE + remap[root.cells[i].codepoint - CLUSTER_BASE];
            }
        }
    }
    GridClustersRebuildMap(c);
    c->limit = GridGrownLimit(c->limit, next, CLUSTERS_MAX_IDS);
    s->gen++;
    free(live);
    free(remap);
}

static uint32_t
GridStylesInternCluster(styles *s, const uint32_t *cps, size_t len)
{
    clusters *c = &s->clusters;
    uint32_t id;

    if (len == 1) {
        return cps[0];
    }
    if (c->spans_len >= c->limit) {
        GridStylesCompactClusters(s);
    }
    if (!GridClustersIntern(c, cps, len, &id)) {
        return cps[0];
    }
    return CLUSTER_BASE + id;
}

static inline __attribute__((always_inline)) style
GridStylesGet(const styles *s, style_id id)
{
    return s->list[id];
}

static inline __attribute__((always_inline)) style
GridStylesOf(const styles *s, cell c)
{
    return s->list[c.style];
}

static void
GridStylesCompact(styles *s)
{
    size_t n = s->list_len;
    uint64_t *live = GridBitsAlloc(n);
    style_id *remap = malloc((n ? n : 1) * sizeof *remap);
    style_id next = 0;

    if (!live || !remap) {
        free(live);
        free(remap);
        return;
    }
    live[0] |= 1;
    for (int r = 0; r < 2; r++) {
        styles_root root = s->roots[r];

        for (size_t i = 0; i < root.cells_len; i++) {
            style_id id = root.cells[i].style;

            live[id / 64] |= 1ull << (id % 64);
        }
        for (size_t i = 0; i < root.tail_len; i++) {
            style_id id = (style_id)(root.tail[i] >> 32);

            live[id / 64] |= 1ull << (id % 64);
        }
    }
    for (size_t i = 0; i < n; i++) {
        if ((live[i / 64] >> (i % 64)) & 1) {
            remap[i] = next;
            s->list[next++] = s->list[i];
        }
    }
    s->list_len = next;
    for (int r = 0; r < 2; r++) {
        styles_root root = s->roots[r];

        for (size_t i = 0; i < root.cells_len; i++) {
            root.cells[i].style = remap[root.cells[i].style];
        }
        for (size_t i = 0; i < root.tail_len; i++) {
            cell t = GridBitsCell(root.tail[i]);

            t.style = remap[t.style];
            root.tail[i] = GridCellBits(t);
        }
    }
    GridStylesRebuildMap(s);
    s->limit = GridGrownLimit(s->limit, next, UINT32_MAX);
    free(live);
    free(remap);
}

static style_id
GridStylesAdd(styles *s, uint64_t lo, uint64_t hi)
{
    style_id id;

    if (s->list_len >= s->limit) {
        GridStylesCompact(s);
    }
    if (GridGrow((void **)&s->list, &s->list_cap, s->list_len + 1, sizeof *s->list) || GridStylesMapReserve(s)) {
        return 0;
    }
    id = (style_id)s->list_len;
    s->list[id] = GridStyleFromKey(lo, hi);
    s->list_len++;
    GridStylesMapPut(s, lo, hi, id);
    return id;
}

static inline __attribute__((always_inline)) unsigned
GridStylesCacheSlot(uint64_t lo, uint64_t hi)
{
    return (unsigned)(((lo ^ hi) * 0x9E3779B97F4A7C15ull) >> (64 - STYLES_CACHE_BITS));
}

static __attribute__((noinline)) style_id
GridStylesLookup(styles *s, uint64_t lo, uint64_t hi)
{
    style_id id = GridStylesFind(s, lo, hi);

    return id != UINT32_MAX ? id : GridStylesAdd(s, lo, hi);
}

static __attribute__((noinline)) style_id
GridStylesInternMiss(styles *s, uint64_t lo, uint64_t hi, unsigned slot)
{
    style_id id = GridStylesLookup(s, lo, hi);

    s->cache[slot] = (styles_entry){ lo, hi, id };
    s->last = s->cache[slot];
    return id;
}

static inline __attribute__((always_inline)) style_id
GridStylesIntern(styles *s, style st)
{
    uint64_t lo, hi;
    unsigned slot;

    GridStyleKey(st, &lo, &hi);
    if (s->last.lo == lo && s->last.hi == hi) {
        return s->last.id;
    }
    slot = GridStylesCacheSlot(lo, hi);
    if (s->cache[slot].lo == lo && s->cache[slot].hi == hi) {
        s->last = s->cache[slot];
        return s->last.id;
    }
    return GridStylesInternMiss(s, lo, hi, slot);
}

static void
GridStylesRecolor(styles *s, void *ctx, void (*f)(void *ctx, style *st))
{
    for (size_t i = 0; i < s->list_len; i++) {
        f(ctx, &s->list[i]);
    }
    GridStylesRebuildMap(s);
}

static void
GridStylesForEachCell(const styles *s, void *ctx, void (*f)(void *ctx, cell c))
{
    for (int r = 0; r < 2; r++) {
        styles_root root = s->roots[r];

        for (size_t i = 0; i < root.cells_len; i++) {
            f(ctx, root.cells[i]);
        }
        for (size_t i = 0; i < root.tail_len; i++) {
            f(ctx, GridBitsCell(root.tail[i]));
        }
    }
}

static void
GridRegister(const grid *g)
{
    g->styles->roots[g->slot] = (styles_root){ g->cells, (size_t)g->width * g->cap, g->tail, g->cap };
}

static int
GridInit(grid *g, uint16_t cols, uint16_t rows, uint32_t cap, styles *s, uint8_t slot)
{
    size_t total = (size_t)cols * cap;
    cell blank = { ' ', 0 };

    memset(g, 0, sizeof *g);
    g->cells = malloc((total ? total : 1) * sizeof *g->cells);
    g->starts = malloc(cap * sizeof *g->starts);
    g->wraps = calloc(cap, sizeof *g->wraps);
    g->extent = calloc(cap, sizeof *g->extent);
    g->tail = malloc(cap * sizeof *g->tail);
    if (!g->cells || !g->starts || !g->wraps || !g->extent || !g->tail) {
        free(g->cells);
        free(g->starts);
        free(g->wraps);
        free(g->extent);
        free(g->tail);
        memset(g, 0, sizeof *g);
        return -1;
    }
    GridFillCells(g->cells, total, blank);
    for (uint32_t i = 0; i < cap; i++) {
        g->starts[i] = i * cols;
        g->tail[i] = GridCellBits(blank);
    }
    g->styles = s;
    g->slot = slot;
    g->width = cols;
    g->height = rows;
    g->lazy_clear = true;
    g->cap = cap;
    g->used = rows;
    g->pen = (pen){ .fg = vga_palette[7], .bg = vga_palette[0], .fg_index = -1 };
    g->saved.pen = g->pen;
    g->scroll_bottom = rows ? (uint16_t)(rows - 1) : 0;
    GridRegister(g);
    return 0;
}

static void
GridFree(grid *g)
{
    if (g->styles) {
        g->styles->roots[g->slot] = (styles_root){ 0 };
    }
    free(g->cells);
    free(g->starts);
    free(g->wraps);
    free(g->extent);
    free(g->tail);
    memset(g, 0, sizeof *g);
}

static void
GridMarkAllWritten(grid *g)
{
    for (uint32_t i = 0; i < g->cap; i++) {
        g->extent[i] = GRID_FULL_EXTENT;
    }
}

static inline uint32_t
GridLineIndex(const grid *g, uint32_t row)
{
    uint32_t i = g->head + row;

    return i >= g->cap ? i - g->cap : i;
}

static inline __attribute__((always_inline)) void
GridNoteWrite(grid *g, uint16_t row, uint16_t end)
{
    uint32_t j = GridLineIndex(g, row);

    if (g->extent[j] < end) {
        g->extent[j] = end;
    }
}

static inline __attribute__((always_inline)) void
GridSetRowWrap(grid *g, uint16_t row, bool wrapped)
{
    g->wraps[GridLineIndex(g, row)] = wrapped;
}

static inline __attribute__((always_inline)) cell *
GridGetCell(grid *g, uint16_t row, uint16_t col)
{
    uint32_t j = GridLineIndex(g, row);

    g->extent[j] = GRID_FULL_EXTENT;
    return &g->cells[g->starts[j] + col];
}

static inline __attribute__((always_inline)) cell *
GridCellPtr(grid *g, uint16_t row, uint16_t col)
{
    return &g->cells[g->starts[GridLineIndex(g, row)] + col];
}

static inline __attribute__((always_inline)) cell
GridCellAt(const grid *g, uint16_t row, uint16_t col)
{
    return g->cells[g->starts[GridLineIndex(g, row)] + col];
}

static inline __attribute__((always_inline)) cell *
GridRow(grid *g, uint16_t row)
{
    uint32_t j = GridLineIndex(g, row);

    g->extent[j] = GRID_FULL_EXTENT;
    return &g->cells[g->starts[j]];
}

static inline __attribute__((always_inline)) const cell *
GridRowConst(const grid *g, uint16_t row)
{
    return &g->cells[g->starts[GridLineIndex(g, row)]];
}

static inline uint32_t
GridViewIndex(const grid *g, uint16_t row)
{
    return (g->head + g->cap - g->scroll + row) % g->cap;
}

static inline __attribute__((always_inline)) const cell *
GridViewRow(const grid *g, uint16_t row)
{
    return &g->cells[g->starts[GridViewIndex(g, row)]];
}

static inline __attribute__((always_inline)) cell
GridViewCellAt(const grid *g, uint16_t row, uint16_t col)
{
    return g->cells[g->starts[GridViewIndex(g, row)] + col];
}

static inline __attribute__((always_inline)) bool
GridViewRowWrapped(const grid *g, uint16_t row)
{
    return g->wraps[GridViewIndex(g, row)] != 0;
}

static inline __attribute__((always_inline)) style
GridBlankStyle(const grid *g)
{
    style s = { .fg = g->pen.fg, .bg = g->pen.bg };

    s.attrs = g->pen.attrs & (ATTR_FG_EXPLICIT | ATTR_BG_EXPLICIT);
    return s;
}

static inline __attribute__((always_inline)) cell
GridBlankCell(const grid *g)
{
    return (cell){ ' ', GridStylesIntern(g->styles, GridBlankStyle(g)) };
}

static void
GridClearRange(grid *g, uint16_t row, uint16_t start_col, uint16_t end_col)
{
    uint32_t j = GridLineIndex(g, row);
    uint32_t off = g->starts[j];
    cell blank = GridBlankCell(g);
    uint64_t bits = GridCellBits(blank);

    if (start_col == 0 && end_col >= g->width) {
        uint16_t ext = g->extent[j];
        uint16_t n = end_col;

        if (g->lazy_clear && g->tail[j] == bits && ext != GRID_FULL_EXTENT && ext < end_col) {
            n = ext;
        }
        GridFillCells(g->cells + off, n, blank);
        g->extent[j] = 0;
        g->tail[j] = bits;
        return;
    }
    GridFillCells(g->cells + off + start_col, (size_t)(end_col - start_col), blank);
    if (g->extent[j] < end_col) {
        g->extent[j] = end_col;
    }
}

static void
GridHistoryScrollUp(grid *g, uint16_t n)
{
    uint16_t rows = g->height;

    for (uint16_t k = 0; k < n; k++) {
        if (++g->head == g->cap) {
            g->head = 0;
        }
        if (g->used < g->cap) {
            g->used++;
        }
        g->base++;
        GridClearRange(g, (uint16_t)(rows - 1), 0, g->width);
        GridSetRowWrap(g, (uint16_t)(rows - 1), false);
        if (g->scroll) {
            uint32_t max_scroll = g->used > rows ? g->used - rows : 0;

            g->scroll = g->scroll + 1 < max_scroll ? g->scroll + 1 : max_scroll;
        }
    }
}

static void
GridInsertCells(grid *g, uint16_t row, uint16_t col, uint16_t count)
{
    uint16_t cols = g->width;
    uint32_t j, off;
    uint16_t shift, copy;

    if (col >= cols) {
        return;
    }
    j = GridLineIndex(g, row);
    off = g->starts[j];
    shift = count < cols - col ? count : (uint16_t)(cols - col);
    copy = (uint16_t)(cols - col - shift);
    g->extent[j] = GRID_FULL_EXTENT;
    if (copy) {
        memmove(g->cells + off + col + shift, g->cells + off + col, copy * sizeof(cell));
    }
    GridFillCells(g->cells + off + col, shift, GridBlankCell(g));
}

static void
GridDeleteCells(grid *g, uint16_t row, uint16_t col, uint16_t count)
{
    uint16_t cols = g->width;
    uint32_t j, off;
    uint16_t del, copy;

    if (col >= cols) {
        return;
    }
    j = GridLineIndex(g, row);
    off = g->starts[j];
    del = count < cols - col ? count : (uint16_t)(cols - col);
    copy = (uint16_t)(cols - col - del);
    g->extent[j] = GRID_FULL_EXTENT;
    if (copy) {
        memmove(g->cells + off + col, g->cells + off + col + del, copy * sizeof(cell));
    }
    GridFillCells(g->cells + off + cols - del, del, GridBlankCell(g));
}

static void
GridReverseRows(grid *g, uint16_t lo, uint16_t hi)
{
    for (uint16_t a = lo, b = hi; a < b; a++, b--) {
        uint32_t i = GridLineIndex(g, a);
        uint32_t j = GridLineIndex(g, b);
        uint32_t st = g->starts[i];
        uint8_t w = g->wraps[i];
        uint16_t e = g->extent[i];
        uint64_t t = g->tail[i];

        g->starts[i] = g->starts[j];
        g->wraps[i] = g->wraps[j];
        g->extent[i] = g->extent[j];
        g->tail[i] = g->tail[j];
        g->starts[j] = st;
        g->wraps[j] = w;
        g->extent[j] = e;
        g->tail[j] = t;
    }
}

static void
GridRotateRowsUp(grid *g, uint16_t top, uint16_t bottom, uint16_t k)
{
    if (k == 0 || k > bottom - top) {
        return;
    }
    if (top == 0 && (uint32_t)bottom + 1 == g->cap) {
        g->head += k;
        if (g->head >= g->cap) {
            g->head -= g->cap;
        }
        return;
    }
    if (k == 1) {
        uint32_t first = GridLineIndex(g, top);
        uint32_t start = g->starts[first];
        uint8_t wrap = g->wraps[first];
        uint16_t ext = g->extent[first];
        uint64_t tl = g->tail[first];
        uint32_t dst = first;

        for (uint16_t r = top; r < bottom; r++) {
            uint32_t src = GridLineIndex(g, (uint32_t)r + 1);

            g->starts[dst] = g->starts[src];
            g->wraps[dst] = g->wraps[src];
            g->extent[dst] = g->extent[src];
            g->tail[dst] = g->tail[src];
            dst = src;
        }
        g->starts[dst] = start;
        g->wraps[dst] = wrap;
        g->extent[dst] = ext;
        g->tail[dst] = tl;
        return;
    }
    GridReverseRows(g, top, (uint16_t)(top + k - 1));
    GridReverseRows(g, (uint16_t)(top + k), bottom);
    GridReverseRows(g, top, bottom);
}

static void
GridScrollUp(grid *g, uint16_t top, uint16_t bottom, uint16_t n)
{
    uint16_t height = (uint16_t)(bottom - top + 1);
    uint16_t count = n < height ? n : height;

    GridRotateRowsUp(g, top, bottom, count);
    for (uint32_t r = (uint32_t)bottom + 1 - count; r <= bottom; r++) {
        GridClearRange(g, (uint16_t)r, 0, g->width);
        GridSetRowWrap(g, (uint16_t)r, false);
    }
}

static void
GridScrollDown(grid *g, uint16_t top, uint16_t bottom, uint16_t n)
{
    uint16_t height = (uint16_t)(bottom - top + 1);
    uint16_t count = n < height ? n : height;

    GridRotateRowsUp(g, top, bottom, (uint16_t)(height - count));
    for (uint32_t r = top; r < (uint32_t)top + count; r++) {
        GridClearRange(g, (uint16_t)r, 0, g->width);
        GridSetRowWrap(g, (uint16_t)r, false);
    }
}

static inline __attribute__((always_inline)) bool
GridFullRegion(const grid *g)
{
    return g->scroll_top == 0 && g->scroll_bottom + 1 == g->height;
}

static void
GridSaveCursor(grid *g)
{
    g->saved.cursor = g->cursor;
    g->saved.wrap_pending = g->wrap_pending;
    g->saved.pen = g->pen;
}

static void
GridRestoreCursor(grid *g)
{
    g->cursor = g->saved.cursor;
    g->wrap_pending = g->saved.wrap_pending;
    g->pen = g->saved.pen;
}

static void
GridReset(grid *g, const color_scheme *s)
{
    uint16_t rows = g->height;
    style st = { .fg = s->fg, .bg = s->bg };
    cell blank = { ' ', GridStylesIntern(g->styles, st) };

    GridFillCells(g->cells, (size_t)g->width * g->cap, blank);
    memset(g->extent, 0, g->cap * sizeof *g->extent);
    for (uint32_t i = 0; i < g->cap; i++) {
        g->tail[i] = GridCellBits(blank);
        g->starts[i] = i * g->width;
    }
    memset(g->wraps, 0, g->cap);
    g->head = 0;
    g->used = rows;
    g->scroll = 0;
    g->cursor = (cursor){ 0, 0 };
    g->wrap_pending = false;
    g->pen = GridPenOf(s);
    g->saved.cursor = (cursor){ 0, 0 };
    g->saved.wrap_pending = false;
    g->saved.pen = g->pen;
    g->scroll_top = 0;
    g->scroll_bottom = rows ? (uint16_t)(rows - 1) : 0;
}

static int
GridResizeTracking(grid *g, uint32_t cap)
{
    uint16_t *extent = malloc(cap * sizeof *extent);
    uint64_t *tail = malloc(cap * sizeof *tail);

    if (!extent || !tail) {
        free(extent);
        free(tail);
        return -1;
    }
    for (uint32_t i = 0; i < cap; i++) {
        extent[i] = GRID_FULL_EXTENT;
        tail[i] = GridCellBits((cell){ ' ', 0 });
    }
    free(g->extent);
    free(g->tail);
    g->extent = extent;
    g->tail = tail;
    return 0;
}

static int
GridNewRing(uint16_t cols, uint32_t cap, cell blank, cell **cells, uint32_t **starts, uint8_t **wraps)
{
    size_t total = (size_t)cols * cap;

    *cells = malloc((total ? total : 1) * sizeof **cells);
    *starts = malloc(cap * sizeof **starts);
    *wraps = calloc(cap, 1);
    if (!*cells || !*starts || !*wraps) {
        free(*cells);
        free(*starts);
        free(*wraps);
        return -1;
    }
    GridFillCells(*cells, total, blank);
    for (uint32_t i = 0; i < cap; i++) {
        (*starts)[i] = i * cols;
    }
    return 0;
}

static void
GridCommitRing(grid *g, uint16_t cols, uint32_t cap, cell *cells, uint32_t *starts, uint8_t *wraps)
{
    free(g->cells);
    free(g->starts);
    free(g->wraps);
    g->cells = cells;
    g->starts = starts;
    g->wraps = wraps;
    g->cap = cap;
    g->width = cols;
    GridRegister(g);
}

static void
GridClampScrollRegion(grid *g, uint16_t old_rows, uint16_t new_rows)
{
    if (g->scroll_top == 0 && g->scroll_bottom + 1 == old_rows) {
        g->scroll_bottom = (uint16_t)(new_rows - 1);
        return;
    }
    if (g->scroll_top >= new_rows) {
        g->scroll_top = 0;
    }
    if (g->scroll_bottom >= new_rows) {
        g->scroll_bottom = (uint16_t)(new_rows - 1);
    }
    if (g->scroll_top > g->scroll_bottom) {
        g->scroll_top = 0;
        g->scroll_bottom = (uint16_t)(new_rows - 1);
    }
}

static inline uint16_t
GridMin16(uint32_t a, uint32_t b)
{
    return (uint16_t)(a < b ? a : b);
}

static void
GridClampCursors(grid *g, uint16_t new_cols, uint16_t new_rows, uint16_t old_rows)
{
    g->cursor.row = GridMin16(g->cursor.row, new_rows - 1u);
    g->cursor.col = GridMin16(g->cursor.col, new_cols - 1u);
    g->wrap_pending = false;
    g->saved.cursor.row = GridMin16(g->saved.cursor.row, new_rows - 1u);
    g->saved.cursor.col = GridMin16(g->saved.cursor.col, new_cols - 1u);
    g->saved.wrap_pending = false;
    GridClampScrollRegion(g, old_rows, new_rows);
}

static int
GridResizeClip(grid *g, uint16_t old_cols, uint16_t old_rows, uint16_t new_cols, uint16_t new_rows, uint32_t min_cap,
               bool preserve_history)
{
    uint32_t hist = g->used > old_rows ? g->used - old_rows : 0;
    uint32_t shift = 0;
    uint32_t new_hist, keep, new_cap, oldest;
    uint16_t copy_cols = old_cols < new_cols ? old_cols : new_cols;
    cell blank = GridBlankCell(g);
    cell *cells;
    uint32_t *starts;
    uint8_t *wraps;
    bool pending, saved_pending;

    if (preserve_history) {
        uint32_t a = old_rows > new_rows ? (uint32_t)old_rows - new_rows : 0;
        uint32_t b = g->cursor.row > new_rows - 1u ? g->cursor.row - (new_rows - 1u) : 0;

        shift = a < b ? a : b;
    }
    new_hist = hist + shift;
    keep = hist + old_rows < new_hist + new_rows ? hist + old_rows : new_hist + new_rows;
    new_cap = min_cap > new_hist + new_rows ? min_cap : new_hist + new_rows;
    if (GridNewRing(new_cols, new_cap, blank, &cells, &starts, &wraps)) {
        return -1;
    }
    oldest = (g->head + g->cap - hist) % g->cap;
    for (uint32_t n = 0; n < keep; n++) {
        uint32_t src = (oldest + n) % g->cap;

        memcpy(cells + starts[n], g->cells + g->starts[src], copy_cols * sizeof(cell));
        wraps[n] = g->wraps[src];
    }
    if (GridResizeTracking(g, new_cap)) {
        free(cells);
        free(starts);
        free(wraps);
        return -1;
    }
    GridCommitRing(g, new_cols, new_cap, cells, starts, wraps);
    g->head = new_hist;
    g->used = new_hist + new_rows;
    g->base += shift;
    if (g->scroll) {
        g->scroll += shift;
    }
    if (g->scroll > new_hist) {
        g->scroll = new_hist;
    }
    pending = g->wrap_pending;
    saved_pending = g->saved.wrap_pending && g->saved.cursor.row >= shift;
    g->cursor.row = g->cursor.row > shift ? (uint16_t)(g->cursor.row - shift) : 0;
    g->saved.cursor.row = g->saved.cursor.row > shift ? (uint16_t)(g->saved.cursor.row - shift) : 0;
    GridClampCursors(g, new_cols, new_rows, old_rows);
    if (preserve_history && old_cols == new_cols) {
        g->wrap_pending = pending;
        g->saved.wrap_pending = saved_pending;
    }
    return 0;
}

static uint16_t
GridRowContentLen(const cell *row, uint16_t len, cell blank)
{
    uint16_t n = len;

    while (n > 0) {
        cell c = row[n - 1];

        if (c.style != blank.style) {
            break;
        }
        if (c.codepoint == 0 && n >= 2 && row[n - 2].codepoint != 0 && row[n - 2].codepoint != ' ') {
            break;
        }
        if (c.codepoint != 0 && c.codepoint != ' ') {
            break;
        }
        n--;
    }
    return n;
}

static int
GridCellBufPush(grid_cell_buf *b, const cell *src, size_t n)
{
    if (GridGrow((void **)&b->ptr, &b->cap, b->len + n, sizeof *b->ptr)) {
        return -1;
    }
    memcpy(b->ptr + b->len, src, n * sizeof *src);
    b->len += n;
    return 0;
}

static int
GridCellBufFill(grid_cell_buf *b, cell c, size_t n)
{
    if (GridGrow((void **)&b->ptr, &b->cap, b->len + n, sizeof *b->ptr)) {
        return -1;
    }
    GridFillCells(b->ptr + b->len, n, c);
    b->len += n;
    return 0;
}

static int
GridByteBufPush(grid_byte_buf *b, uint8_t v)
{
    if (GridGrow((void **)&b->ptr, &b->cap, b->len + 1, 1)) {
        return -1;
    }
    b->ptr[b->len++] = v;
    return 0;
}

static void
GridMapPositions(grid_reflow_position *ps, size_t np, size_t index, size_t old_width, uint32_t row, uint16_t col,
                 uint16_t width)
{
    for (size_t i = 0; i < np; i++) {
        grid_reflow_position *p = &ps[i];
        size_t d;

        if (p->offset < 0 || (size_t)p->offset < index || (size_t)p->offset >= index + old_width) {
            continue;
        }
        d = (size_t)p->offset - index;
        p->row = row;
        p->col = (uint16_t)(col + (d < width - 1u ? d : width - 1u));
        p->wrap_pending = false;
        p->mapped = true;
        p->offset = GRID_NO_OFFSET;
    }
}

static void
GridMapAnchors(grid_anchor *as, size_t na, size_t index, size_t old_width, uint32_t row, uint16_t col,
               uint16_t width)
{
    for (size_t i = 0; i < na; i++) {
        grid_anchor *a = &as[i];
        size_t d;

        if (a->offset < 0 || (size_t)a->offset < index || (size_t)a->offset >= index + old_width) {
            continue;
        }
        d = (size_t)a->offset - index;
        a->mapped_row = row;
        a->mapped_col = (uint16_t)(col + (d < width - 1u ? d : width - 1u));
        a->mapped = true;
        a->offset = GRID_NO_OFFSET;
    }
}

static int
GridWrapLogical(grid_cell_buf *out_cells, grid_byte_buf *out_wraps, const cell *logical, size_t len,
                uint16_t new_cols, cell blank, grid_anchor *anchors, size_t na, grid_reflow_position *ps, size_t np)
{
    uint16_t col = 0;
    size_t i = 0;

    if (!len) {
        if (GridCellBufFill(out_cells, blank, new_cols)) {
            return -1;
        }
        GridMapPositions(ps, np, 0, 1, (uint32_t)out_wraps->len, 0, 1);
        return GridByteBufPush(out_wraps, 0);
    }
    while (i < len) {
        cell c = logical[i];
        bool wide;
        uint16_t width;

        if (c.codepoint == 0) {
            GridMapAnchors(anchors, na, i, 1, (uint32_t)out_wraps->len, GridMin16(col, new_cols - 1u), 1);
            i++;
            continue;
        }
        wide = i + 1 < len && logical[i + 1].codepoint == 0;
        width = wide && new_cols >= 2 ? 2 : 1;
        if (col + width > new_cols) {
            if (GridCellBufFill(out_cells, blank, (size_t)(new_cols - col)) || GridByteBufPush(out_wraps, 1)) {
                return -1;
            }
            col = 0;
        }
        GridMapAnchors(anchors, na, i, wide ? 2 : 1, (uint32_t)out_wraps->len, col, width);
        GridMapPositions(ps, np, i, wide ? 2 : 1, (uint32_t)out_wraps->len, col, width);
        if (GridCellBufPush(out_cells, &c, 1)) {
            return -1;
        }
        col++;
        if (width == 2) {
            if (GridCellBufPush(out_cells, &logical[i + 1], 1)) {
                return -1;
            }
            col++;
            i++;
        }
        i++;
    }
    for (size_t k = 0; k < np; k++) {
        grid_reflow_position *p = &ps[k];

        if (p->offset < 0 || (size_t)p->offset != len) {
            continue;
        }
        p->row = (uint32_t)out_wraps->len;
        p->col = col;
        if (col == new_cols) {
            p->col--;
            p->wrap_pending = true;
        } else {
            p->wrap_pending = false;
        }
        p->mapped = true;
        p->offset = GRID_NO_OFFSET;
    }
    if (GridCellBufFill(out_cells, blank, (size_t)(new_cols - col))) {
        return -1;
    }
    return GridByteBufPush(out_wraps, 0);
}

static uint32_t
GridCursorOffsetInLogical(const grid *g, uint32_t oldest, uint16_t old_cols, uint32_t log_start, uint32_t cur_abs,
                          uint16_t cur_col, cell blank)
{
    uint32_t off = 0;
    uint32_t src;
    uint32_t take;

    for (uint32_t r = log_start; r < cur_abs; r++) {
        src = (oldest + r) % g->cap;
        off += g->wraps[src] ? old_cols : GridRowContentLen(g->cells + g->starts[src], old_cols, blank);
    }
    src = (oldest + cur_abs) % g->cap;
    take = g->wraps[src] ? old_cols : GridRowContentLen(g->cells + g->starts[src], old_cols, blank);
    return off + (cur_col < take ? cur_col : take);
}

static inline int64_t
GridClampI64(int64_t v, int64_t lo, int64_t hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

static int
GridResizeReflow(grid *g, uint16_t old_cols, uint16_t old_rows, uint16_t new_cols, uint16_t new_rows, uint32_t min_cap,
                 grid_anchor *anchors, size_t na)
{
    uint32_t hist = g->used > old_rows ? g->used - old_rows : 0;
    uint32_t old_total = hist + old_rows;
    int64_t oldest_line = (int64_t)g->base - hist;
    uint32_t oldest = (g->head + g->cap - hist) % g->cap;
    cell blank = GridBlankCell(g);
    grid_reflow_position ps[2] = {
        { g->cursor, g->wrap_pending, GRID_NO_OFFSET, 0, 0, false },
        { g->saved.cursor, g->saved.wrap_pending, GRID_NO_OFFSET, 0, 0, false },
    };
    grid_cell_buf out_cells = { 0 };
    grid_byte_buf out_wraps = { 0 };
    grid_cell_buf logical = { 0 };
    uint32_t top_out = 0;
    uint32_t out_rows, cur_line, view_top, new_cap, drop, keep, view;
    grid_reflow_position active;
    cell *cells = NULL;
    uint32_t *starts = NULL;
    uint8_t *wraps = NULL;
    int rc = -1;

    for (size_t k = 0; k < na; k++) {
        int64_t relative = anchors[k].row - oldest_line;

        anchors[k].outside_rows = relative - GridClampI64(relative, 0, (int64_t)old_total - 1);
        anchors[k].mapped = false;
    }
    for (uint32_t i = 0; i < old_total; i++) {
        uint32_t log_start = i;
        uint32_t log_end;

        logical.len = 0;
        for (;;) {
            uint32_t src = (oldest + i) % g->cap;
            const cell *row = g->cells + g->starts[src];
            bool wrapped = g->wraps[src] && i + 1 < old_total;
            uint16_t take = wrapped ? old_cols : GridRowContentLen(row, old_cols, blank);

            if (GridCellBufPush(&logical, row, take)) {
                goto done;
            }
            if (!wrapped) {
                break;
            }
            i++;
        }
        log_end = i;
        for (size_t k = 0; k < na; k++) {
            grid_anchor *a = &anchors[k];
            int64_t relative = GridClampI64(a->row - oldest_line, 0, (int64_t)old_total - 1);
            size_t col, offset;

            a->offset = GRID_NO_OFFSET;
            if (relative < log_start || relative > log_end) {
                continue;
            }
            col = (size_t)GridClampI64(a->col, 0, old_cols - 1);
            offset = (size_t)(relative - log_start) * old_cols + col;
            a->offset = (int64_t)offset;
            if (logical.len <= offset && GridCellBufFill(&logical, blank, offset + 1 - logical.len)) {
                goto done;
            }
        }
        for (size_t k = 0; k < 2; k++) {
            grid_reflow_position *p = &ps[k];
            uint32_t abs = hist + p->source.row;
            uint32_t offset;

            p->offset = GRID_NO_OFFSET;
            if (abs < log_start || abs > log_end) {
                continue;
            }
            if (k == 1 || na) {
                offset = (abs - log_start) * old_cols + p->source.col;
                if (logical.len <= offset && GridCellBufFill(&logical, blank, offset + 1 - logical.len)) {
                    goto done;
                }
            } else {
                offset = GridCursorOffsetInLogical(g, oldest, old_cols, log_start, abs, p->source.col, blank);
            }
            p->offset = (int64_t)offset + p->wrap_pending;
        }
        if (hist >= log_start && hist <= log_end) {
            top_out = (uint32_t)out_wraps.len + (hist - log_start) * old_cols / new_cols;
        }
        if (GridWrapLogical(&out_cells, &out_wraps, logical.ptr, logical.len, new_cols, blank, anchors, na, ps, 2)) {
            goto done;
        }
    }

    out_rows = (uint32_t)out_wraps.len;
    active = ps[0];
    cur_line = active.mapped ? active.row : (out_rows ? out_rows - 1 : 0);
    for (size_t k = 0; k < na; k++) {
        if (anchors[k].mapped && anchors[k].outside_rows <= 0 && anchors[k].mapped_row > cur_line) {
            cur_line = anchors[k].mapped_row;
        }
    }
    while (out_rows > new_rows && out_rows > cur_line + 1) {
        uint32_t last = out_rows - 1;

        if (GridRowContentLen(out_cells.ptr + (size_t)last * new_cols, new_cols, blank)) {
            break;
        }
        out_rows = last;
    }
    out_cells.len = (size_t)out_rows * new_cols;
    out_wraps.len = out_rows;
    while (out_rows < new_rows) {
        if (GridCellBufFill(&out_cells, blank, new_cols) || GridByteBufPush(&out_wraps, 0)) {
            goto done;
        }
        out_rows++;
    }
    view_top = out_rows > new_rows ? out_rows - new_rows : 0;
    if (g->keep_top_on_grow && new_rows > old_rows && top_out > view_top) {
        view_top = top_out;
        while (out_rows < view_top + new_rows) {
            if (GridCellBufFill(&out_cells, blank, new_cols) || GridByteBufPush(&out_wraps, 0)) {
                goto done;
            }
            out_rows++;
        }
    }
    if (active.mapped && active.row < view_top) {
        view_top = active.row;
    }
    if (active.mapped && active.row >= view_top + new_rows) {
        view_top = active.row + 1 - new_rows;
    }

    new_cap = min_cap > out_rows ? min_cap : out_rows;
    if (GridNewRing(new_cols, new_cap, blank, &cells, &starts, &wraps)) {
        goto done;
    }
    drop = out_rows > new_cap ? out_rows - new_cap : 0;
    keep = out_rows - drop;
    for (uint32_t n = 0; n < keep; n++) {
        uint32_t src_row = drop + n;

        memcpy(cells + starts[n], out_cells.ptr + (size_t)src_row * new_cols, new_cols * sizeof(cell));
        wraps[n] = out_wraps.ptr[src_row];
    }
    if (GridResizeTracking(g, new_cap)) {
        free(cells);
        free(starts);
        free(wraps);
        goto done;
    }
    GridCommitRing(g, new_cols, new_cap, cells, starts, wraps);
    {
        uint32_t a = view_top > drop ? view_top - drop : 0;
        uint32_t b = keep > new_rows ? keep - new_rows : 0;

        view = a < b ? a : b;
    }
    g->head = view;
    g->used = view + new_rows;
    g->scroll = 0;
    for (int k = 0; k < 2; k++) {
        cursor *cur = k == 0 ? &g->cursor : &g->saved.cursor;
        bool pending = ps[k].mapped && ps[k].wrap_pending;

        if (ps[k].mapped) {
            uint32_t r = ps[k].row > drop ? ps[k].row - drop : 0;

            r = r > view ? r - view : 0;
            cur->row = GridMin16(r, new_rows - 1u);
            cur->col = GridMin16(ps[k].col, new_cols - 1u);
        } else {
            cur->row = GridMin16(cur->row, new_rows - 1u);
            cur->col = GridMin16(cur->col, new_cols - 1u);
        }
        if (k == 0) {
            g->wrap_pending = pending;
        } else {
            g->saved.wrap_pending = pending;
        }
    }
    GridClampScrollRegion(g, old_rows, new_rows);
    for (size_t k = 0; k < na; k++) {
        if (anchors[k].mapped) {
            anchors[k].row =
                (int64_t)g->base + anchors[k].mapped_row - (int64_t)view - (int64_t)drop + anchors[k].outside_rows;
            anchors[k].col = anchors[k].mapped_col;
        }
    }
    rc = 0;
done:
    free(out_cells.ptr);
    free(out_wraps.ptr);
    free(logical.ptr);
    return rc;
}

static int
GridResize(grid *g, uint16_t cols, uint16_t rows, uint32_t min_cap, bool primary, grid_anchor *anchors,
           size_t anchors_len)
{
    uint16_t old_cols = g->width;
    uint16_t old_rows = g->height;
    int rc;

    if (primary && cols != old_cols) {
        rc = GridResizeReflow(g, old_cols, old_rows, cols, rows, min_cap, anchors, anchors_len);
    } else {
        rc = GridResizeClip(g, old_cols, old_rows, cols, rows, min_cap, primary);
    }
    if (!rc) {
        g->height = rows;
    }
    return rc;
}
