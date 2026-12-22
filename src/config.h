#pragma once

#include "font.h"
#include "grid.h"
#include "vt.h"

#define CONFIG_MAX_FONT_FAMILY    128
#define CONFIG_MAX_FONT_FALLBACKS 16
#define CONFIG_MAX_CANDIDATES     4
#define CONFIG_MAX_FILE           (16 << 20)
#define CONFIG_STRING_MAX         512
#define CONFIG_REL                "velocitty/config.toml"
#define CONFIG_SLOTS              25
#define CONFIG_MAX_SHELL          512
#define CONFIG_SHELL_ARGS         (CONFIG_MAX_SHELL / 2 + 2)
#define CONFIG_MAX_SCROLLBACK     100000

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
    uint32_t     scrollback; /* Lines, with those on screen. */
    char         shell[CONFIG_MAX_SHELL + 1]; /* A command line. Empty for the default. */
} config;

/* A shell's command line in the form it is started with. */
typedef struct {
    char        text[2 * CONFIG_MAX_SHELL + 2];
    const char *argv[CONFIG_SHELL_ARGS];
} config_shell;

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
    CONFIG_SLOT_PAD,
    CONFIG_SLOT_FONT_FAMILY,
    CONFIG_SLOT_FONT_SIZE,
    CONFIG_SLOT_FONT_FALLBACKS,
    CONFIG_SLOT_SCROLLBACK,
    CONFIG_SLOT_SHELL,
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

/* Where in a config file to put the value of a key. */
typedef struct {
    enum {
        CONFIG_PUT_TABLE, /* In a new table at the end. */
        CONFIG_PUT_TOP,
        CONFIG_PUT_LINE,  /* As a line of the key's table. */
        CONFIG_PUT_AFTER, /* As a line after a key that sets this one too. */
        CONFIG_PUT_OVER,  /* Over the value that it has. */
    } how;
    size_t start;
    size_t end;
} config_place;

/* The settings, in the order they are shown. */
typedef enum {
    CONFIG_SETTING_SHELL,
    CONFIG_SETTING_FONT,
    CONFIG_SETTING_FALLBACKS,
    CONFIG_SETTING_SIZE,
    CONFIG_SETTING_PAD,
    CONFIG_SETTING_OPACITY,
    CONFIG_SETTING_SCROLLBACK,
    CONFIG_SETTING_FG,
    CONFIG_SETTING_BG,
    CONFIG_SETTING_CURSOR,
    CONFIG_SETTING_NORMAL,
    CONFIG_SETTING_BRIGHT,
    CONFIG_SETTINGS,
} config_setting;

typedef struct {
    char path[CONFIG_MAX_CANDIDATES][SPAWN_PATH_MAX];
    bool set[CONFIG_MAX_CANDIDATES];
} config_paths;

static str ConfigFontFamilyName(const font_family *f);
static void ConfigDefault(config *c);
static bool ConfigFamily(const config *c, str *out);
static bool ConfigShell(const config *c, config_shell *out);
static font_request ConfigFonts(const config *c, str names[CONFIG_MAX_FONT_FALLBACKS + 1]);
static config_error ConfigErrorAt(str src, size_t at);
static int ConfigParse(str src, const config *base, config *out, config_error *err);
static void ConfigCandidates(config_paths *paths);
static const char *ConfigPick(const config_paths *paths, bool (*exists)(const char *path));
static float ConfigFontSizeFallback(const char *theme_colors);
static config ConfigLoad(void);
static uint64_t ConfigWatchStamp(void);
static bool ConfigEdit(str_buf *text, const config *want);
static void ConfigToSettings(const config *c, settings *s);
static void ConfigFromSettings(const config *base, const settings *s, config *out);
#if PLATFORM_HAS_SETTINGS
static bool ConfigSave(const config *old, const config *next);
#endif
