#include "grid.h"
#include "simd.h"

#include <assert.h>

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
    return (uint32_t)MIN(doubled, max);
}

static uint32_t
GridClustersHash(const uint32_t *cps, size_t len)
{
    uint64_t h = len;

    for (size_t i = 0; i < len; i++) {
        h = NumHash(h, cps[i]);
    }
    return (uint32_t)h;
}

static inline const uint32_t *
GridClustersGet(const clusters *c, uint32_t id, size_t *len)
{
    cluster_span s = c->spans[id];

    assert(id < c->spans_len);
    *len = s.len;
    return c->cps + s.off;
}

static uint32_t
GridClustersFind(const clusters *c, const uint32_t *cps, size_t len, uint32_t hash)
{
    uint32_t probe = 0, id;

    while ((id = HashMapNext(c->map, hash, &probe)) != HASHMAP_NONE) {
        cluster_span s = c->spans[id];

        if (s.len == len && !memcmp(c->cps + s.off, cps, len * sizeof *cps)) {
            break;
        }
    }
    return id;
}

static inline uint32_t
GridStylesHash(style s)
{
    uint64_t lo, hi;

    GridStyleKey(s, &lo, &hi);
    return (uint32_t)NumHash(NumHash(0, lo), hi);
}

static uint32_t
GridStylesFind(const styles *s, style st, uint32_t hash)
{
    uint32_t probe = 0, id;

    while ((id = HashMapNext(s->map, hash, &probe)) != HASHMAP_NONE && !GridStyleEqual(s->list[id], st)) {
    }
    return id;
}

static void
GridStylesForget(styles *s)
{
    for (unsigned i = 0; i < STYLES_CACHE_LEN; i++) {
        s->cache[i] = (styles_entry){ UINT64_MAX, UINT64_MAX, 0 };
    }
    s->last = (styles_entry){ UINT64_MAX, UINT64_MAX, 0 };
}

/* After the list changed. Each style has a place in the map, so they all fit. */
static void
GridStylesRebuildMap(styles *s)
{
    HashMapClear(s->map);
    for (size_t i = 0; i < s->list_len; i++) {
        HashMapPut(s->map, GridStylesHash(s->list[i]), (uint32_t)i);
    }
    GridStylesForget(s);
    s->gen++;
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

static void
GridStylesCompactClusters(styles *s)
{
    clusters *c = &s->clusters;
    size_t n = c->spans_len;
    arena scratch = { 0 };
    uint64_t *live = ArenaPush(&scratch, NumBitWords(n) * sizeof *live);
    uint32_t *remap = ArenaPush(&scratch, n * sizeof *remap);
    uint32_t next = 0;
    uint32_t off = 0;

    for (int r = 0; r < 2; r++) {
        styles_root root = s->roots[r];

        for (size_t i = 0; i < root.cells_len; i++) {
            if (GridCellIsCluster(root.cells[i])) {
                NumBitSet(live, root.cells[i].codepoint - CLUSTER_BASE);
            }
        }
        for (size_t i = 0; i < root.tail_len; i++) {
            cell t = GridBitsCell(root.tail[i]);

            if (GridCellIsCluster(t)) {
                NumBitSet(live, t.codepoint - CLUSTER_BASE);
            }
        }
    }
    HashMapClear(c->map);
    for (size_t i = 0; i < n; i++) {
        cluster_span sp;

        if (!NumBitGet(live, i)) {
            continue;
        }
        sp = c->spans[i];
        remap[i] = next;
        memmove(c->cps + off, c->cps + sp.off, sp.len * sizeof *c->cps);
        c->spans[next] = (cluster_span){ off, sp.len };
        HashMapPut(c->map, GridClustersHash(c->cps + off, sp.len), next);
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
    c->limit = GridGrownLimit(c->limit, next, CLUSTERS_MAX_IDS);
    s->gen++;
    ArenaRelease(&scratch);
}

static uint32_t
GridStylesInternCluster(styles *s, const uint32_t *cps, size_t len)
{
    clusters *c = &s->clusters;
    uint32_t hash, id;

    assert(len && len <= CLUSTERS_MAX_LEN);
    if (len == 1) {
        return cps[0];
    }
    if (c->spans_len >= c->limit) {
        GridStylesCompactClusters(s);
    }
    hash = GridClustersHash(cps, len);
    id = GridClustersFind(c, cps, len, hash);
    if (id != HASHMAP_NONE) {
        return CLUSTER_BASE + id;
    }
    if (c->spans_len >= CLUSTERS_MAX_IDS) {
        return cps[0];
    }
    ArenaGrow(&c->cps_memory, (c->cps_len + len) * sizeof *c->cps);
    ArenaGrow(&c->spans_memory, (c->spans_len + 1) * sizeof *c->spans);
    c->map = HashMapReserve(c->map, &s->map_memory);
    memcpy(c->cps + c->cps_len, cps, len * sizeof *cps);
    c->spans[c->spans_len] = (cluster_span){ (uint32_t)c->cps_len, (uint32_t)len };
    c->cps_len += len;
    HashMapPut(c->map, hash, (uint32_t)c->spans_len);
    return CLUSTER_BASE + (uint32_t)c->spans_len++;
}

static inline __attribute__((always_inline)) style
GridStylesGet(const styles *s, style_id id)
{
    assert(id < s->list_len);
    return s->list[id];
}

static inline __attribute__((always_inline)) style
GridStylesOf(const styles *s, cell c)
{
    return GridStylesGet(s, c.style);
}

static void
GridStylesCompact(styles *s)
{
    size_t n = s->list_len;
    arena scratch = { 0 };
    uint64_t *live = ArenaPush(&scratch, NumBitWords(n) * sizeof *live);
    style_id *remap = ArenaPush(&scratch, n * sizeof *remap);
    style_id next = 0;

    NumBitSet(live, 0);
    for (int r = 0; r < 2; r++) {
        styles_root root = s->roots[r];

        for (size_t i = 0; i < root.cells_len; i++) {
            NumBitSet(live, root.cells[i].style);
        }
        for (size_t i = 0; i < root.tail_len; i++) {
            NumBitSet(live, root.tail[i] >> 32);
        }
    }
    for (size_t i = 0; i < n; i++) {
        if (NumBitGet(live, i)) {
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
    s->limit = GridGrownLimit(s->limit, next, STYLES_MAX_IDS);
    ArenaRelease(&scratch);
}

/* The default style if there are too many. */
static style_id
GridStylesAdd(styles *s, style st, uint32_t hash)
{
    if (s->list_len >= s->limit) {
        GridStylesCompact(s);
    }
    if (s->list_len >= STYLES_MAX_IDS) {
        return 0;
    }
    ArenaGrow(&s->list_memory, (s->list_len + 1) * sizeof *s->list);
    s->map = HashMapReserve(s->map, &s->map_memory);
    s->list[s->list_len] = st;
    HashMapPut(s->map, hash, (uint32_t)s->list_len);
    return (style_id)s->list_len++;
}

static inline __attribute__((always_inline)) unsigned
GridStylesCacheSlot(uint64_t lo, uint64_t hi)
{
    return (unsigned)(NumHash(lo, hi) >> (64 - STYLES_CACHE_BITS));
}

static styles *
GridStylesPlaceInMemory(arena *memory)
{
    styles *s = ArenaPush(memory, sizeof *s);

    s->list_memory = ArenaSplit(memory, STYLES_RESERVE);
    s->map_memory = ArenaSplit(memory, STYLES_RESERVE);
    s->clusters.cps_memory = ArenaSplit(memory, STYLES_RESERVE);
    s->clusters.spans_memory = ArenaSplit(memory, STYLES_RESERVE);
    s->list = (style *)s->list_memory.base;
    s->clusters.cps = (uint32_t *)s->clusters.cps_memory.base;
    s->clusters.spans = (cluster_span *)s->clusters.spans_memory.base;
    s->limit = STYLES_DEFAULT_LIMIT;
    s->clusters.limit = CLUSTERS_DEFAULT_LIMIT;
    GridStylesForget(s);
    GridStylesAdd(s, GridStyleDefault(), GridStylesHash(GridStyleDefault()));
    return s;
}

static __attribute__((noinline)) style_id
GridStylesInternMiss(styles *s, uint64_t lo, uint64_t hi, unsigned slot)
{
    style st = GridStyleFromKey(lo, hi);
    uint32_t hash = GridStylesHash(st);
    style_id id = GridStylesFind(s, st, hash);

    if (id == HASHMAP_NONE) {
        id = GridStylesAdd(s, st, hash);
    }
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

/* Lines to scroll through, and more if used takes them, in the other half of lines.
   None are cleared, so all count as written. The old ones are there until
   GridDropLines. */
static void
GridNewLines(grid *g, uint16_t cols, uint32_t used)
{
    uint32_t cap = MAX(g->scrollback, used);
    arena *lines = &g->lines[g->lines_now = !g->lines_now];

    assert(cols && used && (uint64_t)cols * cap <= UINT32_MAX);
    ArenaGrow(lines, (size_t)cols * cap * sizeof *g->cells);
    g->cells = (cell *)lines->base;
    g->tail = ArenaPush(lines, cap * sizeof *g->tail);
    g->starts = ArenaPush(lines, cap * sizeof *g->starts);
    g->extent = ArenaPush(lines, cap * sizeof *g->extent);
    g->wraps = ArenaPush(lines, cap * sizeof *g->wraps);
    for (uint32_t i = 0; i < cap; i++) {
        g->starts[i] = i * cols;
        g->tail[i] = GridCellBits((cell){ ' ', 0 });
        g->extent[i] = GRID_FULL_EXTENT;
    }
    g->width = cols;
    g->cap = cap;
    g->used = used;
    g->styles->roots[g->slot] = (styles_root){ g->cells, (size_t)cols * cap, g->tail, cap };
}

static void
GridDropLines(grid *g)
{
    ArenaRewind(&g->lines[!g->lines_now], 0);
}

static void
GridPlaceInMemory(grid_params params, grid *g, arena *lines)
{
    g->lines[0] = ArenaSplit(lines, GRID_LINES_RESERVE);
    g->lines[1] = ArenaSplit(lines, GRID_LINES_RESERVE);
    g->styles = params.styles;
    g->slot = params.slot;
    g->scrollback = params.scrollback;
    g->height = params.rows;
    g->scroll_bottom = (uint16_t)(params.rows - 1);
    g->lazy_clear = true;
    g->pen = (pen){ .fg = vga_palette[7], .bg = vga_palette[0], .fg_index = -1 };
    g->saved.pen = g->pen;
    GridNewLines(g, params.cols, params.rows);
    GridFillCells(g->cells, (size_t)params.cols * params.rows, (cell){ ' ', 0 });
}

static inline uint32_t
GridLineIndex(const grid *g, uint32_t row)
{
    uint32_t i = g->head + row;

    assert(row < g->height);
    return i >= g->cap ? i - g->cap : i;
}

static inline __attribute__((always_inline)) void
GridNoteWrite(grid *g, uint16_t row, uint16_t end)
{
    uint32_t j = GridLineIndex(g, row);

    assert(end <= g->width);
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

    assert(col < g->width);
    g->extent[j] = GRID_FULL_EXTENT;
    return &g->cells[g->starts[j] + col];
}

static inline __attribute__((always_inline)) cell *
GridCellPtr(grid *g, uint16_t row, uint16_t col)
{
    assert(col < g->width);
    return &g->cells[g->starts[GridLineIndex(g, row)] + col];
}

static inline __attribute__((always_inline)) cell
GridCellAt(const grid *g, uint16_t row, uint16_t col)
{
    assert(col < g->width);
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
    assert(row < g->height);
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
    assert(col < g->width);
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

    assert(start_col <= end_col && end_col <= g->width);
    if (start_col == 0 && end_col == g->width) {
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
            g->scroll = MIN(g->scroll + 1, g->used - rows);
        }
    }
}

static void
GridInsertCells(grid *g, uint16_t row, uint16_t col, uint16_t count)
{
    cell *at = GridRow(g, row) + col;
    uint16_t room = (uint16_t)(g->width - col), n = MIN(count, room);

    assert(col < g->width);
    memmove(at + n, at, (size_t)(room - n) * sizeof *at);
    GridFillCells(at, n, GridBlankCell(g));
}

static void
GridDeleteCells(grid *g, uint16_t row, uint16_t col, uint16_t count)
{
    cell *at = GridRow(g, row) + col;
    uint16_t room = (uint16_t)(g->width - col), n = MIN(count, room);

    assert(col < g->width);
    memmove(at, at + n, (size_t)(room - n) * sizeof *at);
    GridFillCells(at + room - n, n, GridBlankCell(g));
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
    uint16_t count = MIN(n, height);

    assert(top <= bottom && bottom < g->height);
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
    uint16_t count = MIN(n, height);

    assert(top <= bottom && bottom < g->height);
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
    g->scroll_bottom = (uint16_t)(rows - 1);
}

static void
GridClampScrollRegion(grid *g, uint16_t old_rows, uint16_t new_rows)
{
    bool full = g->scroll_top == 0 && g->scroll_bottom + 1 == old_rows;

    g->scroll_bottom = (uint16_t)(full ? new_rows - 1 : MIN(g->scroll_bottom, new_rows - 1));
    if (g->scroll_top >= new_rows) {
        g->scroll_top = 0;
    }
}

static void
GridClampCursors(grid *g, uint16_t new_cols, uint16_t new_rows)
{
    g->cursor.row = (uint16_t)MIN(g->cursor.row, new_rows - 1u);
    g->cursor.col = (uint16_t)MIN(g->cursor.col, new_cols - 1u);
    g->saved.cursor.row = (uint16_t)MIN(g->saved.cursor.row, new_rows - 1u);
    g->saved.cursor.col = (uint16_t)MIN(g->saved.cursor.col, new_cols - 1u);
}

static void
GridResizeClip(grid *g, uint16_t new_cols, uint16_t new_rows, bool preserve_history)
{
    grid old = *g;
    uint32_t hist = old.used - old.height;
    uint32_t shift = 0;
    uint32_t new_hist, keep, oldest;
    uint16_t copy_cols = MIN(old.width, new_cols);
    cell blank = GridBlankCell(g);
    bool same_cols = preserve_history && old.width == new_cols;

    if (preserve_history && old.height > new_rows && old.cursor.row >= new_rows) {
        shift = old.cursor.row - (new_rows - 1u);
    }
    new_hist = hist + shift;
    keep = MIN(hist + old.height, new_hist + new_rows);
    oldest = (old.head + old.cap - hist) % old.cap;
    GridNewLines(g, new_cols, new_hist + new_rows);
    for (uint32_t n = 0; n < keep; n++) {
        uint32_t src = (oldest + n) % old.cap;
        cell *dst = g->cells + g->starts[n];

        memcpy(dst, old.cells + old.starts[src], copy_cols * sizeof(cell));
        GridFillCells(dst + copy_cols, (size_t)(new_cols - copy_cols), blank);
        g->wraps[n] = old.wraps[src];
    }
    GridFillCells(g->cells + (size_t)keep * new_cols, (size_t)(g->used - keep) * new_cols, blank);
    GridDropLines(g);
    g->head = new_hist;
    g->base += shift;
    g->scroll = g->scroll ? MIN(g->scroll + shift, new_hist) : 0;
    g->wrap_pending = same_cols && old.wrap_pending;
    g->saved.wrap_pending = same_cols && old.saved.wrap_pending && old.saved.cursor.row >= shift;
    g->cursor.row = NumSatSub16(g->cursor.row, (uint16_t)shift);
    g->saved.cursor.row = NumSatSub16(g->saved.cursor.row, (uint16_t)shift);
    GridClampCursors(g, new_cols, new_rows);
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

/* The row after the last one, to write cells to until GridReflowEnd. */
static cell *
GridReflowRow(grid_reflow *o)
{
    ArenaGrow(o->cells, ((size_t)o->rows + 1) * o->cols * sizeof(cell));
    ArenaGrow(&o->wraps, (size_t)o->rows + 1);
    return (cell *)o->cells->base + (size_t)o->rows * o->cols;
}

static void
GridReflowEnd(grid_reflow *o, cell *row, uint16_t len, bool wrapped)
{
    GridFillCells(row + len, (size_t)(o->cols - len), o->blank);
    o->wraps.base[o->rows++] = wrapped;
}

/* Those in old_width cells from index are now in width cells from col. */
static void
GridMapAnchors(grid_anchor *as, size_t na, size_t index, size_t old_width, uint32_t row, uint16_t col, uint16_t width)
{
    for (size_t i = 0; i < na; i++) {
        grid_anchor *a = &as[i];
        size_t d = (size_t)a->offset - index;

        if (a->offset < 0 || (size_t)a->offset < index || d >= old_width) {
            continue;
        }
        a->mapped_row = row;
        a->mapped_col = (uint16_t)(col + MIN(d, width - 1u));
        a->wrap_pending = false;
        a->mapped = true;
        a->offset = GRID_NO_OFFSET;
    }
}

/* How many cells there are, of n, before one that is wide or the rest of one. The
   first of those not among the n is looked at too if there is more. */
static size_t
GridNarrowCells(const cell *cells, size_t n, bool more)
{
    size_t k = 0;

    while (k < n && cells[k].codepoint) {
        k++;
    }
    return k && (k < n || more) && !cells[k].codepoint ? k - 1 : k;
}

/* The first cell from i on that something is anchored to, or len. */
static size_t
GridNextAnchor(const grid_anchor *as, size_t na, size_t i, size_t len)
{
    size_t next = len;

    for (size_t k = 0; k < na; k++) {
        if (as[k].offset >= 0 && (size_t)as[k].offset >= i) {
            next = MIN(next, (size_t)as[k].offset);
        }
    }
    return next;
}

static void
GridWrapLogical(grid_reflow *o, const cell *logical, size_t len, grid_anchor *as, size_t na)
{
    cell *row = GridReflowRow(o);
    uint16_t col = 0;
    size_t anchor = GridNextAnchor(as, na, 0, len);

    for (size_t i = 0; i < len; i++) {
        size_t room, n;
        bool wide;
        uint16_t width;

        if (i > anchor) {
            anchor = GridNextAnchor(as, na, i, len);
        }
        room = MIN(anchor - i, (size_t)(o->cols - col));
        n = GridNarrowCells(logical + i, room, i + room < len);
        if (n) {
            memcpy(row + col, logical + i, n * sizeof *row);
            col += (uint16_t)n;
            i += n - 1;
            continue;
        }
        wide = i + 1 < len && logical[i + 1].codepoint == 0;
        width = wide && o->cols >= 2 ? 2 : 1;

        if (logical[i].codepoint == 0) {
            GridMapAnchors(as, na, i, 1, o->rows, (uint16_t)MIN(col, o->cols - 1u), 1);
            continue;
        }
        if (col + width > o->cols) {
            GridReflowEnd(o, row, col, true);
            row = GridReflowRow(o);
            col = 0;
        }
        GridMapAnchors(as, na, i, wide ? 2 : 1, o->rows, col, width);
        row[col++] = logical[i];
        if (width == 2) {
            row[col++] = logical[++i];
        }
    }
    for (size_t k = 0; k < na; k++) {
        grid_anchor *a = &as[k];

        if (a->offset >= 0 && (size_t)a->offset == len) {
            a->mapped_row = o->rows;
            a->mapped_col = (uint16_t)MIN(col, o->cols - 1u);
            a->wrap_pending = col == o->cols;
            a->mapped = true;
            a->offset = GRID_NO_OFFSET;
        }
    }
    GridReflowEnd(o, row, col, false);
}

/* How far into its logical line the cursor is, or the end of the text there if
   it is past that. */
static size_t
GridCursorOffset(const grid *g, uint32_t oldest, uint32_t log_start, uint32_t cur_abs, uint16_t cur_col, cell blank)
{
    size_t off = 0;

    for (uint32_t r = log_start;; r++) {
        uint32_t src = (oldest + r) % g->cap;
        uint16_t take = g->wraps[src] ? g->width : GridRowContentLen(g->cells + g->starts[src], g->width, blank);

        if (r == cur_abs) {
            return off + MIN(cur_col, take);
        }
        off += take;
    }
}

static void
GridResizeReflow(grid *g, uint16_t new_cols, uint16_t new_rows, grid_anchor *anchors, size_t na)
{
    grid old = *g;
    uint32_t hist = old.used - old.height;
    uint32_t old_total = old.used;
    int64_t oldest_line = (int64_t)old.base - hist;
    uint32_t oldest = (old.head + old.cap - hist) % old.cap;
    arena scratch = { .size = 2 * GRID_LINES_RESERVE };
    /* The cursor, the saved one, and then anchors. */
    size_t n = na + 2;
    grid_anchor *all = ArenaPush(&scratch, n * sizeof *all);
    size_t cells = (size_t)old_total * old.width;
    arena logical_memory = ArenaSplit(&scratch, cells * sizeof(cell));
    cell *logical = (cell *)logical_memory.base;
    /* At most a row for each cell or line, and then a screen. */
    grid_reflow out = {
        .cells = &g->lines[!g->lines_now],
        .wraps = ArenaSplit(&scratch, cells + old_total + new_rows),
        .cols = new_cols,
        .blank = GridBlankCell(g),
    };
    uint32_t top_out = 0;
    uint32_t cur_line, view, content;

    all[0] = (grid_anchor){ .row = (int64_t)old.base + old.cursor.row,
                            .col = old.cursor.col,
                            .wrap_pending = old.wrap_pending };
    all[1] = (grid_anchor){ .row = (int64_t)old.base + old.saved.cursor.row,
                            .col = old.saved.cursor.col,
                            .wrap_pending = old.saved.wrap_pending };
    for (size_t k = 0; k < n; k++) {
        int64_t relative;

        if (k >= 2) {
            all[k] = anchors[k - 2];
        }
        relative = all[k].row - oldest_line;
        all[k].outside_rows = relative - CLAMP(relative, 0, (int64_t)old_total - 1);
        all[k].mapped = false;
    }
    for (uint32_t i = 0; i < old_total; i++) {
        uint32_t log_start = i;
        size_t len = 0;
        bool here = false;

        for (;; i++) {
            uint32_t src = (oldest + i) % old.cap;
            const cell *row = old.cells + old.starts[src];
            bool wrapped = old.wraps[src] && i + 1 < old_total;
            uint16_t take = wrapped ? old.width : GridRowContentLen(row, old.width, out.blank);

            ArenaGrow(&logical_memory, (len + take) * sizeof *logical);
            memcpy(logical + len, row, take * sizeof *logical);
            len += take;
            if (!wrapped) {
                break;
            }
        }
        for (size_t k = 0; k < n; k++) {
            grid_anchor *a = &all[k];
            uint32_t at = (uint32_t)(a->row - a->outside_rows - oldest_line);
            size_t offset;

            a->offset = GRID_NO_OFFSET;
            if (at < log_start || at > i) {
                continue;
            }
            if (k == 0 && !na) {
                offset = GridCursorOffset(&old, oldest, log_start, at, old.cursor.col, out.blank);
            } else {
                offset = (size_t)(at - log_start) * old.width + (size_t)CLAMP(a->col, 0, old.width - 1);
                if (len <= offset) {
                    ArenaGrow(&logical_memory, (offset + 1) * sizeof *logical);
                    GridFillCells(logical + len, offset + 1 - len, out.blank);
                    len = offset + 1;
                }
            }
            a->offset = (int64_t)offset + a->wrap_pending;
            here = true;
        }
        if (hist >= log_start && hist <= i) {
            top_out = out.rows + (hist - log_start) * old.width / new_cols;
        }
        GridWrapLogical(&out, logical, len, all, here ? n : 0);
    }

    /* Blank lines at the end go, but not those on screen or before what must stay. */
    cur_line = all[0].mapped ? all[0].mapped_row : out.rows - 1;
    for (size_t k = 2; k < n; k++) {
        if (all[k].mapped && all[k].outside_rows <= 0) {
            cur_line = MAX(cur_line, all[k].mapped_row);
        }
    }
    while (out.rows > new_rows && out.rows > cur_line + 1 &&
           !GridRowContentLen((cell *)out.cells->base + (size_t)(out.rows - 1) * new_cols, new_cols, out.blank)) {
        out.rows--;
    }
    content = MAX(out.rows, new_rows);
    view = content - new_rows;
    if (old.keep_top_on_grow && new_rows > old.height && top_out > view) {
        view = top_out;
        content = view + new_rows;
    }
    while (out.rows < content) {
        GridReflowEnd(&out, GridReflowRow(&out), 0, false);
    }
    if (all[0].mapped) {
        view = CLAMP(view, all[0].mapped_row + 1 > new_rows ? all[0].mapped_row + 1 - new_rows : 0, all[0].mapped_row);
    }
    assert(view + new_rows <= out.rows);
    GridNewLines(g, new_cols, out.rows);
    memcpy(g->wraps, out.wraps.base, out.rows);
    GridDropLines(g);
    g->head = view;
    g->used = view + new_rows;
    g->scroll = 0;
    if (all[0].mapped) {
        g->cursor = (cursor){ (uint16_t)(all[0].mapped_row - view), all[0].mapped_col };
    }
    if (all[1].mapped) {
        uint32_t r = all[1].mapped_row > view ? all[1].mapped_row - view : 0;

        g->saved.cursor = (cursor){ (uint16_t)MIN(r, new_rows - 1u), all[1].mapped_col };
    }
    g->wrap_pending = all[0].mapped && all[0].wrap_pending;
    g->saved.wrap_pending = all[1].mapped && all[1].wrap_pending;
    GridClampCursors(g, new_cols, new_rows);
    for (size_t k = 0; k < na; k++) {
        const grid_anchor *a = &all[k + 2];

        assert(a->mapped);
        anchors[k].row = (int64_t)g->base + a->mapped_row - (int64_t)view + a->outside_rows;
        anchors[k].col = a->mapped_col;
    }
    ArenaRelease(&scratch);
}

/* The primary grid keeps its lines, and wraps them again. */
static void
GridResize(grid *g, uint16_t cols, uint16_t rows, bool primary, grid_anchor *anchors, size_t na)
{
    uint16_t old_rows = g->height;

    assert(cols && rows && g->used >= old_rows);
    if (primary && cols != g->width) {
        GridResizeReflow(g, cols, rows, anchors, na);
    } else {
        GridResizeClip(g, cols, rows, primary);
    }
    GridClampScrollRegion(g, old_rows, rows);
    g->height = rows;
}
