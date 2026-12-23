#pragma once
/*
Images: decoding files, and showing those of the sixel and kitty protocols.
*/
#include "allocators.h"
#include "grid.h"

#define IMAGE_MAX_DIMENSION  4096
#define KITTY_MAX_IMAGES     64
#define KITTY_MAX_PLACEMENTS 64
#define KITTY_MAX_JOBS       4
#define KITTY_PLACEHOLDER    0x10EEEEu

typedef struct {
    uint32_t width;
    uint32_t height;
    uint8_t *rgba;
    arena    memory; /* of rgba */
} bitmap;

typedef struct {
    bool     transparent;
    uint32_t max_w;
    uint32_t max_h;
    color   *palette; /* NULL starts from the default one */
    uint16_t registers;
} sixel_params;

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

typedef struct {
    uint16_t row;
    uint16_t col;
    int64_t  base;
} kitty_cursor;

typedef struct {
    uint32_t   image_id;
    uint32_t   place_id;
    kitty_rect src;  /* w or h of 0 is the rest of the image */
    kitty_span size; /* asked for; 0 follows from the image */
    kitty_span span; /* covered */
    int64_t    row;
    int32_t    col;
    uint8_t    screen;
} kitty_placement;

typedef struct {
    uint8_t         action;
    uint8_t         transmission;
    uint8_t         compression;
    uint8_t         delete_what;
    bool            more;
    bool            cursor_move;
    bool            is_virtual;
    uint32_t        quiet;
    uint32_t        format;
    uint32_t        data_size;
    uint32_t        width;
    uint32_t        height;
    kitty_placement place;
    str             payload;
} kitty_command;

/* An image that is not decoded yet. */
typedef struct {
    arena         memory; /* holds cmd.payload; empty if nothing is pending */
    kitty_command cmd;
    bool          is_sixel;
    sixel_params  sixel;
} kitty_pending;

typedef struct {
    uint32_t      id;
    uint32_t      width;
    uint32_t      height;
    uint8_t      *rgba;
    arena         pixels; /* of rgba */
    kitty_pending pending;
    bool          placed;
    bool          assigned;
    size_t        cache_cost;
    uint64_t      serial;
} kitty_image;

/* A decode in the background. */
typedef struct {
    platform_thread thread;
    bool             done;
    bool             ok;
    uint32_t         id;
    uint64_t         serial;
    kitty_pending    pend;
    bitmap           result;
} kitty_job;

/* Zero is an empty one, but for the size of the cells. */
typedef struct {
    size_t            images_len;
    size_t            placements_len;
    size_t            virtuals_len;
    arena             chunks; /* received of an image so far */
    size_t            chunks_len;
    arena             scratch;
    bool              assembling;
    bool              discarding;
    bool              dirty;
    bool              async_decode;
    uint32_t          next_id;
    uint64_t          next_serial;
    size_t            max_transfer;    /* 0 is as much as there can be */
    size_t            max_cache_bytes; /* as above */
    int64_t           min_end[2];      /* no placement on the screen ends before */
    uint32_t          cell_w;
    uint32_t          cell_h;
    size_t            reply_len;
    char              reply[128];
    kitty_command     pending;
    kitty_job         jobs[KITTY_MAX_JOBS];
    kitty_placement   placements[KITTY_MAX_PLACEMENTS];
    kitty_placement   virtuals[KITTY_MAX_PLACEMENTS]; /* shown by placeholder cells */
    kitty_image       images[KITTY_MAX_IMAGES];
} kitty_store;

/* Hands over the memory that a command was read from, to save a copy. */
typedef struct {
    void  *ctx;
    size_t off;
    arena (*take)(void *ctx); /* empty if it cannot */
} kitty_donor;

typedef struct {
    bool         moved;
    bool         changed;
    kitty_cursor cursor;
    str          reply;
} kitty_fed;

/* Leaves pixels in out->memory and all else in scratch, for the caller to release. */
static bool GraphicsImageDecode(str data, arena *scratch, bitmap *out);

/* Offset of the sixel data in dcs, or 0 if it is no sixel image. */
static size_t GraphicsSixelHeader(str dcs, bool *transparent);
static void GraphicsSixelDefaultPalette(color palette[256]);
static bool GraphicsKittySixelImage(str body, sixel_params params, kitty_image *out);

static bool GraphicsKittyDiacriticValue(uint32_t cp, uint32_t *value);
static kitty_rect GraphicsKittyPlacementCrop(const kitty_placement *p, const kitty_image *img);
static void GraphicsKittyPlacementPixelSize(const kitty_placement *p, const kitty_image *img, uint32_t cell_w, uint32_t cell_h, uint64_t *width, uint64_t *height);
static kitty_span GraphicsKittyPlacementSpan(const kitty_placement *p, const kitty_image *img, uint32_t cell_w, uint32_t cell_h);
static int64_t GraphicsKittyPlacementEnd(const kitty_placement *p);

static void GraphicsKittyStoreRelease(kitty_store *s);
static void GraphicsKittyStoreClear(kitty_store *s);
static void GraphicsKittyStoreSetCellSize(kitty_store *s, uint32_t cell_w, uint32_t cell_h);
static kitty_fed GraphicsKittyStoreFeed(kitty_store *s, str bytes, kitty_cursor cursor, uint16_t cols, uint16_t rows, uint8_t which, const kitty_donor *donor);
static bool GraphicsKittyStorePlaceImage(kitty_store *s, kitty_image img, kitty_cursor cursor, uint8_t which);
static const kitty_image *GraphicsKittyStoreFind(const kitty_store *s, uint32_t id);
static const kitty_placement *GraphicsKittyStoreVirtual(const kitty_store *s, uint32_t id);

static void GraphicsKittyStoreExpire(kitty_store *s, uint8_t which, int64_t oldest);
static void GraphicsKittyStoreScrollRegion(kitty_store *s, uint8_t which, int64_t base, uint16_t top, uint16_t bottom, uint16_t n);
static void GraphicsKittyStoreDropScreen(kitty_store *s, uint8_t which);
static void GraphicsKittyStoreDropVisible(kitty_store *s, uint8_t which, int64_t base, uint16_t rows);
static size_t GraphicsKittyStoreAnchors(const kitty_store *s, uint8_t which, grid_anchor out[KITTY_MAX_PLACEMENTS]);
static void GraphicsKittyStoreMoveTo(kitty_store *s, uint8_t which, const grid_anchor *moved, size_t len);

static void GraphicsKittyStoreDecodeVisible(kitty_store *s, uint8_t which, int64_t base, uint16_t rows);
static bool GraphicsKittyStoreCollectDecoded(kitty_store *s);
