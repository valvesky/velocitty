#pragma once

#include "font.h"
#include "grid.h"

#define CONFIG_MAX_FONT_FAMILY    128
#define CONFIG_MAX_FONT_FALLBACKS 16
#define CONFIG_MAX_CANDIDATES     4
#define CONFIG_MAX_FILE           (16 << 20)
#define CONFIG_STRING_MAX         512
#define CONFIG_REL                "velocitty/config.toml"

#if defined(_WIN32) || defined(__APPLE__)
#define CONFIG_DEFAULT_FONT_SIZE  12.0f
#define CONFIG_THEMED_FONT_SIZE   12.0f
#else
#define CONFIG_DEFAULT_FONT_SIZE  8.0f
#define CONFIG_THEMED_FONT_SIZE   9.0f
#endif

typedef struct {
    char    name[CONFIG_MAX_FONT_FAMILY];
    uint8_t len;
} font_family;

typedef struct {
    color_scheme scheme;
    uint32_t     pad_px;
    font_family  font_family;
    font_family  font_fallbacks[CONFIG_MAX_FONT_FALLBACKS];
    uint8_t      font_fallbacks_len;
    float        font_size;
} config;

typedef struct {
    size_t   pos;
    uint32_t line;
    uint32_t col;
} config_error;

typedef enum {
    CONFIG_SLOT_NONE,
    CONFIG_SLOT_FG,
    CONFIG_SLOT_BG,
    CONFIG_SLOT_CURSOR,
    CONFIG_SLOT_PALETTE,
    CONFIG_SLOT_BRIGHT_FG,
} config_slot_kind;

typedef struct {
    config_slot_kind kind;
    uint8_t          palette;
} config_slot;

typedef struct {
    str    src;
    size_t i;
    str    table;
    char   string_buf[CONFIG_STRING_MAX];
} config_parser;

typedef struct {
    char path[CONFIG_MAX_CANDIDATES][SPAWN_PATH_MAX];
    bool set[CONFIG_MAX_CANDIDATES];
} config_paths;

static str ConfigFontFamilyName(const font_family *f);
static void ConfigDefault(config *c);
static bool ConfigFamily(const config *c, str *out);
static font_request ConfigFonts(const config *c, str names[CONFIG_MAX_FONT_FALLBACKS + 1]);
static config_error ConfigErrorAt(str src, size_t at);
static int ConfigParse(str src, const config *base, config *out, config_error *err);
static void ConfigCandidates(config_paths *paths);
static const char *ConfigPick(const config_paths *paths, bool (*exists)(const char *path));
static float ConfigFontSizeFallback(const char *theme_colors);
static config ConfigLoad(void);
static uint64_t ConfigWatchStamp(void);
