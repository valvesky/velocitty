#pragma once

#include "vt.h"

#define INPUT_BUF 64

typedef struct {
    bool     app_cursor;
    uint16_t kitty;
    uint8_t  modify_other_keys;
    bool     bracket_paste;
    bool     win32;
    bool     mouse_sgr;
    bool     mouse_pixels;
    bool     mouse_urxvt;
    uint16_t cols;
    uint16_t rows;
} input_modes;

typedef enum {
    BUTTON_LEFT,
    BUTTON_MIDDLE,
    BUTTON_RIGHT,
    BUTTON_NONE,
    BUTTON_WHEEL_UP,
    BUTTON_WHEEL_DOWN,
} button;

typedef struct {
    button  button;
    bool    press;
    bool    motion;
    int32_t x;
    int32_t y;
    key_mod mods;
} mouse_report;

static input_modes InputModesOf(const vt_state *vt);
static button InputButtonOf(mouse_button b);
static str InputKey(key_code code, key_mod mods, input_modes modes, uint32_t cp, char buf[INPUT_BUF]);
static str InputKeyEvent(const key_event *k, input_modes modes, char buf[INPUT_BUF]);
static bool InputShortcut(key_code key, key_mod mods, uint32_t letter, event *ev);
#if PLATFORM_HAS_TABS
static bool InputTabShortcut(key_code key, key_mod mods, uint32_t letter, event *ev);
#endif
static void InputText(void *ctx, void (*out)(void *ctx, str bytes), str bytes, input_modes modes);
static str InputMouse(input_modes modes, mouse_report r, uint32_t ox, uint32_t oy, uint32_t cell_w, uint32_t cell_h, char buf[INPUT_BUF]);
static void InputPaste(void *ctx, void (*out)(void *ctx, str bytes), str raw, input_modes modes);
