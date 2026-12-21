/* 
 * Poof2 - C Build System - Copyright @ Vasco Alves 2026 
 */

#include <stdbool.h>
#include <stdint.h>

#define POOF_VERSION "2.0.0"

#define POOF_LIST_MAX 32

typedef struct {
    const char *compiler;                /* "cc" when NULL */
    const char *output;                  /* -o */
    const char *inputs[POOF_LIST_MAX];   /* sources and objects */
    const char *includes[POOF_LIST_MAX]; /* -I */
    const char *defines[POOF_LIST_MAX];  /* -D, "NAME" or "NAME=VALUE" */
    const char *libs[POOF_LIST_MAX];     /* -l */
    const char *flags[POOF_LIST_MAX];    /* passed as written, e.g. "-c" */
    uint8_t optimization;                /* -O0, -O1, -O2, -O3 */
    int8_t debug;                        /* -g */
} poof_compile_flags;


static int PoofCmdInternal(const char *program, ...);
#define PoofCmd(...) PoofCmdInternal(__VA_ARGS__, (const char *)NULL)

static int PoofCompile(poof_compile_flags flags);

static int PoofStaleInternal(const char *output, ...);
#define PoofStale(...) PoofStaleInternal(__VA_ARGS__, (const char *)NULL)

static void PoofRebuildInternal(int argc, char **argv, const char *source);
#define POOF_REBUILD_URSELF(argc, argv) PoofRebuildInternal((argc), (argv), __FILE__)

typedef struct {
    int (*build)(void);
    const char *run[POOF_LIST_MAX];
    const char *watch[POOF_LIST_MAX];
    const char *reload[POOF_LIST_MAX];
    const char *ignore[POOF_LIST_MAX];
    uint16_t port;
    uint16_t target;
} poof_live;

static int PoofLive(poof_live live);
