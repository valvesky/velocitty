#pragma once
/*
Tabs are useful in traditional desktop environments 
but undesirable in tiling window managers. 

On Windows, tabs are enabled by default, use native UI
and look similar to Windows Terminal. 
*/

#include "draw.h"
#include "platform.h"
#include "ring.h"
#include "vt.h"

#define TAB_TITLE_MAX        256
#define TAB_BACKGROUND_BYTES (1u << 20)
#define TAB_PTY_RESERVE      ((size_t)1 << 30) /* of addresses */
#define TAB_RESERVE          ((size_t)52 << 30) /* for all of a tab */

#define TABS_HEIGHT       40
#define TABS_MAXIMIZED    32
#define TABS_LEFT         8
#define TABS_TAB_W        240
#define TABS_TAB_H        32
#define TABS_TAB_MIN      100
#define TABS_ROUND        8
#define TABS_FLARE        4
#define TABS_NEW_GAP      4
#define TABS_NEW_W        32
#define TABS_NEW_H        24
#define TABS_GRIP         40
#define TABS_CAPTION_W    46
#define TABS_CAPTIONS     (TAB_PART_CLOSE - TAB_PART_SETTINGS + 1)
#define TABS_ICON         16
#define TABS_ICON_SHOW    80 /* Narrower tabs leave the icon out for the close button. */
#define TABS_CROSS        24
#define TABS_CROSS_SHOW   56 /* Narrower tabs show their close button only when on screen. */
#define TABS_DRAG         4
#define TABS_MAX_ICONS    64
#define TABS_RED          0xC42B1Cu
#define TABS_DARK         0x333333u
#define TABS_LIGHT        0xE8E8E8u

typedef struct {
    selection    sel;
    bool         dragging;
    bool         drag_moved;
    uint8_t      clicks;
    uint32_t     click_time;
    sel_point    click;
    mouse_button held;
    bool         link_hover;
} tab_mouse;

typedef struct {
    const char *const  *cmd;
    const char         *cwd;
    const char         *title; /* The shell's name if NULL. */
    dimensions          dims;
    uint32_t            cell_w;
    uint32_t            cell_h;
    uint32_t            scrollback;
    const color_scheme *scheme;
} tab_options;

typedef struct {
    const char *file;
    uint32_t   *pixels;
} tab_icon;

typedef struct {
    arena            memory; /* for all of this, but the ring and images */
    pty              pty;
    ring            *ring;
    vt_state        *vt; /* NULL until TabsAdd. */
    tab_mouse        mouse;
    tab_shell        shell;
    char             title[TAB_TITLE_MAX];
    size_t           budget; /* Bytes a tab in the background may still read this frame. */
    bool             closing;
    tab_options      how;
    platform_thread  opening; /* Has the pty until TabOpened. */
    window          *window;  /* For the thread below. */
    platform_thread  naming;  /* Has the shell and the icon until TabNamed. */
    bool             named;   /* The thread is done. */
    uint32_t        *icon;
    int32_t          icon_size;
    bool             has_icon;
    bool             failed;
} tab;

typedef enum {
    TAB_PART_NONE,
    TAB_PART_TAB,
    TAB_PART_CROSS,
    TAB_PART_NEW,
    TAB_PART_GRIP,
    TAB_PART_SETTINGS,
    TAB_PART_MINIMIZE,
    TAB_PART_MAXIMIZE,
    TAB_PART_CLOSE,
} tab_part_kind;

typedef struct {
    tab_part_kind kind;
    int           at;
} tab_part;

typedef struct tabs {
    tab      *list[PLATFORM_MAX_TABS];
    int       count;
    tab      *shown;
    uint32_t  color; /* Of the tab on screen. */
    float     scale;
    int32_t   width;
    bool      focused;
    bool      light;
    tab_part  hover;
    tab_part  down;
    bool      captured;
    bool      dragging;
    int32_t   press_x;
    int32_t   grab_x;
    int32_t   drag_x;
    tab_icon  icons[TABS_MAX_ICONS];
    int       icons_len;
    arena     icons_memory;
    arena     pixels_memory; /* for the mask too */
    uint32_t *pixels;
    uint8_t  *mask;
    size_t    pixels_len;
    int32_t   height;
} tabs;

static tab *TabStart(const tab_options *o);
static int TabOpened(tab *t);
static int TabRetry(tab *t, const char *const *cmd);
static void TabName(window *w, tab *t);
static bool TabNamed(window *w, tab *t, bool wait);
static void TabClose(tab *t);
static void TabSetTitle(tab *t, str title);
static void TabMouseReset(tab_mouse *m);
static void TabFlushReply(tab *t);
static void TabFocus(tab *t, bool on);
static void TabServe(tab *t);
static int TabsAdd(window *w, tab *t, const tab_options *o);
static int TabsIndex(const tabs *t, const tab *which);
static tab *TabsAt(const tabs *t, int at);
static void TabsMove(tabs *t, int from, int to);
static tab *TabsSurvivor(const tabs *t);
static void TabsSweep(window *w);
static void TabsClose(tabs *t);

#if PLATFORM_HAS_TABS
static int32_t TabsHeight(const window *w);
static int32_t TabsMinWidth(const window *w);
static int32_t TabsPx(const window *w, int32_t v);
static ui_rect TabsRect(const window *w, tab_part part);
static tab_part TabsHit(const window *w, int32_t x, int32_t y);
static void TabsDraw(window *w);
static void TabsRescale(window *w);
static void TabsResize(window *w, int32_t width);
static void TabsSetColor(window *w, uint32_t color);
static void TabsSetFocused(window *w, bool on);
static void TabsSetLight(window *w, bool on);
static void TabsHover(window *w);
static void TabsRelease(window *w);
static void TabsPress(window *w, int32_t x, int32_t y);
static void TabsDrag(window *w, int32_t x);
static void TabsLift(window *w, int32_t x, int32_t y);
static void TabsMiddle(window *w, int32_t x, int32_t y);
static void TabsHold(window *w, tab_part_kind kind);
static bool TabsLetGo(window *w, tab_part_kind kind);
#endif
