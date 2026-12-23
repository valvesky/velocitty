#pragma once

#include "csi.h"

#define RUN_MAX_PLAIN              511
#define RUN_STREAM                 0x0001u
#define RUN_SCREEN                 0x0004u
#define RUN_SCREEN_SHIFT           2
#define RUN_SCROLLS                0x0008u
#define RUN_MOVES                  0x0010u
#define RUN_RESETS                 0x0040u
#define RUN_PLAIN_SHIFT            7
#define PREPARSE_MAX_HOLD          4096
#define PREPARSE_MAX_RUNS          4096
#define PREPARSE_MAX_CSIS          2048
#define PREPARSE_MAX_CSI_PARAMS    8192
#define PREPARSE_MAX_CSI_SUBS      4096
#define PREPARSE_MIN_UPDATE        64
#define PREPARSE_MIN_OVERWRITE_RUN (2 * PREPARSE_MIN_UPDATE + 1)
#define RING_DEFAULT_MAX_STREAM    ((size_t)320 * 1024 * 1024)
#define RING_DEFAULT_CAPACITY      (1024 * 1024)
#define RING_STREAM_KEEP           ((size_t)1024 * 1024)
#define RING_PAUSE_MS              1 /* Output that stops for this long has paused. */
#define RING_SETTLE_NS             4000000u
#define RING_QUESTION              ((size_t)256) /* A read this short may be one: it is answered before the next. */
#define RING_UNPACED_HZ            1000000000u
#define RING_GRAIN                 ((size_t)64 << 10) /* memory is mapped in these */

typedef enum {
    RUN_TEXT,
    RUN_C0,
    RUN_ESC,
    RUN_CSI,
    RUN_OSC,
    RUN_STR,
} run_kind;

typedef enum {
    ROLE_OTHER,
    ROLE_LF,
    ROLE_MOTION,
    ROLE_BARRIER,
    ROLE_BARRIER_ALT,
    ROLE_BARRIER_ALL,
} run_role;

typedef struct {
    uint8_t  kind;
    uint8_t  role;
    uint16_t flags;
    uint32_t off;
    uint32_t len;
} run;

typedef struct {
    uint16_t rows;
    bool     alt;
    bool     full_region[2];
    bool     origin;
    bool     reverse_wrap;
} run_view;

typedef struct {
    run run;
    str bytes;
} preparse_initial;

typedef struct {
    uint32_t held;
    bool     retry;
    bool     has_stream;
    run      stream;
} preparse_result;

typedef struct {
    uint32_t private_bytes;
    uint32_t params;
    uint32_t subs;
    uint8_t  final;
    uint8_t  n;
    uint8_t  n_subs;
} csi_head;

typedef struct {
    str      bytes;
    size_t  *cut;
    uint16_t col;
    uint16_t cols;
} preparse_overwrite;

typedef struct {
    size_t    runs_len;
    size_t    csis_len;
    size_t    csi_params_len;
    size_t    csi_subs_len;
    bool      prune;
    uint16_t  rows;
    bool      visibility_ready;
    uint8_t   screens;
    uint8_t   barriers;
    uint32_t  scroll_lfs[2];
    uint32_t  cut[2];
    bool      blind;
    size_t    overwrite_proofs;
    run       runs[PREPARSE_MAX_RUNS];
    csi_head  csis[PREPARSE_MAX_CSIS];
    csi_param csi_params[PREPARSE_MAX_CSI_PARAMS];
    uint32_t  csi_subs[PREPARSE_MAX_CSI_SUBS];
} preparser;

typedef struct {
    preparser *parser;
    uint16_t   rows;
    uint8_t    screen;
    bool       full[2];
    bool       home;
    bool       origin_off;
    bool       rwrap;
    bool       track_visibility;
} preparse_scan;

typedef struct {
    uint32_t len;
    run_kind kind;
    bool     complete;
    bool     string;
} preparse_extent;

typedef struct ring ring;

typedef struct ring_batch ring_batch;

typedef struct {
    void *ctx;
    size_t (*feed)(void *ctx, ring_batch *batch);
    run_view (*view)(void *ctx);
} ring_sink;

struct ring_batch {
    ring      *ring;
    const run *runs;
    size_t     runs_len;
    bool       obsolete_prefix;
};

typedef struct {
    run_kind kind;
    size_t   base;
    bool     esc;
    bool     discard;
    bool     closed;
} ring_stream_state;

typedef struct {
    uint32_t         consumed;
    bool             has_initial;
    preparse_initial initial;
} ring_stream_result;

typedef struct {
    size_t capacity; /* a power of two */
} ring_params;

struct ring {
    uint8_t          *storage;
    size_t            capacity;
    uint64_t          head;
    uint64_t          tail;
    uint64_t          hold_at_head;
    bool              fed;
    bool              exact;
    bool              retain_live;
    uint64_t          pause_tail;
    arena             stream;
    size_t            stream_len;
    size_t            max_stream;
    bool              open;
    ring_stream_state open_state;
    preparser         preparser;
};

typedef enum {
    DRAIN_PRESSURE,
    DRAIN_FRAME,
} ring_drain;

typedef struct {
    void *ctx;
    int (*read)(void *ctx, char *dest, size_t cap);
    void (*wait)(void *ctx, bool window_events, int timeout_ms);
} ring_source;

/* A read lasts for 1/hz seconds. An interactive one ends sooner, with something
   to draw: once due, when output pauses or has come for RING_SETTLE_NS. */
typedef struct {
    uint32_t hz;
    void    *pump_ctx;
    bool (*pump)(void *ctx);   /* True if there is something to draw. */
    bool (*answer)(void *ctx); /* What has come was fed to the sink: send its replies. False in the middle of a frame. */
    bool     pump_floods;
    bool     interactive;
    bool     wanted; /* There is something to draw already. */
    uint64_t due;    /* When the next frame may be drawn, by PlatformTime. */
} ring_read_options;

/* Memory for a ring has its last bytes twice, so that reads need not wrap:

       ring *r = RingPlaceInMemory(params, PlatformMirrorMap(RingMemory(params), params.capacity));
*/
static size_t RingMemory(ring_params params);
static ring *RingPlaceInMemory(ring_params params, void *memory);
static void RingRelease(ring *r);
static bool RingPending(const ring *r);
static int RingReadSource(ring *r, ring_source source, ring_read_options options, const ring_sink *sink);
static uint8_t *RingReadDest(ring *r, size_t *cap);
static void RingCommitRead(ring *r, size_t n);
static arena RingTakeStream(ring *r, size_t off, size_t len);
static void RingDrain(ring *r, ring_sink sink, ring_drain kind);
static bool RingUnderPressure(const ring *r);
static size_t RingFreeSpace(const ring *r);
static void RingAppend(ring *r, str src);
static void RingFeedAll(ring *r, ring_sink sink, str bytes);
static preparse_result RingPreparserPrepare(preparser *p, str slice, uint32_t start, run_view view, bool prune, const preparse_initial *initial);
static bool RingPreparserIsSpanObsolete(preparser *p, size_t index, const preparse_overwrite *overwrite);
static csi_seq RingPreparserCsiAt(const preparser *p, size_t k);
static bool RingStringEnd(str slice, size_t from, size_t *end);
static str RingBatchBytes(const ring_batch *b, run r);
static bool RingBatchStep(ring_batch *b, size_t index, bool *ghost);
static bool RingBatchRetainsLive(const ring_batch *b);
static arena RingBatchTakeStream(const ring_batch *b, run r);
static bool RingBatchOverwritten(const ring_batch *b, size_t index, preparse_overwrite query);
static csi_seq RingBatchCsi(const ring_batch *b, size_t k);
static uint8_t RunScreen(run r);
static uint16_t RunPlain(run r);
