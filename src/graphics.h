#pragma once

#include "grid.h"

#define IMAGE_MAX_DIMENSION  4096
#define SIXEL_MAX_DIM        2048u
#define KITTY_MAX_BYTES      ((size_t)320 * 1024 * 1024)
#define KITTY_MAX_PLACEMENTS 64
#define KITTY_PLACEHOLDER    0x10EEEEu

typedef struct {
    uint32_t width;
    uint32_t height;
    uint8_t *rgba;
} bitmap;

typedef struct {
    bool     transparent;
    uint32_t max_w;
    uint32_t max_h;
    color   *palette;
    uint16_t registers;
} sixel_params;

typedef struct {
    uint16_t registers;
    uint16_t geo_w;
    uint16_t geo_h;
    bool     has_palette;
    color    palette[256];
} sixel_state;

typedef struct {
    bool   transparent;
    size_t body;
} sixel_header;

typedef struct {
    void  *ctx;
    size_t off;
    uint8_t *(*take)(void *ctx, size_t *len);
} kitty_donor;

typedef struct {
    uint8_t  action;
    uint32_t format;
    uint8_t  transmission;
    uint8_t  compression;
    uint32_t data_size;
    uint32_t id;
    uint32_t place_id;
    bool     more;
    uint32_t width;
    uint32_t height;
    uint32_t columns;
    uint32_t rows;
    uint32_t src_x;
    uint32_t src_y;
    uint32_t src_w;
    uint32_t src_h;
    uint8_t  delete_what;
    uint32_t quiet;
    bool     cursor_move;
    bool     is_virtual;
    str      payload;
} kitty_command;

typedef struct {
    uint8_t     *data;
    size_t       data_len;
    uint8_t     *owned;
    size_t       owned_len;
    bool         b64;
    uint32_t     format;
    uint8_t      compression;
    uint32_t     data_size;
    bool         is_sixel;
    sixel_params sixel;
} kitty_pending;

typedef struct {
    uint32_t      id;
    uint32_t      width;
    uint32_t      height;
    uint8_t      *rgba;
    bool          has_pending;
    kitty_pending pending;
    bool          placed;
    bool          assigned;
    size_t        cache_cost;
    uint64_t      serial;
} kitty_image;

typedef struct {
    uint32_t image_id;
    uint32_t place_id;
    int32_t  col;
    int64_t  row;
    uint32_t columns;
    uint32_t rows;
    uint32_t src_x;
    uint32_t src_y;
    uint32_t src_w;
    uint32_t src_h;
    uint8_t  screen;
    uint32_t span_rows;
    uint32_t span_cols;
} kitty_placement;

typedef struct {
    uint32_t image_id;
    uint32_t place_id;
    uint32_t columns;
    uint32_t rows;
} kitty_virtual;

typedef struct {
    uint16_t row;
    uint16_t col;
    int64_t  base;
} kitty_cursor;

typedef struct {
    uint32_t cols;
    uint32_t rows;
} kitty_span;

typedef struct {
    uint32_t x;
    uint32_t y;
    uint32_t w;
    uint32_t h;
} kitty_rect;

typedef struct kitty_job kitty_job;

typedef struct {
    kitty_image     *images;
    size_t           images_len;
    size_t           images_cap;
    kitty_placement *placements;
    size_t           placements_len;
    size_t           placements_cap;
    kitty_virtual   *virtuals;
    size_t           virtuals_len;
    size_t           virtuals_cap;
    uint8_t         *chunks;
    size_t           chunks_len;
    size_t           chunks_cap;
    bool             assembling;
    bool             discarding;
    kitty_command    pending;
    uint32_t         next_id;
    size_t           max_transfer;
    size_t           max_cache_bytes;
    char             reply[128];
    size_t           reply_len;
    bool             dirty;
    uint64_t         next_serial;
    int64_t          min_end[2];
    uint32_t         cell_w;
    uint32_t         cell_h;
    bool             async_decode;
    kitty_job      **jobs;
    size_t           jobs_len;
    size_t           jobs_cap;
} kitty_store;

typedef struct {
    bool         moved;
    kitty_cursor cursor;
    str          reply;
    bool         changed;
} kitty_fed;

static bool GraphicsImageIsEncoded(str data);
static bool GraphicsImageDecode(str data, bitmap *out);
static int GraphicsImageInfo(str data, bool whole, uint32_t *w, uint32_t *h);
static void GraphicsBitmapFree(bitmap *b);
static bool GraphicsSixelHeader(str dcs, sixel_header *out);
static int GraphicsSixelDecode(str body, sixel_params params, bitmap *out);
static bitmap GraphicsSixelMeasure(str body, sixel_params params);
static void GraphicsSixelDefaultPalette(color palette[256]);
static bool GraphicsKittyDiacriticValue(uint32_t cp, uint32_t *value);
static bool GraphicsKittyIsPrefix(str s);
static bool GraphicsKittyParse(str bytes, kitty_command *out);
static int GraphicsKittyDecode(kitty_command cmd, bitmap *out);
static bool GraphicsKittySixelImage(str body, sixel_params params, kitty_image *out);
static void GraphicsKittyPendingFree(kitty_pending *p);
static kitty_rect GraphicsKittyPlacementCrop(const kitty_placement *p, const kitty_image *img);
static void GraphicsKittyPlacementPixelSize(const kitty_placement *p, const kitty_image *img, uint32_t cell_w, uint32_t cell_h, uint64_t *width, uint64_t *height);
static int64_t GraphicsKittyPlacementEnd(const kitty_placement *p);
static bool GraphicsKittyPlacementVisible(const kitty_placement *p, int64_t base, uint16_t rows);
static kitty_span GraphicsKittyVirtualCells(const kitty_virtual *v, const kitty_image *img, uint32_t cell_w, uint32_t cell_h);
static void GraphicsKittyStoreInit(kitty_store *s);
static void GraphicsKittyStoreFree(kitty_store *s);
static void GraphicsKittyStoreClear(kitty_store *s);
static void GraphicsKittyStoreDropScreen(kitty_store *s, uint8_t which);
static bool GraphicsKittyStoreVirtualFor(const kitty_store *s, uint32_t id, uint32_t place_id, kitty_virtual *out);
static void GraphicsKittyStoreExpire(kitty_store *s, uint8_t which, int64_t oldest);
static void GraphicsKittyStoreScrollRegion(kitty_store *s, uint8_t which, int64_t base, uint16_t top, uint16_t bottom, uint16_t n);
static void GraphicsKittyStorePlacementsChanged(kitty_store *s);
static size_t GraphicsKittyStoreAnchors(const kitty_store *s, uint8_t which, grid_anchor out[KITTY_MAX_PLACEMENTS]);
static void GraphicsKittyStoreMoveTo(kitty_store *s, uint8_t which, const grid_anchor *moved, size_t len);
static bool GraphicsKittyStoreHasPlacements(const kitty_store *s);
static void GraphicsKittyStoreSetCellSize(kitty_store *s, uint32_t cell_w, uint32_t cell_h);
static kitty_span GraphicsKittyStoreSpanOf(const kitty_store *s, uint64_t width, uint64_t height);
static const kitty_image *GraphicsKittyStoreFind(const kitty_store *s, uint32_t id);
static kitty_fed GraphicsKittyStoreFeed(kitty_store *s, str bytes, kitty_cursor cursor, uint16_t cols, uint16_t rows, uint8_t which, const kitty_donor *donor);
static void GraphicsKittyStoreDecodeVisible(kitty_store *s, uint8_t which, int64_t base, uint16_t rows);
static bool GraphicsKittyStoreCollectDecoded(kitty_store *s);
static bool GraphicsKittyStoreFinishDecodes(kitty_store *s);
static size_t GraphicsKittyStoreCacheBytes(const kitty_store *s);
static void GraphicsKittyStoreDropVisible(kitty_store *s, uint8_t which, int64_t base, uint16_t rows);
static bool GraphicsKittyStorePlaceImage(kitty_store *s, kitty_image img, kitty_cursor cursor, uint8_t which);
