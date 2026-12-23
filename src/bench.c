/* velocitty-bench: the terminal without its window, fed generated output.
   Actions work as in ghostty-bench. It is built from the same source and
   flags as the release.

   A laptop's clock speed can halve within one run, so times alone cannot show
   a small gain. Results are compared in processor cycles: the time the thread
   itself ran, times the clock speed that a loop of known length shows just
   before and after. Memory does not slow down with the processor, so work
   that waits for it (render/scroll, frame) still varies some. */
#define main MainVelocitty
#include "main.c"
#undef main

#if defined(_WIN32)
#include <direct.h>
#include <fcntl.h>
#include <io.h>
#else
#include <poll.h>
#include <sys/stat.h>
#include <sys/wait.h>
#endif

#define BENCH_DIR        "bench"
#define BENCH_MAX_RUNS   200
#define BENCH_MAX_ROWS   96
#define BENCH_NAME       40
#define BENCH_PIECE      (64u << 10) /* The most one read returns. */
#define BENCH_BURST      (16u << 10) /* The output behind one frame. */
#define BENCH_FRAMES     32
#define BENCH_MIN_NS     10000000u /* Shorter runs are repeated. */
#define BENCH_CHAIN      50000u    /* Cycles in the loop that shows the clock speed. */
#define BENCH_SIZE_PX    16
#define BENCH_DRAWS      32
#define BENCH_LOOKUPS    200000
#define BENCH_SPIN_NS    300000000u
#define BENCH_LAUNCH_NS  10000000000u
#define BENCH_MIN_CHANGE 0.02
#define BENCH_BOLD       "\x1b[1m"
#define BENCH_DIM        "\x1b[2m"
#define BENCH_RED        "\x1b[31m"
#define BENCH_GREEN      "\x1b[32m"
#define BENCH_PLAIN      "\x1b[0m"
#define BENCH_STAGES     (STARTUP_PROMPT + 1)

typedef struct {
    str_buf  out;
    uint64_t rng;
    uint32_t n;
} bench_gen;

typedef struct {
    const char *name;
    const char *about;
    void (*unit)(bench_gen *g);
} bench_workload;

typedef struct {
    const char *name;
    void (*run)(void);
} bench_section;

/* The time of a piece of work. */
typedef struct {
    uint64_t wall;
    uint64_t ticks;
    uint64_t ran; /* Ticks since the clock speed was taken. */
    double   speed;
    double   ns;
    double   cycles;
} bench_span;

/* One line of results: the time of each run. */
typedef struct {
    char   name[BENCH_NAME];
    double ns[BENCH_MAX_RUNS];
    double cycles[BENCH_MAX_RUNS]; /* 0 if only the time is known. */
    int    n;
    double bytes; /* Per run, or 0. */
} bench_row;

typedef struct {
    double median;
    double best;
    double p95;
    double spread; /* Half the runs are within this share of the median. */
} bench_stats;

typedef struct {
    char   name[BENCH_NAME];
    double median;
    double spread;
} bench_base;

typedef struct {
    int         runs;
    size_t      bytes;
    uint16_t    cols;
    uint16_t    rows;
    const char *only;
    const char *save;
    const char *compare;
    const char *app;
    const char *against;
    const char *data;
    const char *out;
    bool        drop;
    /* For whole terminals. */
    const char *sections;
    const char *report;   /* Where +versus reads what +terminal found. */
    uint64_t    launched; /* When, by PlatformTime. */
    uint32_t    rest;     /* Seconds before each launch. */
    bool        memory;
    bool        tty;      /* The output goes to your own terminal. */
} bench_options;

typedef struct {
    const char *ptr;
    size_t      len;
    size_t      pos;
    bench_span *span; /* Paused for the copy, which stands in for the system's read. */
} bench_source;

/* A terminal and what it draws to. */
typedef struct {
    ring       *ring;
    arena      memory;
    vt_state   *vt;
    frame      frame;
    presenter  presenter;
    uint32_t  *pixels;
} bench_term;

typedef enum {
    BENCH_DRAW_FULL,
    BENCH_DRAW_NOTHING,
    BENCH_DRAW_CELL,
    BENCH_DRAW_LINE,
    BENCH_DRAW_CURSOR,
    BENCH_DRAW_SELECTION,
    BENCH_DRAW_SCROLL,
    BENCH_DRAW_RESIZE,
    BENCH_DRAW_CASES,
} bench_draw;

typedef struct {
#if defined(_WIN32)
    HANDLE process;
    HANDLE out;
#else
    pid_t process;
    int   out;
#endif
} bench_child;

static void BenchDie(const char *fmt, ...) __attribute__((format(printf, 1, 2), noreturn));
static void *BenchAlloc(size_t size);

static uint64_t BenchTicks(void);
static double BenchSpeed(void);
static void BenchBegin(bench_span *s);
static void BenchPause(bench_span *s);
static void BenchResume(bench_span *s);
static void BenchEnd(bench_span *s);

static uint64_t BenchNext(bench_gen *g);
static uint32_t BenchBelow(bench_gen *g, uint32_t n);
static void BenchPut(bench_gen *g, str s);
static void BenchPutWord(bench_gen *g, uint32_t len);
static void BenchPutBase64(bench_gen *g, const uint8_t *src, size_t len);
static void BenchPutImage(bench_gen *g, const char *control, const uint8_t *data, size_t len);
static uint8_t *BenchPng(bench_gen *g, uint32_t side, size_t *len);
static void BenchGenAscii(bench_gen *g);
static void BenchGenProgress(bench_gen *g);
static void BenchGenUnicode(bench_gen *g);
static void BenchGenGrapheme(bench_gen *g);
static void BenchGenCsi(bench_gen *g);
static void BenchGenEscape(bench_gen *g);
static void BenchGenKitty(bench_gen *g);
static void BenchGenSixel(bench_gen *g);
static void BenchGenTui(bench_gen *g);
static str_buf BenchGenerate(const bench_workload *w, size_t bytes);

static bench_stats BenchStatsOf(const double *values, int n);
static bool BenchHasCycles(const bench_row *r);
static bench_stats BenchCost(const bench_row *r);
static bench_row *BenchRow(const char *section, const char *name, double bytes);
static void BenchAdd(bench_row *r, double ns, double cycles);
static void BenchHead(const char *section, const char *titles);
static const char *BenchStyle(const char *sgr);
static void BenchPrint(const bench_row *r, const char *titles, const char *extra);
static void BenchLoad(const char *name);
static void BenchSave(const char *name);

static int BenchSourceRead(void *ctx, char *dest, size_t cap);
static void BenchSourceWait(void *ctx, bool window_events, int timeout_ms);
static void BenchFeed(ring *r, vt_state *vt, bench_source *s);
static void BenchSettle(vt_state *vt);
static void BenchTermInit(bench_term *t, bool draws);
static void BenchTermFree(bench_term *t);
static void BenchTermPresent(bench_term *t);
static type_context *BenchFonts(void);

static void BenchParseWith(const char *section, bool exact);
static void BenchParse(void);
static void BenchFlood(void);
static void BenchFrame(void);
static bench_span BenchDrawCase(bench_term *t, bench_draw what);
static void BenchRender(void);
static void BenchGlyph(void);
static void BenchStartup(void);
static bool BenchLaunch(const char *path, bool self, startup_stage last, uint64_t at[BENCH_STAGES]);

static int BenchTerminalStream(void);
static int BenchTerminal(int argc, char **argv);
static int BenchVersus(int argc, char **argv);
static int BenchWriteWorkload(const char *name);
static int BenchSuite(int argc, char **argv);

static const bench_workload bench_workloads[] = {
    { "ascii", "lines of 10 to 120 printable characters", BenchGenAscii },
    { "progress", "one line redrawn over and over", BenchGenProgress },
    { "unicode", "accents, box drawing, CJK and emoji", BenchGenUnicode },
    { "grapheme", "clusters: combining marks, ZWJ emoji, flags, Indic", BenchGenGrapheme },
    { "csi", "a full-screen program: moves, erases and colors around short words", BenchGenCsi },
    { "escape", "truecolor styles, links, titles, prompts and clipboard writes", BenchGenEscape },
    { "kitty", "64x64 kitty images between text", BenchGenKitty },
    { "sixel", "64x64 sixel images between text", BenchGenSixel },
    { "tui", "whole frames on the alternate screen, each with a new 256x256 PNG", BenchGenTui },
};

static const bench_section bench_sections[] = {
    { "parse", BenchParse },
    { "flood", BenchFlood },
    { "frame", BenchFrame },
    { "render", BenchRender },
    { "glyph", BenchGlyph },
    { "startup", BenchStartup },
};

static const char bench_usage[] =
    "Usage: velocitty-bench [SECTION...] [OPTIONS]\n"
    "       velocitty-bench +terminal [SECTION...] [OPTIONS]\n"
    "       velocitty-bench +versus NAME=COMMAND... [OPTIONS]\n"
    "       velocitty-bench +terminal-stream --data=FILE [OPTIONS]\n"
    "       velocitty-bench +generate WORKLOAD [--mib=N] [--out=FILE]\n"
    "\n"
    "With no action, times the sections and prints a line per case.\n"
    "\n"
    "  --only=A,B       only these cases\n"
    "  --runs=N         runs of each case (default 25)\n"
    "  --mib=N          output per run and workload (default 1)\n"
    "  --grid=COLSxROWS terminal size (default 120x40)\n"
    "  --save=NAME      keep the results in " BENCH_DIR "/NAME.txt\n"
    "  --compare=NAME   show the change from saved results\n"
    "  --app=FILE       time the startup of this velocitty, not of this build\n"
    "  --against=FILE   launch this velocitty in turns with it, and show the change\n"
    "\n"
    "The change is in processor cycles, or in time for startup. For startup, use\n"
    "--against: the times of two separate runs differ more than two builds do.\n"
    "\n"
    "+terminal times the terminal it runs in, whichever that is, as kitten\n"
    "__benchmark__ does. It fills the scrollback, so give it a window of its own.\n"
    "Its sections are parse, render and latency.\n"
    "\n"
    "+versus launches terminals in turns and runs +terminal in each. A COMMAND ends\n"
    "where the program to run in the terminal would follow. One called\n"
    "pty-only is no terminal at all, and shows what the pty takes by itself.\n"
    "  velocitty-bench +versus \"velocitty=velocitty -e\" \"xterm=xterm -e\"\n"
    "  --sections=A,B   only these: startup, parse, render, latency, memory\n"
    "  --runs=N         launches of each terminal (default 5, at most 20)\n"
    "  --mib=N          output per case (default 8)\n"
    "  --grid=COLSxROWS terminal size (default 120x30)\n"
    "  --rest=N         seconds of rest before each launch, for a laptop that gets hot\n"
    "\n"
    "+terminal-stream parses a file (- for stdin) once and prints nothing, as\n"
    "ghostty-bench does. Time it with hyperfine.\n"
    "  --terminal-cols=N, --terminal-rows=N  terminal size (default 120x80)\n"
    "  --drop           skip output that is gone before it can be seen\n"
    "\n"
    "+generate writes a workload to a file or stdout, to feed other terminals.\n";

static bench_options bench_opt = { .runs = 25, .bytes = 1u << 20, .cols = 120, .rows = 40 };
static bench_row bench_rows[BENCH_MAX_ROWS];
static int bench_rows_len;
static bench_base bench_bases[BENCH_MAX_ROWS];
static int bench_bases_len;
static uint32_t bench_cell_w = 8;
static uint32_t bench_cell_h = 16;
static bool bench_styled;     /* Results go to a terminal, not to a file. */
static const char *bench_head; /* The section to name above the next row. */
static const char *bench_self;
static FILE *bench_report;           /* Of +terminal, for +versus. */
static char bench_temp[SPAWN_PATH_MAX]; /* Removed at the end. */

static void
BenchDie(const char *fmt, ...)
{
    va_list ap;

    fflush(stdout);
    /* The window this is in closes, and what it says with it. */
    if (bench_report) {
        fputs("error ", bench_report);
        va_start(ap, fmt);
        vfprintf(bench_report, fmt, ap);
        va_end(ap);
        fputc('\n', bench_report);
        fclose(bench_report);
    }
    if (bench_temp[0]) {
        remove(bench_temp);
    }
    fputs("velocitty-bench: ", stderr);
    va_start(ap, fmt);
    vfprintf(stderr, fmt, ap);
    va_end(ap);
    fputc('\n', stderr);
    exit(1);
}

static void *
BenchAlloc(size_t size)
{
    void *p = calloc(1, size);

    if (!p) {
        BenchDie("out of memory");
    }
    return p;
}

/* How long this thread has run, leaving out when others had its processor. */
static uint64_t
BenchTicks(void)
{
#if defined(_WIN32)
    ULONG64 t;

    QueryThreadCycleTime(GetCurrentThread(), &t);
    return t;
#else
    struct timespec t;

    clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
    return (uint64_t)t.tv_sec * 1000000000u + (uint64_t)t.tv_nsec;
#endif
}

/* Cycles per tick now. Each step of the loop needs the one before, so it
   takes a cycle at any clock speed. */
static double
BenchSpeed(void)
{
    uint64_t n = BENCH_CHAIN, t0 = BenchTicks();

#if defined(__x86_64__)
    __asm__ volatile(".p2align 6\n1: dec %0\n jnz 1b" : "+r"(n) : : "cc");
#else
    __asm__ volatile("1: subs %0, %0, #1\n b.ne 1b" : "+r"(n) : : "cc");
#endif
    return (double)BENCH_CHAIN / (double)(BenchTicks() - t0);
}

/* A span may begin and end many times, and adds them up. */
static void
BenchBegin(bench_span *s)
{
    s->speed = BenchSpeed();
    s->ran = 0;
    BenchResume(s);
}

static void
BenchPause(bench_span *s)
{
    s->ran += BenchTicks() - s->ticks;
    s->ns += (double)(PlatformTime() - s->wall);
}

static void
BenchResume(bench_span *s)
{
    s->wall = PlatformTime();
    s->ticks = BenchTicks();
}

static void
BenchEnd(bench_span *s)
{
    BenchPause(s);
    s->cycles += (double)s->ran * (s->speed + BenchSpeed()) / 2;
}

/* splitmix64 from a fixed seed: every run gets the same bytes. */
static uint64_t
BenchNext(bench_gen *g)
{
    uint64_t z = g->rng += 0x9E3779B97F4A7C15ull;

    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
    return z ^ (z >> 31);
}

static uint32_t
BenchBelow(bench_gen *g, uint32_t n)
{
    return (uint32_t)(BenchNext(g) % n);
}

static void
BenchPut(bench_gen *g, str s)
{
    if (!StrBufAppend(&g->out, s)) {
        BenchDie("out of memory");
    }
}

#define BENCH_PUTF(g, ...)                             \
    do {                                               \
        if (!StrBufAppendFmt(&(g)->out, __VA_ARGS__)) { \
            BenchDie("out of memory");                 \
        }                                              \
    } while (0)
#define BENCH_PICK(g, pool) StrCstr((pool)[BenchBelow(g, sizeof(pool) / sizeof *(pool))])

static void
BenchPutWord(bench_gen *g, uint32_t len)
{
    static const char alpha[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-./";

    while (len--) {
        BenchPut(g, (str){ alpha + BenchBelow(g, sizeof alpha - 1), 1 });
    }
}

static void
BenchPutBase64(bench_gen *g, const uint8_t *src, size_t len)
{
    static const char digits[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = (uint32_t)src[i] << 16 | (i + 1 < len ? (uint32_t)src[i + 1] << 8 : 0) | (i + 2 < len ? src[i + 2] : 0);
        char four[4] = { digits[v >> 18], digits[v >> 12 & 63], i + 1 < len ? digits[v >> 6 & 63] : '=', i + 2 < len ? digits[v & 63] : '=' };

        BenchPut(g, (str){ four, 4 });
    }
}

/* A kitty image in chunks of 4096 base64 bytes. */
static void
BenchPutImage(bench_gen *g, const char *control, const uint8_t *data, size_t len)
{
    for (size_t at = 0; at < len; at += 3072) {
        size_t n = MIN(len - at, 3072);
        int more = at + n < len;

        if (at) {
            BENCH_PUTF(g, "\x1b_Gm=%d;", more);
        } else {
            BENCH_PUTF(g, "\x1b_G%s,m=%d;", control, more);
        }
        BenchPutBase64(g, data + at, n);
        BenchPut(g, STR("\x1b\\"));
    }
}

static uint8_t *
BenchPngU32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
    return p + 4;
}

/* Finish a chunk whose data ends at `end`: length, tag and checksum. */
static uint8_t *
BenchPngChunk(uint8_t *chunk, const char tag[4], uint8_t *end)
{
    uint32_t crc = 0xFFFFFFFFu;

    BenchPngU32(chunk, (uint32_t)(end - chunk - 8));
    memcpy(chunk + 4, tag, 4);
    for (const uint8_t *p = chunk + 4; p < end; p++) {
        crc ^= *p;
        for (int k = 0; k < 8; k++) {
            crc = crc >> 1 ^ (0xEDB88320u & -(crc & 1));
        }
    }
    return BenchPngU32(end, ~crc);
}

/* Noise, stored without compression so that its size does not vary. */
static uint8_t *
BenchPng(bench_gen *g, uint32_t side, size_t *len)
{
    size_t raw_len = (size_t)side * (side * 4 + 1);
    uint8_t *raw = BenchAlloc(raw_len), *png = BenchAlloc(raw_len + raw_len / 65535 * 5 + 128);
    uint8_t *p = png, *chunk;
    uint32_t a = 1, b = 0;

    for (size_t y = 0, i = 0; y < side; y++) {
        raw[i++] = 0;
        for (uint32_t x = 0; x < side; x++) {
            uint64_t v = BenchNext(g);

            raw[i++] = (uint8_t)v;
            raw[i++] = (uint8_t)(v >> 8);
            raw[i++] = (uint8_t)(v >> 16);
            raw[i++] = 255;
        }
    }
    memcpy(p, "\x89PNG\r\n\x1a\n", 8);
    chunk = p + 8;
    p = BenchPngU32(BenchPngU32(chunk + 8, side), side);
    memcpy(p, "\x08\x06\0\0\0", 5);
    chunk = BenchPngChunk(chunk, "IHDR", p + 5);
    p = chunk + 8;
    *p++ = 0x78;
    *p++ = 0x01;
    for (size_t at = 0; at < raw_len;) {
        size_t n = MIN(raw_len - at, 65535);

        *p++ = at + n == raw_len;
        *p++ = (uint8_t)n;
        *p++ = (uint8_t)(n >> 8);
        *p++ = (uint8_t)~n;
        *p++ = (uint8_t)(~n >> 8);
        memcpy(p, raw + at, n);
        p += n;
        at += n;
    }
    for (size_t i = 0; i < raw_len; i++) {
        a = (a + raw[i]) % 65521;
        b = (b + a) % 65521;
    }
    chunk = BenchPngChunk(chunk, "IDAT", BenchPngU32(p, b << 16 | a));
    *len = (size_t)(BenchPngChunk(chunk, "IEND", chunk + 8) - png);
    free(raw);
    return png;
}

static void
BenchGenAscii(bench_gen *g)
{
    static const char chars[] = "abcdefghijklmnopqrstuvwxyz ABCDEFGHIJKLMNOPQRSTUVWXYZ 0123456789 (){}[];:,.<>=+-*/\"'#!?";
    char line[122];
    uint32_t len = 10 + BenchBelow(g, 111);

    for (uint32_t i = 0; i < len; i++) {
        line[i] = chars[BenchBelow(g, sizeof chars - 1)];
    }
    BenchPut(g, (str){ line, len });
    BenchPut(g, STR("\r\n"));
}

static void
BenchGenProgress(bench_gen *g)
{
    BENCH_PUTF(g, "\rbuilding %3u%% [################################                ] src/module_%04u.c", g->n % 101, g->n % 10000);
}

static void
BenchGenUnicode(bench_gen *g)
{
    static const char *const pool[] = {
        "é", "ñ", "ü", "ß", "ø", "Ω", "λ", "π", "Ж", "я", "ש", "─", "│", "┌", "┘", "█", "░", "→", "✓", "★", "€", "©",
        "汉", "字", "測", "試", "日", "本", "語", "한", "글", "あ", "ア", "😀", "🚀", "🎉", "🔥", "✨",
    };

    for (uint32_t i = 10 + BenchBelow(g, 40); i; i--) {
        BenchPut(g, BenchBelow(g, 6) ? BENCH_PICK(g, pool) : STR(" "));
    }
    BenchPut(g, STR("\r\n"));
}

static void
BenchGenGrapheme(bench_gen *g)
{
    static const char *const pool[] = {
        "e\u0301", "a\u0308\u0323", "n\u0303", "o\u0302\u0301", "Z\u0335\u0336\u0337\u0338\u0334\u033F",
        "👨\u200D👩\u200D👧\u200D👦", "👩🏻\u200D💻", "🏳\uFE0F\u200D🌈", "👍🏽", "🇵🇹", "🇯🇵", "❤\uFE0F",
        "1\uFE0F\u20E3", "क्षि", "\u1100\u1161\u11A8", "ก\u0E34\u0E48",
    };

    for (uint32_t i = 5 + BenchBelow(g, 25); i; i--) {
        BenchPut(g, BENCH_PICK(g, pool));
        if (!BenchBelow(g, 3)) {
            BenchPut(g, STR(" "));
        }
    }
    BenchPut(g, STR("\r\n"));
}

static void
BenchGenCsi(bench_gen *g)
{
    static const char *const sgr[] = { "\x1b[0m", "\x1b[m", "\x1b[1m", "\x1b[7m", "\x1b[31m", "\x1b[32m", "\x1b[1;34m", "\x1b[39m", "\x1b[4m", "\x1b[22m" };
    static const char *const moves[] = { "\x1b[K", "\x1b[2C", "\x1b[A", "\x1b[B", "\x1b[3D", "\x1b[?25l", "\x1b[?25h", "\r\n" };

    BENCH_PUTF(g, "\x1b[%u;%uH", 1 + BenchBelow(g, bench_opt.rows), 1 + BenchBelow(g, bench_opt.cols));
    for (uint32_t i = 3 + BenchBelow(g, 10); i; i--) {
        BenchPut(g, BENCH_PICK(g, sgr));
        BenchPutWord(g, 1 + BenchBelow(g, 8));
        if (!BenchBelow(g, 3)) {
            BenchPut(g, BENCH_PICK(g, moves));
        }
    }
}

static void
BenchGenEscape(bench_gen *g)
{
    uint8_t c[9], raw[3072];
    uint32_t n;

    switch (BenchBelow(g, 10)) {
    case 0: case 1: case 2: case 3:
        for (size_t i = 0; i < sizeof c; i++) {
            c[i] = (uint8_t)BenchNext(g);
        }
        BENCH_PUTF(g, "\x1b[38;2;%u;%u;%u;48;2;%u;%u;%u;1;3;4:3;58;2;%u;%u;%um", c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7], c[8]);
        BenchPutWord(g, 5 + BenchBelow(g, 20));
        BenchPut(g, STR("\x1b[0m "));
        break;
    case 4: case 5:
        BENCH_PUTF(g, "\x1b]8;id=l%u;https://example.com/", g->n);
        BenchPutWord(g, 150 + BenchBelow(g, 150));
        BenchPut(g, STR("\x1b\\"));
        BenchPutWord(g, 8 + BenchBelow(g, 16));
        BenchPut(g, STR("\x1b]8;;\x1b\\ "));
        break;
    case 6:
        BenchPut(g, STR("\x1b]0;"));
        BenchPutWord(g, 60 + BenchBelow(g, 140));
        BenchPut(g, STR("\x07"));
        break;
    case 7:
        BenchPut(g, STR("\x1b]133;A\x07\x1b]7;file://host/home/user/"));
        BenchPutWord(g, 40 + BenchBelow(g, 80));
        BenchPut(g, STR("\x1b\\\x1b]133;B\x07$ "));
        BenchPutWord(g, 10);
        BenchPut(g, STR("\x1b]133;C\x07\r\n\x1b]133;D;0\x07"));
        break;
    case 8:
        n = 1024 + BenchBelow(g, 2048);
        for (uint32_t i = 0; i < n; i++) {
            raw[i] = (uint8_t)BenchNext(g);
        }
        /* Not your clipboard: a command that no terminal has. */
        BenchPut(g, bench_opt.tty ? STR("\x1b]7752;c;") : STR("\x1b]52;c;"));
        BenchPutBase64(g, raw, n);
        BenchPut(g, STR("\x07"));
        break;
    default:
        BenchPut(g, STR("\r\n"));
        break;
    }
}

static void
BenchGenKitty(bench_gen *g)
{
    static uint8_t rgba[64 * 64 * 4];
    char control[64];
    uint32_t id = 1 + g->n % 16;

    for (uint32_t i = 0; i < 64 * 64; i++) {
        rgba[i * 4] = (uint8_t)(i % 64 * 4);
        rgba[i * 4 + 1] = (uint8_t)(i / 64 * 4);
        rgba[i * 4 + 2] = (uint8_t)(id * 16);
        rgba[i * 4 + 3] = 255;
    }
    stbsp_snprintf(control, sizeof control, "a=T,f=32,s=64,v=64,i=%u,q=2", id);
    BenchPutImage(g, control, rgba, sizeof rgba);
    BenchPut(g, STR("\r\n"));
    for (int i = 0; i < 4; i++) {
        BenchGenAscii(g);
    }
}

/* The six pixels under `band` in column `x` that have the color `c`. */
static int
BenchSixelBits(int band, int x, int c, int seed)
{
    int bits = 0;

    for (int dy = 0; dy < 6; dy++) {
        bits |= ((x / 8 + (band + dy) / 8 + seed) % 8 == c) << dy;
    }
    return bits;
}

static void
BenchGenSixel(bench_gen *g)
{
    int seed = (int)(g->n % 8);

    BenchPut(g, STR("\x1bPq\"1;1;64;64"));
    for (int c = 0; c < 8; c++) {
        BENCH_PUTF(g, "#%d;2;%d;%d;%d", c, c * 37 % 101, c * 53 % 101, c * 71 % 101);
    }
    for (int band = 0; band < 64; band += 6) {
        for (int c = 0; c < 8; c++) {
            BENCH_PUTF(g, "#%d", c);
            for (int x = 0, n; x < 64; x += n) {
                int bits = BenchSixelBits(band, x, c, seed);

                for (n = 1; x + n < 64 && BenchSixelBits(band, x + n, c, seed) == bits; n++) {
                }
                BENCH_PUTF(g, "!%d%c", n, '?' + bits);
            }
            BenchPut(g, c == 7 ? STR("-") : STR("$"));
        }
    }
    BenchPut(g, STR("\x1b\\\r\n"));
    for (int i = 0; i < 4; i++) {
        BenchGenAscii(g);
    }
}

static void
BenchGenTui(bench_gen *g)
{
    uint32_t rows = bench_opt.rows, image_row = g->n % (rows / 2 + 1);

    BenchPut(g, STR("\x1b[?1049h\x1b[?2026h\x1b_Ga=d,d=a,q=2\x1b\\\x1b[2J"));
    for (uint32_t row = 0; row < rows; row++) {
        BENCH_PUTF(g, "\x1b[%u;1H\x1b[2K", row + 1);
        if (row == image_row) {
            char control[96];
            size_t len;
            uint8_t *png = BenchPng(g, 256, &len);

            stbsp_snprintf(control, sizeof control, "a=T,f=100,q=2,C=1,c=30,r=15,i=%u", g->n + 1);
            BenchPutImage(g, control, png, len);
            free(png);
        } else {
            BENCH_PUTF(g, "\x1b[38;5;%um frame %u row %u \x1b[0m", (g->n + row) % 256, g->n, row);
        }
    }
    BenchPut(g, STR("\x1b[?25l\x1b[?2026l"));
}

/* Whole units, so a little over `bytes`. */
static str_buf
BenchGenerate(const bench_workload *w, size_t bytes)
{
    bench_gen g = { .rng = 0x9E3779B97F4A7C15ull };

    while (g.out.len < bytes) {
        w->unit(&g);
        g.n++;
    }
    return g.out;
}

static int
BenchCompareDoubles(const void *a, const void *b)
{
    double x = *(const double *)a, y = *(const double *)b;

    return (x > y) - (x < y);
}

static bench_stats
BenchStatsOf(const double *values, int n)
{
    static double v[BENCH_MAX_RUNS];
    bench_stats s;

    memcpy(v, values, (size_t)n * sizeof *v);
    qsort(v, (size_t)n, sizeof *v, BenchCompareDoubles);
    s.median = n % 2 ? v[n / 2] : (v[n / 2 - 1] + v[n / 2]) / 2;
    s.best = v[0];
    s.p95 = v[(n * 95 + 99) / 100 - 1];
    s.spread = s.median > 0 ? (v[n * 3 / 4] - v[n / 4]) / 2 / s.median : 0;
    return s;
}

static bool
BenchHasCycles(const bench_row *r)
{
    return r->cycles[0] > 0;
}

/* What is saved and compared. */
static bench_stats
BenchCost(const bench_row *r)
{
    return BenchStatsOf(BenchHasCycles(r) ? r->cycles : r->ns, r->n);
}

static bench_row *
BenchRow(const char *section, const char *name, double bytes)
{
    bench_row *r = &bench_rows[bench_rows_len];

    if (bench_opt.only) {
        str rest = StrCstr(bench_opt.only), one;

        for (bool more = true; more;) {
            str next;

            more = StrCut(rest, ',', &one, &next);
            one = more ? one : rest;
            if (StrEq(one, StrCstr(name))) {
                break;
            }
            if (!more) {
                return NULL;
            }
            rest = next;
        }
    }
    if (bench_rows_len == BENCH_MAX_ROWS) {
        BenchDie("too many cases");
    }
    bench_rows_len++;
    stbsp_snprintf(r->name, sizeof r->name, "%s/%s", section, name);
    r->bytes = bytes;
    return r;
}

static void
BenchAdd(bench_row *r, double ns, double cycles)
{
    r->ns[r->n] = ns;
    r->cycles[r->n++] = cycles;
}

static void
BenchStyleInit(void)
{
#if defined(_WIN32)
    HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode;

    bench_styled = GetConsoleMode(out, &mode) && SetConsoleMode(out, mode | ENABLE_PROCESSED_OUTPUT | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
#else
    bench_styled = isatty(STDOUT_FILENO);
#endif
}

static const char *
BenchStyle(const char *sgr)
{
    return bench_styled ? sgr : "";
}

static void
BenchHead(const char *section, const char *titles)
{
    printf("\n%s", BenchStyle(BENCH_BOLD));
    for (const char *s = section; *s; s++) {
        putchar(*s >= 'a' && *s <= 'z' ? *s - 'a' + 'A' : *s);
    }
    printf("%s\n%s%s%s\n", BenchStyle(BENCH_PLAIN), BenchStyle(BENCH_DIM), titles, BenchStyle(BENCH_PLAIN));
    for (size_t i = strlen(titles); i; i--) {
        putchar('-');
    }
    putchar('\n');
}

static void
BenchPrintTime(double ns)
{
    if (ns < 1e3) {
        printf("  %7.1f ns", ns);
    } else if (ns < 1e6) {
        printf("  %7.1f us", ns / 1e3);
    } else {
        printf("  %7.2f ms", ns / 1e6);
    }
}

static void
BenchPrintCycles(double n)
{
    if (n < 1e4) {
        printf("  %9.1f ", n);
    } else if (n < 1e7) {
        printf("  %9.1fk", n / 1e3);
    } else {
        printf("  %9.1fM", n / 1e6);
    }
}

/* titles are those of the columns in extra. */
static void
BenchPrint(const bench_row *r, const char *titles, const char *extra)
{
    bench_stats cost = BenchCost(r), time = BenchStatsOf(r->ns, r->n);

    if (bench_head) {
        char line[160];

        stbsp_snprintf(line, sizeof line, "%-10s  %10s%s%s  %7s%s%s", "case", "time", r->bytes > 0 ? "      MiB/s" : "",
                       !BenchHasCycles(r) ? "" : r->bytes > 0 ? "  cycles/byte" : "      cycles ", "spread", titles,
                       bench_bases_len ? "   change" : "");
        BenchHead(bench_head, line);
        bench_head = NULL;
    }
    printf("%-10s", strchr(r->name, '/') + 1);
    BenchPrintTime(time.median);
    if (r->bytes > 0) {
        printf("  %9.1f", r->bytes / 1048576 / (time.median / 1e9));
    }
    if (r->bytes > 0 && BenchHasCycles(r)) {
        printf("  %11.2f", cost.median / r->bytes);
    } else if (BenchHasCycles(r)) {
        BenchPrintCycles(cost.median);
    }
    printf("  %6.1f%%%s", cost.spread * 100, extra);
    for (int i = 0; i < bench_bases_len; i++) {
        const bench_base *b = &bench_bases[i];

        if (!strcmp(b->name, r->name)) {
            double change = cost.median / b->median - 1;
            double noise = 2 * MAX(cost.spread, b->spread);

            printf("  %+6.1f%%", change * 100);
            if (fabs(change) >= MAX(noise, BENCH_MIN_CHANGE)) {
                printf("  %s%s%s", BenchStyle(change < 0 ? BENCH_GREEN : BENCH_RED), change < 0 ? "faster" : "slower", BenchStyle(BENCH_PLAIN));
            }
            break;
        }
    }
    putchar('\n');
    fflush(stdout);
}

static void
BenchPath(char path[256], const char *name)
{
    if (!*name || strpbrk(name, "/\\:")) {
        BenchDie("not a name for results: '%s'", name);
    }
    if (stbsp_snprintf(path, 256, BENCH_DIR "/%s.txt", name) >= 256) {
        BenchDie("the name for results is too long");
    }
}

/* The settings that change what a run does. */
static void
BenchSettings(char out[96])
{
    stbsp_snprintf(out, 96, "mib=%u grid=%ux%u simd=%d", (unsigned)(bench_opt.bytes >> 20), bench_opt.cols, bench_opt.rows, SIMD_WIDTH * 8);
}

static void
BenchLoad(const char *name)
{
    char path[256], line[256], settings[96], saved[96] = "";
    FILE *f;

    BenchPath(path, name);
    BenchSettings(settings);
    f = fopen(path, "r");
    if (!f) {
        BenchDie("cannot open %s", path);
    }
    if (fgets(line, sizeof line, f)) {
        sscanf(line, "# %95[^\r\n]", saved);
    }
    if (strcmp(saved, settings)) {
        BenchDie("%s was saved with other settings: %s, not %s", path, saved, settings);
    }
    while (bench_bases_len < BENCH_MAX_ROWS && fgets(line, sizeof line, f)) {
        bench_base *b = &bench_bases[bench_bases_len];

        bench_bases_len += sscanf(line, "%39s %lf %lf", b->name, &b->median, &b->spread) == 3 && b->median > 0;
    }
    fclose(f);
}

static void
BenchSave(const char *name)
{
    char path[256], settings[96];
    FILE *f;

    BenchPath(path, name);
    BenchSettings(settings);
#if defined(_WIN32)
    _mkdir(BENCH_DIR);
#else
    mkdir(BENCH_DIR, 0755);
#endif
    f = fopen(path, "w");
    if (!f) {
        BenchDie("cannot write %s", path);
    }
    fprintf(f, "# %s\n", settings);
    for (int i = 0; i < bench_rows_len; i++) {
        bench_stats s = BenchCost(&bench_rows[i]);

        fprintf(f, "%s %.2f %.5f\n", bench_rows[i].name, s.median, s.spread);
    }
    if (fclose(f)) {
        BenchDie("cannot write %s", path);
    }
    printf("\nsaved %s\n", path);
}

static int
BenchSourceRead(void *ctx, char *dest, size_t cap)
{
    bench_source *s = ctx;
    size_t n = s->len - s->pos;

    if (!n) {
        return PTY_WOULD_BLOCK;
    }
    n = MIN(n, cap);
    n = MIN(n, BENCH_PIECE);
    if (s->span) {
        BenchPause(s->span);
    }
    memcpy(dest, s->ptr + s->pos, n);
    if (s->span) {
        BenchResume(s->span);
    }
    s->pos += n;
    return (int)n;
}

static void
BenchSourceWait(void *ctx, bool window_events, int timeout_ms)
{
    (void)ctx;
    (void)window_events;
    (void)timeout_ms;
}

static void
BenchFeed(ring *r, vt_state *vt, bench_source *s)
{
    ring_source source = { s, BenchSourceRead, BenchSourceWait };
    ring_sink sink = VtSink(vt);

    while (s->pos < s->len) {
        RingReadSource(r, source, (ring_read_options){ .hz = RING_UNPACED_HZ }, &sink);
    }
    RingDrain(r, sink, DRAIN_FRAME);
}

/* What the window would take between frames. */
static void
BenchSettle(vt_state *vt)
{
    VtTakeReply(vt);
    VtTakeHostRequests(vt);
}

static ring *
BenchRing(void)
{
    ring_params params = { .capacity = RING_DEFAULT_CAPACITY };

    return RingPlaceInMemory(params, PlatformMirrorMap(RingMemory(params), params.capacity));
}

static void
BenchTermInit(bench_term *t, bool draws)
{
    uint32_t w = bench_opt.cols * bench_cell_w, h = bench_opt.rows * bench_cell_h;

    t->ring = BenchRing();
    if (!t->ring) {
        BenchDie("cannot create a terminal");
    }
    t->memory = (arena){ .size = TAB_RESERVE };
    t->vt = VtPlaceInMemory((vt_params){ bench_opt.cols, bench_opt.rows, VT_DEFAULT_SCROLLBACK }, &t->memory);
    VtSetPixelSize(t->vt, bench_cell_w, bench_cell_h, w, h);
    t->frame = (frame){ 0 };
    if (draws) {
        DrawFrameFit(&t->frame, t->vt);
    }
    t->pixels = draws && !PLATFORM_HAS_PICTURE ? BenchAlloc((size_t)w * h * sizeof *t->pixels) : NULL;
}

static void
BenchTermFree(bench_term *t)
{
    ArenaRelease(&t->frame.pixels_memory);
    ArenaRelease(&t->frame.prev_memory);
    free(t->pixels);
    GraphicsKittyStoreRelease(&t->vt->kitty);
    RingRelease(t->ring);
    ArenaRelease(&t->memory);
}

static void
BenchTermPresent(bench_term *t)
{
    present_target to = { t->pixels, t->frame.width, t->frame.height, t->frame.width };

    DrawPresenterUpdate(&t->presenter, to, &t->frame, 0);
}

/* The default fonts, so that your configuration does not move the numbers. */
static type_context *
BenchFonts(void)
{
    static main_app app;
    cell_metrics cell;

    if (!app.fonts) {
        ConfigDefault(&app.config);
        if (!MainLoadFonts(&app) || !FontTypeCellMetrics(app.fonts, BENCH_SIZE_PX, &cell)) {
            BenchDie("cannot load the default font");
        }
        bench_cell_w = cell.w;
        bench_cell_h = cell.h;
    }
    return app.fonts;
}

/* Runs go around the workloads, so a slow moment of the computer is spread
   over all of them. The first round only warms up. */
static void
BenchParseWith(const char *section, bool exact)
{
    enum { N = sizeof bench_workloads / sizeof *bench_workloads };
    bench_row *rows[N] = { 0 };
    str_buf data[N];
    int loops[N];
    bench_term *terms = BenchAlloc(N * sizeof *terms);

    for (int i = 0; i < N; i++) {
        const bench_workload *w = &bench_workloads[i];

        rows[i] = BenchRow(section, w->name, 0);
        if (rows[i]) {
            data[i] = BenchGenerate(w, bench_opt.bytes);
            rows[i]->bytes = (double)data[i].len;
            BenchTermInit(&terms[i], false);
            terms[i].ring->exact = exact;
        }
    }
    for (int run = -1; run < bench_opt.runs; run++) {
        for (int i = 0; i < N; i++) {
            bench_span span = { 0 };
            int n = run < 0 ? 2 : loops[i];

            if (!rows[i]) {
                continue;
            }
            for (int k = 0; k < n; k++) {
                bench_source s = { StrBufView(&data[i]).ptr, data[i].len, 0, &span };

                BenchBegin(&span);
                BenchFeed(terms[i].ring, terms[i].vt, &s);
                BenchEnd(&span);
                BenchSettle(terms[i].vt);
            }
            if (run < 0) {
                loops[i] = 1 + (int)(BENCH_MIN_NS / (span.ns / n + 1));
            } else {
                BenchAdd(rows[i], span.ns / n, span.cycles / n);
            }
        }
    }
    for (int i = 0; i < N; i++) {
        if (rows[i]) {
            BenchPrint(rows[i], "", "");
            BenchTermFree(&terms[i]);
            ArenaRelease(&data[i].memory);
        }
    }
    free(terms);
}

static void
BenchParse(void)
{
    BenchParseWith("parse", true);
}

static void
BenchFlood(void)
{
    BenchParseWith("flood", false);
}

static void
BenchFrame(void)
{
    glyphs g = DrawGlyphsOf(BenchFonts(), BENCH_SIZE_PX);

    for (size_t i = 0; i < sizeof bench_workloads / sizeof *bench_workloads; i++) {
        const bench_workload *w = &bench_workloads[i];
        bench_row *row = BenchRow("frame", w->name, BENCH_BURST);
        double stage[3] = { 0 }, all;
        char extra[96];
        bench_term *t;
        str_buf data;

        if (!row) {
            continue;
        }
        t = BenchAlloc(sizeof *t);
        data = BenchGenerate(w, BENCH_FRAMES * BENCH_BURST);
        BenchTermInit(t, true);
        for (int run = -1; run < bench_opt.runs; run++) {
            bench_span span = { 0 };
            size_t frames = 0;

            for (size_t at = 0; frames < BENCH_FRAMES; at += BENCH_BURST, frames++) {
                bench_source s = { StrBufView(&data).ptr + at, BENCH_BURST, 0, &span };
                uint64_t t0, t1, t2, t3;

                BenchBegin(&span);
                t0 = BenchTicks();
                BenchFeed(t->ring, t->vt, &s);
                t1 = BenchTicks();
                BenchSettle(t->vt);
                DrawFrame(&t->frame, t->vt, g, (selection){ 0 });
                t2 = BenchTicks();
                BenchTermPresent(t);
                t3 = BenchTicks();
                BenchEnd(&span);
                stage[0] += (double)(t1 - t0);
                stage[1] += (double)(t2 - t1);
                stage[2] += (double)(t3 - t2);
            }
            if (run >= 0) {
                BenchAdd(row, span.ns / (double)frames, span.cycles / (double)frames);
            }
        }
        all = (stage[0] + stage[1] + stage[2]) / 100;
        stbsp_snprintf(extra, sizeof extra, "  %4.0f%%  %4.0f%%  %4.0f%%", stage[0] / all, stage[1] / all, stage[2] / all);
        BenchPrint(row, "  parse   draw   copy", extra);
        BenchTermFree(t);
        free(t);
        ArenaRelease(&data.memory);
    }
}

/* The draws together, without the change before each. */
static bench_span
BenchDrawCase(bench_term *t, bench_draw what)
{
    glyphs g = DrawGlyphsOf(BenchFonts(), BENCH_SIZE_PX);
    uint16_t cols = bench_opt.cols, rows = bench_opt.rows;
    selection sel = { 0 };
    bench_span span = { 0 };

    /* From the same screen every time, with the cursor out of the way. */
    VtResize(t->vt, cols, rows);
    DrawFrameFit(&t->frame, t->vt);
    VtFeedText(t->vt, STR("\x1b[0m\x1b[H\x1b[2J\x1b[?25l"));
    for (uint32_t i = 0; i < (uint32_t)cols * rows; i++) {
        if (i % 13 == 0) {
            VtSetFgIndex(t->vt, 1 + i / 13 % 14);
        }
        VtPrintCodepoint(t->vt, '!' + i % 94);
    }
    if (what == BENCH_DRAW_CURSOR) {
        VtFeedText(t->vt, STR("\x1b[?25h"));
    }
    DrawFrameInvalidate(&t->frame);
    DrawFrame(&t->frame, t->vt, g, sel);

    for (uint32_t i = 0; i < BENCH_DRAWS; i++) {
        uint32_t cp = i % 2 ? '#' : '@';

        switch (what) {
        case BENCH_DRAW_FULL:
            DrawFrameInvalidate(&t->frame);
            break;
        case BENCH_DRAW_CELL:
            VtCup(t->vt, rows / 2 + 1, 1);
            VtPrintCodepoint(t->vt, cp);
            break;
        case BENCH_DRAW_LINE:
            VtCup(t->vt, rows / 2 + 1, 1);
            for (uint16_t c = 0; c < cols; c++) {
                VtPrintCodepoint(t->vt, cp);
            }
            break;
        case BENCH_DRAW_CURSOR:
            VtCup(t->vt, rows / 2 + 1, (uint16_t)(1 + i % cols));
            break;
        case BENCH_DRAW_SELECTION:
            DrawSelBegin(&sel, 0, rows / 2);
            DrawSelExtend(&sel, (uint16_t)(1 + i % (cols - 1u)), rows / 2 + 1);
            break;
        case BENCH_DRAW_SCROLL:
            VtCup(t->vt, rows, 1);
            VtIndex(t->vt);
            VtPrintCodepoint(t->vt, cp);
            break;
        default:
            break;
        }
        BenchBegin(&span);
        if (what == BENCH_DRAW_RESIZE) {
            VtResize(t->vt, (uint16_t)(cols - 1 + i % 2), rows);
            DrawFrameFit(&t->frame, t->vt);
        }
        DrawFrame(&t->frame, t->vt, g, sel);
        BenchEnd(&span);
    }
    return span;
}

static void
BenchRender(void)
{
    static const char *const names[BENCH_DRAW_CASES] = {
        [BENCH_DRAW_FULL] = "full",     [BENCH_DRAW_NOTHING] = "nothing",     [BENCH_DRAW_CELL] = "cell",
        [BENCH_DRAW_LINE] = "line",     [BENCH_DRAW_CURSOR] = "cursor",       [BENCH_DRAW_SELECTION] = "selection",
        [BENCH_DRAW_SCROLL] = "scroll", [BENCH_DRAW_RESIZE] = "resize",
    };
    bench_row *rows[BENCH_DRAW_CASES];
    bench_term *t = BenchAlloc(sizeof *t);

    BenchFonts();
    BenchTermInit(t, true);
    for (int i = 0; i < BENCH_DRAW_CASES; i++) {
        rows[i] = BenchRow("render", names[i], 0);
    }
    for (int run = -1; run < bench_opt.runs; run++) {
        for (int i = 0; i < BENCH_DRAW_CASES; i++) {
            bench_span span = rows[i] ? BenchDrawCase(t, (bench_draw)i) : (bench_span){ 0 };

            if (rows[i] && run >= 0) {
                BenchAdd(rows[i], span.ns / BENCH_DRAWS, span.cycles / BENCH_DRAWS);
            }
        }
    }
    for (int i = 0; i < BENCH_DRAW_CASES; i++) {
        if (rows[i]) {
            BenchPrint(rows[i], "", "");
        }
    }
    BenchTermFree(t);
    free(t);
}

static void
BenchGlyphs(type_context *fonts, uint32_t lo, uint32_t hi, uint32_t n)
{
    glyph out;

    for (uint32_t i = 0; i < n; i++) {
        if (FontTypeGlyph(fonts, lo + i % (hi - lo), BENCH_SIZE_PX, 0, &out)) {
            BenchDie("cannot rasterize a glyph");
        }
        __asm__ volatile("" : : "r"(&out) : "memory");
    }
}

static void
BenchGlyph(void)
{
    static const struct {
        const char *name;
        uint32_t    lo;
        uint32_t    hi;
        bool        raster;
    } cases[] = {
        { "ascii", 0x21, 0x7F, false },       { "latin", 0xC0, 0x180, false },       { "cjk", 0x4E00, 0x4F00, false },
        { "ascii-new", 0x21, 0x7F, true },    { "latin-new", 0xC0, 0x180, true },    { "cjk-new", 0x4E00, 0x4F00, true },
        { "emoji-new", 0x1F600, 0x1F640, true },
    };
    enum { N = sizeof cases / sizeof *cases };
    type_context *fonts = BenchFonts();
    bench_row *rows[N];

    for (int i = 0; i < N; i++) {
        rows[i] = BenchRow("glyph", cases[i].name, 0);
    }
    for (int run = -1; run < bench_opt.runs; run++) {
        for (int i = 0; i < N; i++) {
            uint32_t n = cases[i].hi - cases[i].lo;
            bench_span span = { 0 };

            if (!rows[i]) {
                continue;
            }
            if (cases[i].raster) {
                bool ascii = cases[i].lo < 0x7F;

                /* Clearing rasterizes ASCII again. */
                if (ascii) {
                    BenchBegin(&span);
                }
                FontTypeClearAtlas(fonts);
                if (!ascii) {
                    BenchBegin(&span);
                    BenchGlyphs(fonts, cases[i].lo, cases[i].hi, n);
                }
            } else {
                BenchGlyphs(fonts, cases[i].lo, cases[i].hi, n);
                n = BENCH_LOOKUPS;
                BenchBegin(&span);
                BenchGlyphs(fonts, cases[i].lo, cases[i].hi, n);
            }
            BenchEnd(&span);
            if (run >= 0) {
                BenchAdd(rows[i], span.ns / n, span.cycles / n);
            }
        }
    }
    for (int i = 0; i < N; i++) {
        if (rows[i]) {
            BenchPrint(rows[i], "", "");
        }
    }
}

#if defined(_WIN32)
static bool
BenchSpawn(bench_child *c, const char *path, bool self)
{
    static const char shell[] = "-e cmd.exe /d /k";
    SECURITY_ATTRIBUTES inherit = { sizeof inherit, NULL, TRUE };
    STARTUPINFOW si = { .cb = sizeof si, .dwFlags = STARTF_USESTDHANDLES };
    PROCESS_INFORMATION pi;
    char line[SPAWN_PATH_MAX];
    WCHAR wide[SPAWN_PATH_MAX];
    HANDLE write;
    bool ok;

    if (stbsp_snprintf(line, sizeof line, "\"%s\"%s %s", path, self ? " +app" : "", shell) >= (int)sizeof line ||
        !MultiByteToWideChar(CP_UTF8, 0, line, -1, wide, SPAWN_PATH_MAX) || !CreatePipe(&c->out, &write, &inherit, 0)) {
        return false;
    }
    SetHandleInformation(c->out, HANDLE_FLAG_INHERIT, 0);
    si.hStdError = write;
    /* This is a console program, but the app is not. */
    ok = CreateProcessW(NULL, wide, NULL, NULL, TRUE, DETACHED_PROCESS, NULL, NULL, &si, &pi);
    CloseHandle(write);
    if (!ok) {
        CloseHandle(c->out);
        return false;
    }
    CloseHandle(pi.hThread);
    c->process = pi.hProcess;
    return true;
}

/* 0 if there is nothing yet, -1 at the end. */
static int
BenchChildRead(bench_child *c, char *buf, size_t cap)
{
    DWORD n = 0;

    if (!PeekNamedPipe(c->out, NULL, 0, NULL, &n, NULL)) {
        return -1;
    }
    if (!n) {
        Sleep(1);
        return 0;
    }
    return ReadFile(c->out, buf, (DWORD)cap, &n, NULL) ? (int)n : -1;
}

static void
BenchChildEnd(bench_child *c)
{
    TerminateProcess(c->process, 0);
    WaitForSingleObject(c->process, INFINITE);
    CloseHandle(c->process);
    CloseHandle(c->out);
    Sleep(100);
}
#else
static bool
BenchSpawn(bench_child *c, const char *path, bool self)
{
    const char *with_self[] = { path, "+app", "-e", "/bin/sh", NULL };
    const char *without[] = { path, "-e", "/bin/sh", NULL };
    int fd[2];

    if (pipe(fd)) {
        return false;
    }
    c->process = fork();
    if (!c->process) {
        dup2(fd[1], STDERR_FILENO);
        close(fd[0]);
        close(fd[1]);
        execv(path, (char *const *)(self ? with_self : without));
        _exit(127);
    }
    close(fd[1]);
    c->out = fd[0];
    if (c->process < 0) {
        close(fd[0]);
        return false;
    }
    return true;
}

static int
BenchChildRead(bench_child *c, char *buf, size_t cap)
{
    struct pollfd p = { c->out, POLLIN, 0 };
    ssize_t n;

    if (poll(&p, 1, 10) <= 0) {
        return 0;
    }
    n = read(c->out, buf, cap);
    return n > 0 ? (int)n : -1;
}

static void
BenchChildEnd(bench_child *c)
{
    kill(c->process, SIGKILL);
    waitpid(c->process, NULL, 0);
    close(c->out);
    usleep(100000);
}
#endif

/* Launch the app until it had its first frame and the last stage. False if it
   did not draw. */
static bool
BenchLaunch(const char *path, bool self, startup_stage last, uint64_t at[BENCH_STAGES])
{
    char text[4096];
    size_t len = 0;
    uint64_t start = PlatformTime();
    bench_child c;

    memset(at, 0, BENCH_STAGES * sizeof *at);
    if (!BenchSpawn(&c, path, self)) {
        BenchDie("cannot run %s", path);
    }
    while (!(at[STARTUP_FRAME] && at[last]) && PlatformTime() - start < BENCH_LAUNCH_NS) {
        int n = BenchChildRead(&c, text + len, sizeof text - 1 - len);
        char *line = text, *end;

        if (n < 0) {
            break;
        }
        len += (size_t)n;
        text[len] = '\0';
        for (; (end = strchr(line, '\n')); line = end + 1) {
            char name[16];
            unsigned long long when;

            if (sscanf(line, "startup %15s %llu", name, &when) != 2) {
                continue;
            }
            for (int i = 0; i < BENCH_STAGES; i++) {
                if (!strcmp(name, startup_names[i])) {
                    at[i] = when - start;
                }
            }
        }
        len -= (size_t)(line - text);
        memmove(text, line, len);
        if (len == sizeof text - 1) {
            len = 0;
        }
    }
    BenchChildEnd(&c);
    return at[STARTUP_FRAME] != 0;
}

static void
BenchStartup(void)
{
    const char *path = bench_opt.app ? bench_opt.app : bench_self;
    static bench_row other[BENCH_STAGES];
    bench_row *rows[BENCH_STAGES] = { 0 };
    startup_stage last = STARTUP_PROMPT;
    double before = 0;

    PlatformEnvSet("VELOCITTY_STARTUP_TRACE", "1");
    for (int run = -1; run < bench_opt.runs; run++) {
        uint64_t at[BENCH_STAGES], than[BENCH_STAGES] = { 0 };

        if (!BenchLaunch(path, !bench_opt.app, last, at)) {
            BenchDie("%s did not draw a frame", path);
        }
        if (bench_opt.against && !BenchLaunch(bench_opt.against, false, last, than)) {
            BenchDie("%s did not draw a frame", bench_opt.against);
        }
        if (run < 0) {
            /* Older builds do not report the last stages. */
            while (last > STARTUP_FRAME && !(at[last] && (!bench_opt.against || than[last]))) {
                last--;
            }
            for (int i = 0; i < BENCH_STAGES; i++) {
                rows[i] = at[i] ? BenchRow("startup", startup_names[i], 0) : NULL;
            }
            continue;
        }
        for (int i = 0; i < BENCH_STAGES; i++) {
            if (rows[i] && at[i]) {
                BenchAdd(rows[i], (double)at[i], 0);
            }
            if (than[i]) {
                BenchAdd(&other[i], (double)than[i], 0);
            }
        }
    }
    if (bench_opt.against) {
        bench_bases_len = 0;
    }
    for (int i = 0; i < BENCH_STAGES; i++) {
        char extra[48];
        bench_stats s;

        if (!rows[i] || !rows[i]->n) {
            continue;
        }
        if (other[i].n) {
            bench_base *b = &bench_bases[bench_bases_len++];

            s = BenchCost(&other[i]);
            memcpy(b->name, rows[i]->name, sizeof b->name);
            b->median = s.median;
            b->spread = s.spread;
        }
        s = BenchCost(rows[i]);
        stbsp_snprintf(extra, sizeof extra, "  %7.1f ms  %+7.1f ms", s.p95 / 1e6, (s.median - before) / 1e6);
        before = s.median;
        BenchPrint(rows[i], "         p95        step", extra);
    }
}

static int
BenchTerminalStream(void)
{
    static char buf[BENCH_PIECE];
    arena memory = { .size = TAB_RESERVE };
    vt_state *vt;
    ring *r = BenchRing();
    FILE *f;
    size_t n;

    if (!bench_opt.data) {
        BenchDie("+terminal-stream needs --data=FILE");
    }
    f = strcmp(bench_opt.data, "-") ? fopen(bench_opt.data, "rb") : stdin;
    if (!f) {
        BenchDie("cannot open %s", bench_opt.data);
    }
#if defined(_WIN32)
    _setmode(_fileno(f), _O_BINARY);
#endif
    setvbuf(f, NULL, _IONBF, 0);
    if (!r) {
        BenchDie("cannot create a terminal");
    }
    vt = VtPlaceInMemory((vt_params){ bench_opt.cols, bench_opt.rows, VT_DEFAULT_SCROLLBACK }, &memory);
    r->exact = !bench_opt.drop;
    while ((n = fread(buf, 1, sizeof buf, f))) {
        bench_source s = { buf, n, 0, NULL };
        ring_sink sink = VtSink(vt);

        while (s.pos < s.len) {
            RingReadSource(r, (ring_source){ &s, BenchSourceRead, BenchSourceWait }, (ring_read_options){ .hz = RING_UNPACED_HZ }, &sink);
        }
    }
    if (ferror(f)) {
        BenchDie("cannot read %s", bench_opt.data);
    }
    RingDrain(r, VtSink(vt), DRAIN_FRAME);
    return 0;
}

static int
BenchWriteWorkload(const char *name)
{
    for (size_t i = 0; name && i < sizeof bench_workloads / sizeof *bench_workloads; i++) {
        if (!strcmp(name, bench_workloads[i].name)) {
            str_buf data = BenchGenerate(&bench_workloads[i], bench_opt.bytes);
            FILE *f = bench_opt.out ? fopen(bench_opt.out, "wb") : stdout;

            if (!f) {
                BenchDie("cannot write %s", bench_opt.out);
            }
#if defined(_WIN32)
            _setmode(_fileno(f), _O_BINARY);
#endif
            if (fwrite(StrBufView(&data).ptr, 1, data.len, f) != data.len || fclose(f)) {
                BenchDie("cannot write the workload");
            }
            return 0;
        }
    }
    fputs("Workloads:\n", stderr);
    for (size_t i = 0; i < sizeof bench_workloads / sizeof *bench_workloads; i++) {
        fprintf(stderr, "  %-10s %s\n", bench_workloads[i].name, bench_workloads[i].about);
    }
    return 1;
}

static int
BenchSuite(int argc, char **argv)
{
    enum { N = sizeof bench_sections / sizeof *bench_sections };
    bool wanted[N] = { 0 }, any = false;
    char settings[96], path[256];

    for (int i = 0; i < argc; i++) {
        int k = 0;

        while (k < N && strcmp(argv[i], bench_sections[k].name)) {
            k++;
        }
        if (k == N) {
            BenchDie("no section '%s'; see --help", argv[i]);
        }
        wanted[k] = any = true;
    }
    if (bench_opt.save) {
        BenchPath(path, bench_opt.save);
    }
    if (bench_opt.compare) {
        BenchLoad(bench_opt.compare);
    }
    BenchSettings(settings);
    printf("velocitty-bench runs=%d %s\n", bench_opt.runs, settings);
#if defined(__VERSION__)
    printf("compiler " __VERSION__
#if !defined(NDEBUG)
           ", NOT OPTIMIZED"
#endif
           "\n");
#endif
#if defined(_WIN32)
    SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS);
#endif
    /* Let the processor leave its low power states. */
    for (uint64_t start = PlatformTime(); PlatformTime() - start < BENCH_SPIN_NS;) {
    }
    for (int k = 0; k < N; k++) {
        if (!any || wanted[k]) {
            bench_head = bench_sections[k].name;
            bench_sections[k].run();
        }
    }
    if (!bench_rows_len) {
        BenchDie("no case matches --only=%s", bench_opt.only);
    }
    if (bench_opt.save) {
        BenchSave(bench_opt.save);
    }
    return 0;
}

#include "bench_terminal.c"

static uint32_t
BenchNumber(const char *arg, const char *v, uint32_t min, uint32_t max)
{
    char *end;
    unsigned long n = strtoul(v, &end, 10);

    if (*v < '0' || *v > '9' || *end || n < min || n > max) {
        BenchDie("%s: expected a number from %u to %u", arg, min, max);
    }
    return (uint32_t)n;
}

static const char *
BenchValue(const char *arg, const char *name)
{
    size_t n = strlen(name);

    return !strncmp(arg, name, n) && arg[n] == '=' ? arg + n + 1 : NULL;
}

int
main(int argc, char **argv)
{
    static char self[SPAWN_PATH_MAX];
    const char *action = argc > 1 && argv[1][0] == '+' ? argv[1] : NULL;
    int rest = 0;

#if defined(_WIN32)
    WCHAR wide[MAX_PATH];

    if (!GetModuleFileNameW(NULL, wide, MAX_PATH) || !WideCharToMultiByte(CP_UTF8, 0, wide, -1, self, sizeof self, NULL, NULL)) {
        BenchDie("cannot find this program");
    }
#else
    if (readlink("/proc/self/exe", self, sizeof self - 1) <= 0) {
        BenchDie("cannot find this program");
    }
#endif
    bench_self = self;
    BenchStyleInit();
    if (action && !strcmp(action, "+app")) {
        return MainVelocitty(argc - 1, argv + 1);
    }
    if (action && !strcmp(action, "+terminal-stream")) {
        bench_opt.rows = 80;
    }
    if (action && (!strcmp(action, "+terminal") || !strcmp(action, "+versus"))) {
        bench_opt.runs = 5;
        bench_opt.bytes = 8u << 20;
        bench_opt.rows = 30;
    }
    for (int i = action ? 2 : 1; i < argc; i++) {
        const char *a = argv[i], *v;
        unsigned cols, rows;
        int used = 0;

        if (!strcmp(a, "--help") || !strcmp(a, "-h")) {
            fputs(bench_usage, stdout);
            return 0;
        } else if (!strcmp(a, "--drop")) {
            bench_opt.drop = true;
        } else if ((v = BenchValue(a, "--runs"))) {
            bench_opt.runs = (int)BenchNumber(a, v, 1, BENCH_MAX_RUNS);
        } else if ((v = BenchValue(a, "--mib"))) {
            bench_opt.bytes = (size_t)BenchNumber(a, v, 1, 1024) << 20;
        } else if ((v = BenchValue(a, "--grid"))) {
            if (sscanf(v, "%4ux%4u%n", &cols, &rows, &used) != 2 || v[used] || cols < 8 || cols > 1000 || rows < 4 || rows > DRAW_MAX_ROWS) {
                BenchDie("%s: expected COLSxROWS", a);
            }
            bench_opt.cols = (uint16_t)cols;
            bench_opt.rows = (uint16_t)rows;
        } else if ((v = BenchValue(a, "--terminal-cols"))) {
            bench_opt.cols = (uint16_t)BenchNumber(a, v, 1, 1000);
        } else if ((v = BenchValue(a, "--terminal-rows"))) {
            bench_opt.rows = (uint16_t)BenchNumber(a, v, 1, DRAW_MAX_ROWS);
        } else if ((v = BenchValue(a, "--only"))) {
            bench_opt.only = v;
        } else if ((v = BenchValue(a, "--save"))) {
            bench_opt.save = v;
        } else if ((v = BenchValue(a, "--compare"))) {
            bench_opt.compare = v;
        } else if ((v = BenchValue(a, "--app"))) {
            bench_opt.app = v;
        } else if ((v = BenchValue(a, "--against"))) {
            bench_opt.against = v;
        } else if ((v = BenchValue(a, "--data"))) {
            bench_opt.data = v;
        } else if ((v = BenchValue(a, "--out"))) {
            bench_opt.out = v;
        } else if ((v = BenchValue(a, "--sections"))) {
            bench_opt.sections = v;
        } else if ((v = BenchValue(a, "--rest"))) {
            bench_opt.rest = BenchNumber(a, v, 0, 600);
        } else if ((v = BenchValue(a, "--report"))) {
            bench_opt.report = v;
        } else if ((v = BenchValue(a, "--launched"))) {
            bench_opt.launched = strtoull(v, NULL, 10);
        } else if (a[0] == '-') {
            BenchDie("unknown option %s; see --help", a);
        } else {
            argv[rest++] = argv[i];
        }
    }
    if (!action) {
        return BenchSuite(rest, argv);
    }
    if (!strcmp(action, "+terminal-stream")) {
        return BenchTerminalStream();
    }
    if (!strcmp(action, "+terminal")) {
        return BenchTerminal(rest, argv);
    }
    if (!strcmp(action, "+versus")) {
        return BenchVersus(rest, argv);
    }
    if (!strcmp(action, "+generate")) {
        return BenchWriteWorkload(rest ? argv[0] : NULL);
    }
    BenchDie("unknown action %s; see --help", action);
}
