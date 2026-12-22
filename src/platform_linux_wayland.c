#include <sys/timerfd.h>

#define WAYLAND_LIBRARY     "libwayland-client.so.0"
#define WAYLAND_XKB_LIBRARY "libxkbcommon.so.0"
#define WAYLAND_OUTPUTS     8
#define WAYLAND_TEXT_MAX    64
#define WAYLAND_REPEAT_MAX  8
#define WAYLAND_ROUNDTRIPS  16
#define WAYLAND_SCALE_ONE   120u
#define WAYLAND_WHEEL_STEP  10.0
#define WAYLAND_V120_STEP   120

#define WAYLAND_MARSHAL_DESTROY   1u
#define WAYLAND_SHM_ARGB8888      0u
#define WAYLAND_SHM_XRGB8888      1u
#define WAYLAND_OUTPUT_CURRENT    1u
#define WAYLAND_SEAT_POINTER      1u
#define WAYLAND_SEAT_KEYBOARD     2u
#define WAYLAND_KEY_PRESSED       1u
#define WAYLAND_KEYMAP_XKB_V1     1u
#define WAYLAND_AXIS_VERTICAL     0u
#define WAYLAND_BTN_LEFT          0x110u
#define WAYLAND_BTN_RIGHT         0x111u
#define WAYLAND_BTN_MIDDLE        0x112u
#define WAYLAND_DECORATION_SERVER 2u

#define WAYLAND_OP_DISPLAY_GET_REGISTRY      1
#define WAYLAND_OP_REGISTRY_BIND             0
#define WAYLAND_OP_COMPOSITOR_CREATE_SURFACE 0
#define WAYLAND_OP_SURFACE_DESTROY           0
#define WAYLAND_OP_SURFACE_ATTACH            1
#define WAYLAND_OP_SURFACE_DAMAGE            2
#define WAYLAND_OP_SURFACE_COMMIT            6
#define WAYLAND_OP_SURFACE_SET_BUFFER_SCALE  8
#define WAYLAND_OP_SURFACE_DAMAGE_BUFFER     9
#define WAYLAND_OP_SHM_CREATE_POOL           0
#define WAYLAND_OP_SHM_POOL_CREATE_BUFFER    0
#define WAYLAND_OP_SHM_POOL_DESTROY          1
#define WAYLAND_OP_BUFFER_DESTROY            0
#define WAYLAND_OP_SEAT_GET_POINTER          0
#define WAYLAND_OP_SEAT_GET_KEYBOARD         1
#define WAYLAND_OP_WM_BASE_GET_XDG_SURFACE   2
#define WAYLAND_OP_WM_BASE_PONG              3
#define WAYLAND_OP_XDG_SURFACE_DESTROY       0
#define WAYLAND_OP_XDG_SURFACE_GET_TOPLEVEL  1
#define WAYLAND_OP_XDG_SURFACE_ACK           4
#define WAYLAND_OP_TOPLEVEL_DESTROY          0
#define WAYLAND_OP_TOPLEVEL_SET_TITLE        2
#define WAYLAND_OP_TOPLEVEL_SET_APP_ID       3
#define WAYLAND_OP_FRACTIONAL_GET            1
#define WAYLAND_OP_FRACTIONAL_DESTROY        0
#define WAYLAND_OP_VIEWPORTER_GET            1
#define WAYLAND_OP_VIEWPORT_DESTROY          0
#define WAYLAND_OP_VIEWPORT_SET_DESTINATION  2
#define WAYLAND_OP_DECORATION_GET            1
#define WAYLAND_OP_DECORATION_DESTROY        0
#define WAYLAND_OP_DECORATION_SET_MODE       1
#define WAYLAND_OP_CURSOR_GET_POINTER        1
#define WAYLAND_OP_CURSOR_SET_SHAPE          1
#define WAYLAND_OP_CLIP_CREATE_SOURCE        0
#define WAYLAND_OP_CLIP_GET_DEVICE           1
#define WAYLAND_OP_SOURCE_OFFER              0
#define WAYLAND_OP_SOURCE_DESTROY            1
#define WAYLAND_OP_ALPHA_GET                 1
#define WAYLAND_OP_ALPHA_DESTROY             0
#define WAYLAND_OP_ALPHA_SET_MULTIPLIER      1
#define WAYLAND_CLIP_WAIT_MS                 2000

#define WAYLAND_XKB_STATE_EFFECTIVE 8
#define WAYLAND_COMPOSE_ACCEPTED    1
#define WAYLAND_COMPOSE_COMPOSING   1
#define WAYLAND_COMPOSE_COMPOSED    2
#define WAYLAND_COMPOSE_CANCELLED   3

#define WAYLAND_API(X)                                                                                         \
    X(wl_display_connect, wl_display *, (const char *))                                                        \
    X(wl_display_disconnect, void, (wl_display *))                                                             \
    X(wl_display_get_fd, int, (wl_display *))                                                                  \
    X(wl_display_roundtrip, int, (wl_display *))                                                               \
    X(wl_display_dispatch_pending, int, (wl_display *))                                                        \
    X(wl_display_prepare_read, int, (wl_display *))                                                            \
    X(wl_display_cancel_read, void, (wl_display *))                                                            \
    X(wl_display_read_events, int, (wl_display *))                                                             \
    X(wl_display_flush, int, (wl_display *))                                                                   \
    X(wl_proxy_marshal_array_flags, wl_proxy *,                                                                \
      (wl_proxy *, uint32_t, const wayland_interface *, uint32_t, uint32_t, wayland_argument *))               \
    X(wl_proxy_add_listener, int, (wl_proxy *, void (**)(void), void *))                                       \
    X(wl_proxy_get_version, uint32_t, (wl_proxy *))                                                            \
    X(wl_proxy_destroy, void, (wl_proxy *))

#define WAYLAND_XKB_API(X)                                                                                     \
    X(xkb_context_new, xkb_context *, (int))                                                                   \
    X(xkb_context_unref, void, (xkb_context *))                                                                \
    X(xkb_keymap_new_from_string, xkb_keymap *, (xkb_context *, const char *, int, int))                       \
    X(xkb_keymap_unref, void, (xkb_keymap *))                                                                  \
    X(xkb_keymap_key_repeats, int, (xkb_keymap *, uint32_t))                                                   \
    X(xkb_state_new, xkb_state *, (xkb_keymap *))                                                              \
    X(xkb_state_unref, void, (xkb_state *))                                                                    \
    X(xkb_state_update_mask, int, (xkb_state *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t))   \
    X(xkb_state_key_get_utf8, int, (xkb_state *, uint32_t, char *, size_t))                                    \
    X(xkb_state_key_get_one_sym, uint32_t, (xkb_state *, uint32_t))                                            \
    X(xkb_state_mod_name_is_active, int, (xkb_state *, const char *, int))                                     \
    X(xkb_compose_table_new_from_locale, xkb_compose_table *, (xkb_context *, const char *, int))              \
    X(xkb_compose_table_unref, void, (xkb_compose_table *))                                                    \
    X(xkb_compose_state_new, xkb_compose_state *, (xkb_compose_table *, int))                                  \
    X(xkb_compose_state_unref, void, (xkb_compose_state *))                                                    \
    X(xkb_compose_state_feed, int, (xkb_compose_state *, uint32_t))                                            \
    X(xkb_compose_state_get_status, int, (xkb_compose_state *))                                                \
    X(xkb_compose_state_get_utf8, int, (xkb_compose_state *, char *, size_t))                                  \
    X(xkb_compose_state_reset, void, (xkb_compose_state *))

/* libwayland-client's ABI, declared here so building needs no Wayland
 * headers; the library itself is loaded at run time. */
typedef struct wl_display wl_display;
typedef struct wl_proxy wl_proxy;
typedef struct wl_object wl_object;
typedef int32_t wl_fixed;
typedef struct wayland_interface wayland_interface;

typedef struct {
    const char               *name;
    const char               *signature;
    const wayland_interface **types;
} wayland_message;

struct wayland_interface {
    const char            *name;
    int                    version;
    int                    method_count;
    const wayland_message *methods;
    int                    event_count;
    const wayland_message *events;
};

typedef struct {
    size_t size;
    size_t alloc;
    void  *data;
} wayland_array;

typedef union {
    int32_t        i;
    uint32_t       u;
    wl_fixed       f;
    const char    *s;
    wl_object     *o;
    uint32_t       n;
    wayland_array *a;
    int32_t        h;
} wayland_argument;

typedef struct xkb_context xkb_context;
typedef struct xkb_keymap xkb_keymap;
typedef struct xkb_state xkb_state;
typedef struct xkb_compose_table xkb_compose_table;
typedef struct xkb_compose_state xkb_compose_state;

typedef struct {
#define X(name, ret, args) ret(*name) args;
    WAYLAND_API(X)
#undef X
} wayland_api;

typedef struct {
#define X(name, ret, args) ret(*name) args;
    WAYLAND_XKB_API(X)
#undef X
} wayland_xkb_api;

typedef struct {
    wl_proxy *proxy;
    uint32_t  name;
    int32_t   scale;
    int32_t   refresh_mhz;
} wayland_output;

typedef struct {
    linux_queue q;
    wl_proxy   *surface;
    wl_proxy   *xdg_surface;
    wl_proxy   *toplevel;
    wl_proxy   *decoration;
    wl_proxy   *viewport;
    wl_proxy   *fractional;
    wl_proxy   *alpha;
    wl_proxy   *buffers[2]; /* over the same memory: opaque, translucent */
    wl_proxy   *output;
    uint8_t    *shm;
    size_t      shm_len;
    uint32_t    logical_w;
    uint32_t    logical_h;
    uint32_t    pending_w;
    uint32_t    pending_h;
    uint32_t    attached_w;
    uint32_t    attached_h;
    uint32_t    frac_120;
    int32_t     int_scale;
    bool        preferred;
    bool        configured;
    uint8_t     opacity;
} wayland_window;

/* The clipboard or the primary selection. Its source lives while this
   process owns it. */
typedef struct {
    wl_proxy   *manager;
    wl_proxy   *device;
    wl_proxy   *source;
    wl_proxy   *offer;
    wl_proxy   *fresh;
    const char *mime;
    const char *fresh_mime;
} wayland_clip;

typedef struct {
    wl_display        *display;
    wl_proxy          *registry;
    wl_proxy          *compositor;
    wl_proxy          *shm;
    wl_proxy          *seat;
    wl_proxy          *wm;
    wl_proxy          *decorations;
    wl_proxy          *fractional;
    wl_proxy          *viewporter;
    wl_proxy          *cursors;
    wl_proxy          *cursor;
    wl_proxy          *alphas;
    wayland_clip       clips[2];
    uint32_t           serial;
    uint32_t           enter_serial;
    cursor_shape       shape;
    wl_proxy          *pointer;
    wl_proxy          *keyboard;
    wayland_output     outputs[WAYLAND_OUTPUTS];
    window            *win;
    bool               dead;
    bool               hover;
    double             pointer_x;
    double             pointer_y;
    double             axis;
    double             axis_acc;
    int32_t            axis_v120;
    int32_t            axis_v120_acc;
    int32_t            axis_discrete;
    bool               axis_saw_v120;
    bool               axis_saw_discrete;
    int                timer_fd;
    int32_t            repeat_rate;
    int32_t            repeat_delay;
    uint32_t           repeat_key;
    xkb_context       *xkb;
    xkb_keymap        *keymap;
    xkb_state         *state;
    xkb_compose_table *compose_table;
    xkb_compose_state *compose;
} wayland_state;

static wayland_api wl;
static wayland_xkb_api xkb;
static void *wayland_lib;
static void *wayland_xkb_lib;
static wayland_state wayland = { .timer_fd = -1 };

static const wayland_interface *wayland_registry_iface;
static const wayland_interface *wayland_compositor_iface;
static const wayland_interface *wayland_shm_iface;
static const wayland_interface *wayland_shm_pool_iface;
static const wayland_interface *wayland_buffer_iface;
static const wayland_interface *wayland_keyboard_iface;
static const wayland_interface *wayland_data_manager_iface;
static const wayland_interface *wayland_data_device_iface;
static const wayland_interface *wayland_data_source_iface;

/* Copies of the core interfaces the protocol tables below point at. */
static wayland_interface wayland_surface_iface;
static wayland_interface wayland_seat_iface;
static wayland_interface wayland_output_iface;
static wayland_interface wayland_pointer_iface;

/* Protocol tables, as wayland-scanner writes them for xdg-shell,
 * xdg-decoration, fractional-scale, viewporter, cursor-shape,
 * primary-selection and alpha-modifier. */
static const wayland_interface wayland_xdg_wm_base_iface;
static const wayland_interface wayland_xdg_positioner_iface;
static const wayland_interface wayland_xdg_surface_iface;
static const wayland_interface wayland_xdg_toplevel_iface;
static const wayland_interface wayland_xdg_popup_iface;
static const wayland_interface wayland_decoration_manager_iface;
static const wayland_interface wayland_decoration_iface;
static const wayland_interface wayland_fractional_manager_iface;
static const wayland_interface wayland_fractional_iface;
static const wayland_interface wayland_viewporter_iface;
static const wayland_interface wayland_viewport_iface;
static const wayland_interface wayland_cursor_manager_iface;
static const wayland_interface wayland_cursor_device_iface;
static const wayland_interface wayland_primary_manager_iface;
static const wayland_interface wayland_primary_device_iface;
static const wayland_interface wayland_primary_offer_iface;
static const wayland_interface wayland_primary_source_iface;
static const wayland_interface wayland_alpha_manager_iface;
static const wayland_interface wayland_alpha_iface;

static const wayland_interface *wayland_xdg_types[] = {
    NULL,
    NULL,
    NULL,
    NULL,
    &wayland_xdg_positioner_iface,
    &wayland_xdg_surface_iface,
    &wayland_surface_iface,
    &wayland_xdg_toplevel_iface,
    &wayland_xdg_popup_iface,
    &wayland_xdg_surface_iface,
    &wayland_xdg_positioner_iface,
    &wayland_xdg_toplevel_iface,
    &wayland_seat_iface,
    NULL,
    NULL,
    NULL,
    &wayland_seat_iface,
    NULL,
    &wayland_seat_iface,
    NULL,
    NULL,
    &wayland_output_iface,
    &wayland_seat_iface,
    NULL,
    &wayland_xdg_positioner_iface,
    NULL,
};

static const wayland_message wayland_xdg_wm_base_requests[] = {
    { "destroy", "", wayland_xdg_types + 0 },
    { "create_positioner", "n", wayland_xdg_types + 4 },
    { "get_xdg_surface", "no", wayland_xdg_types + 5 },
    { "pong", "u", wayland_xdg_types + 0 },
};

static const wayland_message wayland_xdg_wm_base_events[] = {
    { "ping", "u", wayland_xdg_types + 0 },
};

static const wayland_interface wayland_xdg_wm_base_iface = {
    "xdg_wm_base", 6, 4, wayland_xdg_wm_base_requests, 1, wayland_xdg_wm_base_events,
};

static const wayland_message wayland_xdg_positioner_requests[] = {
    { "destroy", "", wayland_xdg_types + 0 },
    { "set_size", "ii", wayland_xdg_types + 0 },
    { "set_anchor_rect", "iiii", wayland_xdg_types + 0 },
    { "set_anchor", "u", wayland_xdg_types + 0 },
    { "set_gravity", "u", wayland_xdg_types + 0 },
    { "set_constraint_adjustment", "u", wayland_xdg_types + 0 },
    { "set_offset", "ii", wayland_xdg_types + 0 },
    { "set_reactive", "3", wayland_xdg_types + 0 },
    { "set_parent_size", "3ii", wayland_xdg_types + 0 },
    { "set_parent_configure", "3u", wayland_xdg_types + 0 },
};

static const wayland_interface wayland_xdg_positioner_iface = {
    "xdg_positioner", 6, 10, wayland_xdg_positioner_requests, 0, NULL,
};

static const wayland_message wayland_xdg_surface_requests[] = {
    { "destroy", "", wayland_xdg_types + 0 },
    { "get_toplevel", "n", wayland_xdg_types + 7 },
    { "get_popup", "n?oo", wayland_xdg_types + 8 },
    { "set_window_geometry", "iiii", wayland_xdg_types + 0 },
    { "ack_configure", "u", wayland_xdg_types + 0 },
};

static const wayland_message wayland_xdg_surface_events[] = {
    { "configure", "u", wayland_xdg_types + 0 },
};

static const wayland_interface wayland_xdg_surface_iface = {
    "xdg_surface", 6, 5, wayland_xdg_surface_requests, 1, wayland_xdg_surface_events,
};

static const wayland_message wayland_xdg_toplevel_requests[] = {
    { "destroy", "", wayland_xdg_types + 0 },
    { "set_parent", "?o", wayland_xdg_types + 11 },
    { "set_title", "s", wayland_xdg_types + 0 },
    { "set_app_id", "s", wayland_xdg_types + 0 },
    { "show_window_menu", "ouii", wayland_xdg_types + 12 },
    { "move", "ou", wayland_xdg_types + 16 },
    { "resize", "ouu", wayland_xdg_types + 18 },
    { "set_max_size", "ii", wayland_xdg_types + 0 },
    { "set_min_size", "ii", wayland_xdg_types + 0 },
    { "set_maximized", "", wayland_xdg_types + 0 },
    { "unset_maximized", "", wayland_xdg_types + 0 },
    { "set_fullscreen", "?o", wayland_xdg_types + 21 },
    { "unset_fullscreen", "", wayland_xdg_types + 0 },
    { "set_minimized", "", wayland_xdg_types + 0 },
};

static const wayland_message wayland_xdg_toplevel_events[] = {
    { "configure", "iia", wayland_xdg_types + 0 },
    { "close", "", wayland_xdg_types + 0 },
    { "configure_bounds", "4ii", wayland_xdg_types + 0 },
    { "wm_capabilities", "5a", wayland_xdg_types + 0 },
};

static const wayland_interface wayland_xdg_toplevel_iface = {
    "xdg_toplevel", 6, 14, wayland_xdg_toplevel_requests, 4, wayland_xdg_toplevel_events,
};

static const wayland_message wayland_xdg_popup_requests[] = {
    { "destroy", "", wayland_xdg_types + 0 },
    { "grab", "ou", wayland_xdg_types + 22 },
    { "reposition", "3ou", wayland_xdg_types + 24 },
};

static const wayland_message wayland_xdg_popup_events[] = {
    { "configure", "iiii", wayland_xdg_types + 0 },
    { "popup_done", "", wayland_xdg_types + 0 },
    { "repositioned", "3u", wayland_xdg_types + 0 },
};

static const wayland_interface wayland_xdg_popup_iface = {
    "xdg_popup", 6, 3, wayland_xdg_popup_requests, 3, wayland_xdg_popup_events,
};

static const wayland_interface *wayland_decoration_types[] = {
    NULL,
    &wayland_decoration_iface,
    &wayland_xdg_toplevel_iface,
};

static const wayland_message wayland_decoration_manager_requests[] = {
    { "destroy", "", wayland_decoration_types + 0 },
    { "get_toplevel_decoration", "no", wayland_decoration_types + 1 },
};

static const wayland_interface wayland_decoration_manager_iface = {
    "zxdg_decoration_manager_v1", 1, 2, wayland_decoration_manager_requests, 0, NULL,
};

static const wayland_message wayland_decoration_requests[] = {
    { "destroy", "", wayland_decoration_types + 0 },
    { "set_mode", "u", wayland_decoration_types + 0 },
    { "unset_mode", "", wayland_decoration_types + 0 },
};

static const wayland_message wayland_decoration_events[] = {
    { "configure", "u", wayland_decoration_types + 0 },
};

static const wayland_interface wayland_decoration_iface = {
    "zxdg_toplevel_decoration_v1", 1, 3, wayland_decoration_requests, 1, wayland_decoration_events,
};

static const wayland_interface *wayland_fractional_types[] = {
    NULL,
    &wayland_fractional_iface,
    &wayland_surface_iface,
};

static const wayland_message wayland_fractional_manager_requests[] = {
    { "destroy", "", wayland_fractional_types + 0 },
    { "get_fractional_scale", "no", wayland_fractional_types + 1 },
};

static const wayland_interface wayland_fractional_manager_iface = {
    "wp_fractional_scale_manager_v1", 1, 2, wayland_fractional_manager_requests, 0, NULL,
};

static const wayland_message wayland_fractional_requests[] = {
    { "destroy", "", wayland_fractional_types + 0 },
};

static const wayland_message wayland_fractional_events[] = {
    { "preferred_scale", "u", wayland_fractional_types + 0 },
};

static const wayland_interface wayland_fractional_iface = {
    "wp_fractional_scale_v1", 1, 1, wayland_fractional_requests, 1, wayland_fractional_events,
};

static const wayland_interface *wayland_viewporter_types[] = {
    NULL,
    &wayland_viewport_iface,
    &wayland_surface_iface,
};

static const wayland_message wayland_viewporter_requests[] = {
    { "destroy", "", wayland_viewporter_types + 0 },
    { "get_viewport", "no", wayland_viewporter_types + 1 },
};

static const wayland_interface wayland_viewporter_iface = {
    "wp_viewporter", 1, 2, wayland_viewporter_requests, 0, NULL,
};

static const wayland_message wayland_viewport_requests[] = {
    { "destroy", "", wayland_viewporter_types + 0 },
    { "set_source", "ffff", wayland_viewporter_types + 0 },
    { "set_destination", "ii", wayland_viewporter_types + 0 },
};

static const wayland_interface wayland_viewport_iface = {
    "wp_viewport", 1, 3, wayland_viewport_requests, 0, NULL,
};

static const wayland_interface *wayland_cursor_types[] = {
    NULL,
    NULL,
    &wayland_cursor_device_iface,
    &wayland_pointer_iface,
    &wayland_cursor_device_iface,
    NULL,
};

static const wayland_message wayland_cursor_manager_requests[] = {
    { "destroy", "", wayland_cursor_types + 0 },
    { "get_pointer", "no", wayland_cursor_types + 2 },
    { "get_tablet_tool_v2", "no", wayland_cursor_types + 4 },
};

static const wayland_interface wayland_cursor_manager_iface = {
    "wp_cursor_shape_manager_v1", 1, 3, wayland_cursor_manager_requests, 0, NULL,
};

static const wayland_message wayland_cursor_device_requests[] = {
    { "destroy", "", wayland_cursor_types + 0 },
    { "set_shape", "uu", wayland_cursor_types + 0 },
};

static const wayland_interface wayland_cursor_device_iface = {
    "wp_cursor_shape_device_v1", 1, 2, wayland_cursor_device_requests, 0, NULL,
};

static const wayland_interface *wayland_primary_types[] = {
    NULL,
    NULL,
    &wayland_primary_source_iface,
    &wayland_primary_device_iface,
    &wayland_seat_iface,
    &wayland_primary_source_iface,
    NULL,
    &wayland_primary_offer_iface,
    &wayland_primary_offer_iface,
};

static const wayland_message wayland_primary_manager_requests[] = {
    { "create_source", "n", wayland_primary_types + 2 },
    { "get_device", "no", wayland_primary_types + 3 },
    { "destroy", "", wayland_primary_types + 0 },
};

static const wayland_interface wayland_primary_manager_iface = {
    "zwp_primary_selection_device_manager_v1", 1, 3, wayland_primary_manager_requests, 0, NULL,
};

static const wayland_message wayland_primary_device_requests[] = {
    { "set_selection", "?ou", wayland_primary_types + 5 },
    { "destroy", "", wayland_primary_types + 0 },
};

static const wayland_message wayland_primary_device_events[] = {
    { "data_offer", "n", wayland_primary_types + 7 },
    { "selection", "?o", wayland_primary_types + 8 },
};

static const wayland_interface wayland_primary_device_iface = {
    "zwp_primary_selection_device_v1", 1, 2, wayland_primary_device_requests, 2, wayland_primary_device_events,
};

static const wayland_message wayland_primary_offer_requests[] = {
    { "receive", "sh", wayland_primary_types + 0 },
    { "destroy", "", wayland_primary_types + 0 },
};

static const wayland_message wayland_primary_offer_events[] = {
    { "offer", "s", wayland_primary_types + 0 },
};

static const wayland_interface wayland_primary_offer_iface = {
    "zwp_primary_selection_offer_v1", 1, 2, wayland_primary_offer_requests, 1, wayland_primary_offer_events,
};

static const wayland_message wayland_primary_source_requests[] = {
    { "offer", "s", wayland_primary_types + 0 },
    { "destroy", "", wayland_primary_types + 0 },
};

static const wayland_message wayland_primary_source_events[] = {
    { "send", "sh", wayland_primary_types + 0 },
    { "cancelled", "", wayland_primary_types + 0 },
};

static const wayland_interface wayland_primary_source_iface = {
    "zwp_primary_selection_source_v1", 1, 2, wayland_primary_source_requests, 2, wayland_primary_source_events,
};

static const wayland_interface *wayland_alpha_types[] = {
    NULL,
    &wayland_alpha_iface,
    &wayland_surface_iface,
};

static const wayland_message wayland_alpha_manager_requests[] = {
    { "destroy", "", wayland_alpha_types + 0 },
    { "get_surface", "no", wayland_alpha_types + 1 },
};

static const wayland_interface wayland_alpha_manager_iface = {
    "wp_alpha_modifier_v1", 1, 2, wayland_alpha_manager_requests, 0, NULL,
};

static const wayland_message wayland_alpha_requests[] = {
    { "destroy", "", wayland_alpha_types + 0 },
    { "set_multiplier", "u", wayland_alpha_types + 0 },
};

static const wayland_interface wayland_alpha_iface = {
    "wp_alpha_modifier_surface_v1", 1, 2, wayland_alpha_requests, 0, NULL,
};

static wl_proxy *
WaylandRequest(void *proxy, uint32_t op, const wayland_interface *iface, uint32_t flags, wayland_argument *args)
{
    wayland_argument none[1] = { { 0 } };

    if (!proxy) {
        return NULL;
    }
    return wl.wl_proxy_marshal_array_flags(proxy, op, iface, wl.wl_proxy_get_version(proxy), flags, args ? args : none);
}

static void
WaylandDestroy(wl_proxy **proxy, uint32_t op)
{
    if (*proxy) {
        WaylandRequest(*proxy, op, NULL, WAYLAND_MARSHAL_DESTROY, NULL);
        *proxy = NULL;
    }
}

static void
WaylandListen(wl_proxy *proxy, const void *listener, void *data)
{
    if (proxy) {
        wl.wl_proxy_add_listener(proxy, (void (**)(void))(uintptr_t)listener, data);
    }
}

static bool
WaylandCopyIface(const char *name, wayland_interface *dst)
{
    const wayland_interface *src = dlsym(wayland_lib, name);

    if (src) {
        *dst = *src;
    }
    return src != NULL;
}

static bool
WaylandLoad(void)
{
    if (wayland_lib) {
        return true;
    }
    wayland_lib = dlopen(WAYLAND_LIBRARY, RTLD_LAZY | RTLD_LOCAL);
    if (!wayland_lib) {
        return false;
    }
#define X(name, ret, args) *(void **)&wl.name = dlsym(wayland_lib, #name);
    WAYLAND_API(X)
#undef X
    wayland_registry_iface = dlsym(wayland_lib, "wl_registry_interface");
    wayland_compositor_iface = dlsym(wayland_lib, "wl_compositor_interface");
    wayland_shm_iface = dlsym(wayland_lib, "wl_shm_interface");
    wayland_shm_pool_iface = dlsym(wayland_lib, "wl_shm_pool_interface");
    wayland_buffer_iface = dlsym(wayland_lib, "wl_buffer_interface");
    wayland_keyboard_iface = dlsym(wayland_lib, "wl_keyboard_interface");
    wayland_data_manager_iface = dlsym(wayland_lib, "wl_data_device_manager_interface");
    wayland_data_device_iface = dlsym(wayland_lib, "wl_data_device_interface");
    wayland_data_source_iface = dlsym(wayland_lib, "wl_data_source_interface");
#define X(name, ret, args) || !wl.name
    if (0 WAYLAND_API(X) || !wayland_registry_iface || !wayland_compositor_iface || !wayland_shm_iface ||
        !wayland_shm_pool_iface || !wayland_buffer_iface || !wayland_keyboard_iface ||
        !wayland_data_manager_iface || !wayland_data_device_iface || !wayland_data_source_iface ||
        !WaylandCopyIface("wl_surface_interface", &wayland_surface_iface) ||
        !WaylandCopyIface("wl_seat_interface", &wayland_seat_iface) ||
        !WaylandCopyIface("wl_output_interface", &wayland_output_iface) ||
        !WaylandCopyIface("wl_pointer_interface", &wayland_pointer_iface)) {
        dlclose(wayland_lib);
        wayland_lib = NULL;
        return false;
    }
#undef X
    wayland_xkb_lib = dlopen(WAYLAND_XKB_LIBRARY, RTLD_LAZY | RTLD_LOCAL);
    if (wayland_xkb_lib) {
#define X(name, ret, args) *(void **)&xkb.name = dlsym(wayland_xkb_lib, #name);
        WAYLAND_XKB_API(X)
#undef X
#define X(name, ret, args) || !xkb.name
        if (0 WAYLAND_XKB_API(X)) {
            dlclose(wayland_xkb_lib);
            wayland_xkb_lib = NULL;
        }
#undef X
    }
    if (!wayland_xkb_lib) {
        PlatformDiagnosticsReport("%s is missing: no keyboard input", WAYLAND_XKB_LIBRARY);
    }
    return true;
}

static wayland_window *
WaylandWin(void)
{
    return wayland.win ? wayland.win->native : NULL;
}

static void
WaylandPush(event ev)
{
    wayland_window *ww = WaylandWin();

    if (ww) {
        LinuxQueuePush(&ww->q, ev);
    }
}

static void
WaylandPushKind(event_kind kind)
{
    event ev;

    memset(&ev, 0, sizeof ev);
    ev.kind = kind;
    WaylandPush(ev);
}

static void
WaylandFail(void)
{
    if (!wayland.dead) {
        wayland.dead = true;
        WaylandPushKind(EVENT_QUIT);
    }
}

static wayland_output *
WaylandOutput(wl_proxy *proxy)
{
    for (int i = 0; i < WAYLAND_OUTPUTS; i++) {
        if (proxy && wayland.outputs[i].proxy == proxy) {
            return &wayland.outputs[i];
        }
    }
    return NULL;
}

static uint32_t
WaylandScale120(const wayland_window *ww)
{
    if (ww->viewport && ww->frac_120) {
        return ww->frac_120;
    }
    return (uint32_t)(ww->int_scale > 0 ? ww->int_scale : 1) * WAYLAND_SCALE_ONE;
}

static bool
WaylandBuffer(window *w, uint32_t width, uint32_t height)
{
    wayland_window *ww = w->native;
    framebuffer *fb = &w->fb;
    size_t len = (size_t)width * height * sizeof *fb->pixels;
    wl_proxy *pool, *buffers[2];
    uint32_t *pixels;
    uint8_t *shm;
    int fd;

    if (len > INT32_MAX) {
        return false;
    }
    fd = (int)syscall(SYS_memfd_create, "velocitty-wayland", LINUX_MFD_CLOEXEC);
    if (fd < 0) {
        return false;
    }
    if (ftruncate(fd, (off_t)len) < 0 ||
        (shm = mmap(NULL, len, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)) == MAP_FAILED) {
        close(fd);
        return false;
    }
    pool = WaylandRequest(wayland.shm, WAYLAND_OP_SHM_CREATE_POOL, wayland_shm_pool_iface, 0,
                          (wayland_argument[]){ { .o = NULL }, { .h = fd }, { .i = (int32_t)len } });
    close(fd);
    for (int i = 0; i < 2; i++) {
        buffers[i] = WaylandRequest(pool, WAYLAND_OP_SHM_POOL_CREATE_BUFFER, wayland_buffer_iface, 0,
                                    (wayland_argument[]){ { .o = NULL },
                                                          { .i = 0 },
                                                          { .i = (int32_t)width },
                                                          { .i = (int32_t)height },
                                                          { .i = (int32_t)(width * sizeof *fb->pixels) },
                                                          { .u = i ? WAYLAND_SHM_ARGB8888 : WAYLAND_SHM_XRGB8888 } });
    }
    WaylandDestroy(&pool, WAYLAND_OP_SHM_POOL_DESTROY);
    pixels = buffers[0] && buffers[1] ? realloc(fb->pixels, len) : NULL;
    if (!pixels) {
        WaylandDestroy(&buffers[0], WAYLAND_OP_BUFFER_DESTROY);
        WaylandDestroy(&buffers[1], WAYLAND_OP_BUFFER_DESTROY);
        munmap(shm, len);
        return false;
    }
    memset(pixels, 0, len);
    fb->pixels = pixels;
    fb->width = width;
    fb->height = height;
    fb->stride = width;
    WaylandDestroy(&ww->buffers[0], WAYLAND_OP_BUFFER_DESTROY);
    WaylandDestroy(&ww->buffers[1], WAYLAND_OP_BUFFER_DESTROY);
    if (ww->shm) {
        munmap(ww->shm, ww->shm_len);
    }
    ww->buffers[0] = buffers[0];
    ww->buffers[1] = buffers[1];
    ww->shm = shm;
    ww->shm_len = len;
    return true;
}

/* Size the framebuffer for the window's logical size at its scale. */
static void
WaylandFit(window *w, bool announce)
{
    wayland_window *ww = w->native;
    uint32_t s = WaylandScale120(ww);
    uint32_t width = (uint32_t)(((uint64_t)ww->logical_w * s + WAYLAND_SCALE_ONE / 2) / WAYLAND_SCALE_ONE);
    uint32_t height = (uint32_t)(((uint64_t)ww->logical_h * s + WAYLAND_SCALE_ONE / 2) / WAYLAND_SCALE_ONE);
    event ev;

    width = width ? width : 1;
    height = height ? height : 1;
    if ((width == w->fb.width && height == w->fb.height) || !WaylandBuffer(w, width, height) || !announce) {
        return;
    }
    memset(&ev, 0, sizeof ev);
    ev.kind = EVENT_RESIZE;
    LinuxQueuePush(&ww->q, ev);
}

static void
WaylandOutputGeometry(void *data, wl_proxy *o, int32_t x, int32_t y, int32_t pw, int32_t ph, int32_t sub,
                      const char *make, const char *model, int32_t transform)
{
    (void)data, (void)o, (void)x, (void)y, (void)pw, (void)ph, (void)sub, (void)make, (void)model, (void)transform;
}

static void
WaylandOutputMode(void *data, wl_proxy *o, uint32_t flags, int32_t width, int32_t height, int32_t refresh)
{
    wayland_output *out = data;

    (void)o, (void)width, (void)height;
    if ((flags & WAYLAND_OUTPUT_CURRENT) && refresh > 0) {
        out->refresh_mhz = refresh;
    }
}

static void
WaylandOutputDone(void *data, wl_proxy *o)
{
    wayland_window *ww = WaylandWin();
    wayland_output *out = data;

    (void)o;
    if (ww && !ww->preferred && ww->output == out->proxy && out->scale != ww->int_scale) {
        ww->int_scale = out->scale;
        WaylandFit(wayland.win, true);
    }
}

static void
WaylandOutputScale(void *data, wl_proxy *o, int32_t scale)
{
    wayland_output *out = data;

    (void)o;
    out->scale = scale > 0 ? scale : 1;
}

static void
WaylandOutputText(void *data, wl_proxy *o, const char *text)
{
    (void)data, (void)o, (void)text;
}

static const struct {
    void (*geometry)(void *, wl_proxy *, int32_t, int32_t, int32_t, int32_t, int32_t, const char *, const char *, int32_t);
    void (*mode)(void *, wl_proxy *, uint32_t, int32_t, int32_t, int32_t);
    void (*done)(void *, wl_proxy *);
    void (*scale)(void *, wl_proxy *, int32_t);
    void (*name)(void *, wl_proxy *, const char *);
    void (*description)(void *, wl_proxy *, const char *);
} wayland_output_listener = {
    WaylandOutputGeometry, WaylandOutputMode, WaylandOutputDone, WaylandOutputScale, WaylandOutputText, WaylandOutputText,
};

static void
WaylandSurfaceEnter(void *data, wl_proxy *surface, wl_proxy *output)
{
    wayland_window *ww = WaylandWin();
    wayland_output *out = WaylandOutput(output);

    (void)data, (void)surface;
    if (!ww || !out) {
        return;
    }
    ww->output = output;
    if (!ww->preferred && out->scale != ww->int_scale) {
        ww->int_scale = out->scale;
        WaylandFit(wayland.win, true);
    }
}

static void
WaylandSurfaceLeave(void *data, wl_proxy *surface, wl_proxy *output)
{
    wayland_window *ww = WaylandWin();

    (void)data, (void)surface;
    if (ww && ww->output == output) {
        ww->output = NULL;
    }
}

static void
WaylandSurfaceScale(void *data, wl_proxy *surface, int32_t scale)
{
    wayland_window *ww = WaylandWin();

    (void)data, (void)surface;
    if (ww && scale > 0) {
        ww->preferred = true;
        ww->int_scale = scale;
        WaylandFit(wayland.win, true);
    }
}

static void
WaylandSurfaceTransform(void *data, wl_proxy *surface, uint32_t transform)
{
    (void)data, (void)surface, (void)transform;
}

static const struct {
    void (*enter)(void *, wl_proxy *, wl_proxy *);
    void (*leave)(void *, wl_proxy *, wl_proxy *);
    void (*preferred_buffer_scale)(void *, wl_proxy *, int32_t);
    void (*preferred_buffer_transform)(void *, wl_proxy *, uint32_t);
} wayland_surface_listener = {
    WaylandSurfaceEnter, WaylandSurfaceLeave, WaylandSurfaceScale, WaylandSurfaceTransform,
};

static void
WaylandFractionalScale(void *data, wl_proxy *fractional, uint32_t scale)
{
    wayland_window *ww = WaylandWin();

    (void)data, (void)fractional;
    if (ww && scale >= WAYLAND_SCALE_ONE / 4) {
        ww->frac_120 = scale;
        WaylandFit(wayland.win, true);
    }
}

static const struct {
    void (*preferred_scale)(void *, wl_proxy *, uint32_t);
} wayland_fractional_listener = { WaylandFractionalScale };

static void
WaylandWmPing(void *data, wl_proxy *wm, uint32_t serial)
{
    (void)data;
    WaylandRequest(wm, WAYLAND_OP_WM_BASE_PONG, NULL, 0, (wayland_argument[]){ { .u = serial } });
}

static const struct {
    void (*ping)(void *, wl_proxy *, uint32_t);
} wayland_wm_listener = { WaylandWmPing };

static void
WaylandXdgConfigure(void *data, wl_proxy *xdg_surface, uint32_t serial)
{
    wayland_window *ww = WaylandWin();

    (void)data;
    WaylandRequest(xdg_surface, WAYLAND_OP_XDG_SURFACE_ACK, NULL, 0, (wayland_argument[]){ { .u = serial } });
    if (!ww) {
        return;
    }
    if (ww->pending_w && ww->pending_h) {
        ww->logical_w = ww->pending_w;
        ww->logical_h = ww->pending_h;
    }
    ww->pending_w = ww->pending_h = 0;
    ww->configured = true;
    WaylandFit(wayland.win, true);
}

static const struct {
    void (*configure)(void *, wl_proxy *, uint32_t);
} wayland_xdg_surface_listener = { WaylandXdgConfigure };

static void
WaylandToplevelConfigure(void *data, wl_proxy *toplevel, int32_t width, int32_t height, wayland_array *states)
{
    wayland_window *ww = WaylandWin();

    (void)data, (void)toplevel, (void)states;
    if (ww && width > 0 && height > 0) {
        ww->pending_w = (uint32_t)width;
        ww->pending_h = (uint32_t)height;
    }
}

static void
WaylandToplevelClose(void *data, wl_proxy *toplevel)
{
    (void)data, (void)toplevel;
    WaylandPushKind(EVENT_QUIT);
}

static void
WaylandToplevelBounds(void *data, wl_proxy *toplevel, int32_t width, int32_t height)
{
    (void)data, (void)toplevel, (void)width, (void)height;
}

static void
WaylandToplevelCapabilities(void *data, wl_proxy *toplevel, wayland_array *caps)
{
    (void)data, (void)toplevel, (void)caps;
}

static const struct {
    void (*configure)(void *, wl_proxy *, int32_t, int32_t, wayland_array *);
    void (*close)(void *, wl_proxy *);
    void (*configure_bounds)(void *, wl_proxy *, int32_t, int32_t);
    void (*wm_capabilities)(void *, wl_proxy *, wayland_array *);
} wayland_toplevel_listener = {
    WaylandToplevelConfigure, WaylandToplevelClose, WaylandToplevelBounds, WaylandToplevelCapabilities,
};

static key_mod
WaylandMods(void)
{
    key_mod m = { 0 };

    if (wayland.state) {
        m.shift = xkb.xkb_state_mod_name_is_active(wayland.state, "Shift", WAYLAND_XKB_STATE_EFFECTIVE) > 0;
        m.ctrl = xkb.xkb_state_mod_name_is_active(wayland.state, "Control", WAYLAND_XKB_STATE_EFFECTIVE) > 0;
        m.alt = xkb.xkb_state_mod_name_is_active(wayland.state, "Mod1", WAYLAND_XKB_STATE_EFFECTIVE) > 0;
        m.super = xkb.xkb_state_mod_name_is_active(wayland.state, "Mod4", WAYLAND_XKB_STATE_EFFECTIVE) > 0;
    }
    return m;
}

/* Surface coordinates to framebuffer pixels. */
static void
WaylandPoint(double sx, double sy, int32_t *x, int32_t *y)
{
    wayland_window *ww = WaylandWin();
    double fx = ww && ww->logical_w ? (double)wayland.win->fb.width / ww->logical_w : 1.0;
    double fy = ww && ww->logical_h ? (double)wayland.win->fb.height / ww->logical_h : 1.0;

    *x = (int32_t)(sx * fx);
    *y = (int32_t)(sy * fy);
}

static void
WaylandApplyShape(void)
{
    /* wp_cursor_shape_device_v1.shape */
    static const uint32_t shapes[] = {
        [CURSOR_SHAPE_DEFAULT] = 9, [CURSOR_SHAPE_TEXT] = 9,      [CURSOR_SHAPE_HAND] = 4, [CURSOR_SHAPE_WAIT] = 6,
        [CURSOR_SHAPE_CROSSHAIR] = 8, [CURSOR_SHAPE_NOT_ALLOWED] = 15, [CURSOR_SHAPE_HELP] = 3,
    };

    if (wayland.hover && wayland.cursor) {
        WaylandRequest(wayland.cursor, WAYLAND_OP_CURSOR_SET_SHAPE, NULL, 0,
                       (wayland_argument[]){ { .u = wayland.enter_serial }, { .u = shapes[wayland.shape] } });
    }
}

static void
WaylandPointerEnter(void *data, wl_proxy *pointer, uint32_t serial, wl_proxy *surface, wl_fixed x, wl_fixed y)
{
    wayland_window *ww = WaylandWin();

    (void)data, (void)pointer;
    wayland.hover = ww && ww->surface == surface;
    wayland.pointer_x = x / 256.0;
    wayland.pointer_y = y / 256.0;
    wayland.enter_serial = serial;
    WaylandApplyShape();
}

static void
WaylandPointerLeave(void *data, wl_proxy *pointer, uint32_t serial, wl_proxy *surface)
{
    (void)data, (void)pointer, (void)serial, (void)surface;
    wayland.hover = false;
}

static void
WaylandPointerMotion(void *data, wl_proxy *pointer, uint32_t time, wl_fixed x, wl_fixed y)
{
    wayland_window *ww = WaylandWin();
    event ev;

    (void)data, (void)pointer, (void)time;
    wayland.pointer_x = x / 256.0;
    wayland.pointer_y = y / 256.0;
    if (!ww || !wayland.hover) {
        return;
    }
    memset(&ev, 0, sizeof ev);
    ev.kind = EVENT_MOUSE_MOVE;
    ev.mouse = (mouse_input){ MOUSE_BUTTON_NONE, 0, 0, WaylandMods(), (uint32_t)(PlatformTime() / 1000000) };
    WaylandPoint(wayland.pointer_x, wayland.pointer_y, &ev.mouse.x, &ev.mouse.y);
    if (ww->q.len && ww->q.e[(ww->q.head + ww->q.len - 1) % LINUX_QUEUE].kind == EVENT_MOUSE_MOVE) {
        ww->q.e[(ww->q.head + ww->q.len - 1) % LINUX_QUEUE] = ev;
    } else {
        LinuxQueuePush(&ww->q, ev);
    }
}

static void
WaylandPointerButton(void *data, wl_proxy *pointer, uint32_t serial, uint32_t time, uint32_t button, uint32_t state)
{
    event ev;

    (void)data, (void)pointer, (void)time;
    wayland.serial = serial;
    if (!wayland.hover || button < WAYLAND_BTN_LEFT || button > WAYLAND_BTN_MIDDLE) {
        return;
    }
    memset(&ev, 0, sizeof ev);
    ev.kind = state ? EVENT_MOUSE_DOWN : EVENT_MOUSE_UP;
    ev.mouse = (mouse_input){ button == WAYLAND_BTN_RIGHT    ? MOUSE_BUTTON_RIGHT
                              : button == WAYLAND_BTN_MIDDLE ? MOUSE_BUTTON_MIDDLE
                                                             : MOUSE_BUTTON_LEFT,
                              0, 0, WaylandMods(), (uint32_t)(PlatformTime() / 1000000) };
    WaylandPoint(wayland.pointer_x, wayland.pointer_y, &ev.mouse.x, &ev.mouse.y);
    WaylandPush(ev);
}

static void
WaylandWheel(int steps)
{
    event ev;

    if (!wayland.hover) {
        return;
    }
    memset(&ev, 0, sizeof ev);
    ev.kind = EVENT_MOUSE_WHEEL;
    ev.wheel = (mouse_wheel){ steps < 0, 0, 0, WaylandMods(), 1, 1 };
    WaylandPoint(wayland.pointer_x, wayland.pointer_y, &ev.wheel.x, &ev.wheel.y);
    for (int i = steps < 0 ? -steps : steps; i > 0; i--) {
        WaylandPush(ev);
    }
}

/* One pointer frame's vertical scroll, in wheel detents: high-resolution
 * v120 steps, else discrete steps, else continuous motion. */
static void
WaylandPointerFrame(void *data, wl_proxy *pointer)
{
    int steps = 0;

    (void)data, (void)pointer;
    if (wayland.axis_saw_v120 || wayland.axis_saw_discrete) {
        wayland.axis_v120_acc += wayland.axis_saw_v120 ? wayland.axis_v120 : wayland.axis_discrete * WAYLAND_V120_STEP;
        steps = wayland.axis_v120_acc / WAYLAND_V120_STEP;
        wayland.axis_v120_acc -= steps * WAYLAND_V120_STEP;
    } else if (wayland.axis != 0.0) {
        wayland.axis_acc += wayland.axis;
        steps = (int)(wayland.axis_acc / WAYLAND_WHEEL_STEP);
        wayland.axis_acc -= steps * WAYLAND_WHEEL_STEP;
    }
    WaylandWheel(steps);
    wayland.axis = 0.0;
    wayland.axis_v120 = 0;
    wayland.axis_discrete = 0;
    wayland.axis_saw_v120 = false;
    wayland.axis_saw_discrete = false;
}

static void
WaylandPointerAxis(void *data, wl_proxy *pointer, uint32_t time, uint32_t axis, wl_fixed value)
{
    (void)data, (void)time;
    if (axis != WAYLAND_AXIS_VERTICAL) {
        return;
    }
    wayland.axis += value / 256.0;
    if (wl.wl_proxy_get_version(pointer) < 5) {
        WaylandPointerFrame(NULL, pointer);
    }
}

static void
WaylandPointerAxisSource(void *data, wl_proxy *pointer, uint32_t source)
{
    (void)data, (void)pointer, (void)source;
}

static void
WaylandPointerAxisStop(void *data, wl_proxy *pointer, uint32_t time, uint32_t axis)
{
    (void)data, (void)pointer, (void)time;
    if (axis == WAYLAND_AXIS_VERTICAL) {
        wayland.axis_acc = 0.0;
        wayland.axis_v120_acc = 0;
    }
}

static void
WaylandPointerAxisDiscrete(void *data, wl_proxy *pointer, uint32_t axis, int32_t discrete)
{
    (void)data, (void)pointer;
    if (axis == WAYLAND_AXIS_VERTICAL) {
        wayland.axis_saw_discrete = true;
        wayland.axis_discrete += discrete;
    }
}

static void
WaylandPointerAxisValue120(void *data, wl_proxy *pointer, uint32_t axis, int32_t value120)
{
    (void)data, (void)pointer;
    if (axis == WAYLAND_AXIS_VERTICAL) {
        wayland.axis_saw_v120 = true;
        wayland.axis_v120 += value120;
    }
}

static void
WaylandPointerAxisDirection(void *data, wl_proxy *pointer, uint32_t axis, uint32_t direction)
{
    (void)data, (void)pointer, (void)axis, (void)direction;
}

static const struct {
    void (*enter)(void *, wl_proxy *, uint32_t, wl_proxy *, wl_fixed, wl_fixed);
    void (*leave)(void *, wl_proxy *, uint32_t, wl_proxy *);
    void (*motion)(void *, wl_proxy *, uint32_t, wl_fixed, wl_fixed);
    void (*button)(void *, wl_proxy *, uint32_t, uint32_t, uint32_t, uint32_t);
    void (*axis)(void *, wl_proxy *, uint32_t, uint32_t, wl_fixed);
    void (*frame)(void *, wl_proxy *);
    void (*axis_source)(void *, wl_proxy *, uint32_t);
    void (*axis_stop)(void *, wl_proxy *, uint32_t, uint32_t);
    void (*axis_discrete)(void *, wl_proxy *, uint32_t, int32_t);
    void (*axis_value120)(void *, wl_proxy *, uint32_t, int32_t);
    void (*axis_relative_direction)(void *, wl_proxy *, uint32_t, uint32_t);
} wayland_pointer_listener = {
    WaylandPointerEnter,      WaylandPointerLeave,        WaylandPointerMotion,       WaylandPointerButton,
    WaylandPointerAxis,       WaylandPointerFrame,        WaylandPointerAxisSource,   WaylandPointerAxisStop,
    WaylandPointerAxisDiscrete, WaylandPointerAxisValue120, WaylandPointerAxisDirection,
};

static void
WaylandRepeatStop(void)
{
    struct itimerspec off;

    wayland.repeat_key = 0;
    if (wayland.timer_fd >= 0) {
        memset(&off, 0, sizeof off);
        timerfd_settime(wayland.timer_fd, 0, &off, NULL);
    }
}

static void
WaylandRepeatStart(uint32_t key)
{
    struct itimerspec ts;
    uint64_t interval;

    if (wayland.timer_fd < 0 || wayland.repeat_rate <= 0) {
        return;
    }
    interval = 1000000000ull / (uint64_t)wayland.repeat_rate;
    memset(&ts, 0, sizeof ts);
    ts.it_value.tv_sec = wayland.repeat_delay / 1000;
    ts.it_value.tv_nsec = (long)(wayland.repeat_delay % 1000) * 1000000L + (wayland.repeat_delay > 0 ? 0 : 1);
    ts.it_interval.tv_sec = (time_t)(interval / 1000000000ull);
    ts.it_interval.tv_nsec = (long)(interval % 1000000000ull);
    wayland.repeat_key = timerfd_settime(wayland.timer_fd, 0, &ts, NULL) ? 0 : key;
}

static void
WaylandKey(uint32_t key, bool compose)
{
    wayland_window *ww = WaylandWin();
    char text[WAYLAND_TEXT_MAX];
    uint32_t code = key + 8;
    uint32_t sym;
    int n;

    if (!ww || !wayland.state) {
        return;
    }
    sym = xkb.xkb_state_key_get_one_sym(wayland.state, code);
    n = xkb.xkb_state_key_get_utf8(wayland.state, code, text, sizeof text);
    if (compose && wayland.compose &&
        xkb.xkb_compose_state_feed(wayland.compose, sym) == WAYLAND_COMPOSE_ACCEPTED) {
        switch (xkb.xkb_compose_state_get_status(wayland.compose)) {
        case WAYLAND_COMPOSE_COMPOSING:
            return;
        case WAYLAND_COMPOSE_CANCELLED:
            xkb.xkb_compose_state_reset(wayland.compose);
            return;
        case WAYLAND_COMPOSE_COMPOSED:
            n = xkb.xkb_compose_state_get_utf8(wayland.compose, text, sizeof text);
            xkb.xkb_compose_state_reset(wayland.compose);
            sym = 0;
            break;
        default:
            break;
        }
    }
    n = n < 0 ? 0 : n < (int)sizeof text ? n : (int)sizeof text - 1;
    LinuxKeyPress(&ww->q, sym, WaylandMods(), text, (size_t)n);
}

static void
WaylandRepeatTick(void)
{
    uint64_t expirations = 0;

    if (wayland.timer_fd < 0 || read(wayland.timer_fd, &expirations, sizeof expirations) != sizeof expirations ||
        !wayland.repeat_key) {
        return;
    }
    for (uint64_t i = 0; i < expirations && i < WAYLAND_REPEAT_MAX; i++) {
        WaylandKey(wayland.repeat_key, false);
    }
}

static void
WaylandKeymap(void *data, wl_proxy *keyboard, uint32_t format, int32_t fd, uint32_t size)
{
    xkb_keymap *keymap = NULL;
    xkb_state *state = NULL;
    char *map;

    (void)data, (void)keyboard;
    if (!wayland_xkb_lib || format != WAYLAND_KEYMAP_XKB_V1 || !size) {
        close(fd);
        return;
    }
    map = mmap(NULL, size, PROT_READ, MAP_PRIVATE, fd, 0);
    close(fd);
    if (map == MAP_FAILED) {
        return;
    }
    if (!wayland.xkb) {
        wayland.xkb = xkb.xkb_context_new(0);
    }
    if (wayland.xkb) {
        keymap = xkb.xkb_keymap_new_from_string(wayland.xkb, map, WAYLAND_KEYMAP_XKB_V1, 0);
    }
    munmap(map, size);
    state = keymap ? xkb.xkb_state_new(keymap) : NULL;
    if (!state) {
        if (keymap) {
            xkb.xkb_keymap_unref(keymap);
        }
        return;
    }
    if (wayland.state) {
        xkb.xkb_state_unref(wayland.state);
    }
    if (wayland.keymap) {
        xkb.xkb_keymap_unref(wayland.keymap);
    }
    wayland.keymap = keymap;
    wayland.state = state;
    if (!wayland.compose_table) {
        const char *locale = getenv("LC_ALL");

        locale = locale && *locale ? locale : getenv("LC_CTYPE");
        locale = locale && *locale ? locale : getenv("LANG");
        wayland.compose_table = xkb.xkb_compose_table_new_from_locale(wayland.xkb, locale && *locale ? locale : "C", 0);
        wayland.compose = wayland.compose_table ? xkb.xkb_compose_state_new(wayland.compose_table, 0) : NULL;
    }
}

static void
WaylandKeyboardEnter(void *data, wl_proxy *keyboard, uint32_t serial, wl_proxy *surface, wayland_array *keys)
{
    wayland_window *ww = WaylandWin();

    (void)data, (void)keyboard, (void)keys;
    wayland.serial = serial;
    if (ww && ww->surface == surface) {
        WaylandPushKind(EVENT_FOCUS_GAINED);
    }
}

static void
WaylandKeyboardLeave(void *data, wl_proxy *keyboard, uint32_t serial, wl_proxy *surface)
{
    wayland_window *ww = WaylandWin();

    (void)data, (void)keyboard, (void)serial;
    WaylandRepeatStop();
    if (wayland.compose) {
        xkb.xkb_compose_state_reset(wayland.compose);
    }
    if (ww && ww->surface == surface) {
        WaylandPushKind(EVENT_FOCUS_LOST);
    }
}

static void
WaylandKeyboardKey(void *data, wl_proxy *keyboard, uint32_t serial, uint32_t time, uint32_t key, uint32_t state)
{
    (void)data, (void)keyboard, (void)time;
    wayland.serial = serial;
    if (state != WAYLAND_KEY_PRESSED) {
        if (key == wayland.repeat_key) {
            WaylandRepeatStop();
        }
        return;
    }
    WaylandKey(key, true);
    if (wayland.keymap && xkb.xkb_keymap_key_repeats(wayland.keymap, key + 8)) {
        WaylandRepeatStart(key);
    }
}

static void
WaylandKeyboardModifiers(void *data, wl_proxy *keyboard, uint32_t serial, uint32_t depressed, uint32_t latched,
                         uint32_t locked, uint32_t group)
{
    (void)data, (void)keyboard, (void)serial;
    if (wayland.state) {
        xkb.xkb_state_update_mask(wayland.state, depressed, latched, locked, 0, 0, group);
    }
}

static void
WaylandKeyboardRepeat(void *data, wl_proxy *keyboard, int32_t rate, int32_t delay)
{
    (void)data, (void)keyboard;
    wayland.repeat_rate = rate;
    wayland.repeat_delay = delay;
    if (rate <= 0) {
        WaylandRepeatStop();
    }
}

static const struct {
    void (*keymap)(void *, wl_proxy *, uint32_t, int32_t, uint32_t);
    void (*enter)(void *, wl_proxy *, uint32_t, wl_proxy *, wayland_array *);
    void (*leave)(void *, wl_proxy *, uint32_t, wl_proxy *);
    void (*key)(void *, wl_proxy *, uint32_t, uint32_t, uint32_t, uint32_t);
    void (*modifiers)(void *, wl_proxy *, uint32_t, uint32_t, uint32_t, uint32_t, uint32_t);
    void (*repeat_info)(void *, wl_proxy *, int32_t, int32_t);
} wayland_keyboard_listener = {
    WaylandKeymap,      WaylandKeyboardEnter,     WaylandKeyboardLeave,
    WaylandKeyboardKey, WaylandKeyboardModifiers, WaylandKeyboardRepeat,
};

static void
WaylandSeatCapabilities(void *data, wl_proxy *seat, uint32_t caps)
{
    (void)data;
    if ((caps & WAYLAND_SEAT_POINTER) && !wayland.pointer) {
        wayland.pointer = WaylandRequest(seat, WAYLAND_OP_SEAT_GET_POINTER, &wayland_pointer_iface, 0, NULL);
        WaylandListen(wayland.pointer, &wayland_pointer_listener, NULL);
        if (wayland.pointer && wayland.cursors) {
            wayland.cursor = WaylandRequest(wayland.cursors, WAYLAND_OP_CURSOR_GET_POINTER, &wayland_cursor_device_iface, 0,
                                            (wayland_argument[]){ { .o = NULL }, { .o = (wl_object *)wayland.pointer } });
        }
    }
    if ((caps & WAYLAND_SEAT_KEYBOARD) && !wayland.keyboard) {
        wayland.keyboard = WaylandRequest(seat, WAYLAND_OP_SEAT_GET_KEYBOARD, wayland_keyboard_iface, 0, NULL);
        WaylandListen(wayland.keyboard, &wayland_keyboard_listener, NULL);
    }
}

static void
WaylandSeatName(void *data, wl_proxy *seat, const char *name)
{
    (void)data, (void)seat, (void)name;
}

static const struct {
    void (*capabilities)(void *, wl_proxy *, uint32_t);
    void (*name)(void *, wl_proxy *, const char *);
} wayland_seat_listener = { WaylandSeatCapabilities, WaylandSeatName };

static wl_proxy *
WaylandBind(wl_proxy *registry, uint32_t name, const wayland_interface *iface, uint32_t offered, uint32_t most)
{
    uint32_t known = iface->version > 0 ? (uint32_t)iface->version : 1;
    uint32_t version = offered < most ? offered : most;

    version = version < known ? version : known;

    return wl.wl_proxy_marshal_array_flags(registry, WAYLAND_OP_REGISTRY_BIND, iface, version, 0,
                                           (wayland_argument[]){ { .u = name }, { .s = iface->name }, { .u = version }, { .o = NULL } });
}

static void
WaylandGlobal(void *data, wl_proxy *registry, uint32_t name, const char *iface, uint32_t version)
{
    str i = StrCstr(iface);

    (void)data;
    if (StrEq(i, STR("wl_compositor")) && !wayland.compositor) {
        wayland.compositor = WaylandBind(registry, name, wayland_compositor_iface, version, 6);
    } else if (StrEq(i, STR("wl_shm")) && !wayland.shm) {
        wayland.shm = WaylandBind(registry, name, wayland_shm_iface, version, 1);
    } else if (StrEq(i, STR("wl_seat")) && !wayland.seat) {
        wayland.seat = WaylandBind(registry, name, &wayland_seat_iface, version, 9);
        WaylandListen(wayland.seat, &wayland_seat_listener, NULL);
    } else if (StrEq(i, STR("xdg_wm_base")) && !wayland.wm) {
        wayland.wm = WaylandBind(registry, name, &wayland_xdg_wm_base_iface, version, 6);
        WaylandListen(wayland.wm, &wayland_wm_listener, NULL);
    } else if (StrEq(i, STR("zxdg_decoration_manager_v1")) && !wayland.decorations) {
        wayland.decorations = WaylandBind(registry, name, &wayland_decoration_manager_iface, version, 1);
    } else if (StrEq(i, STR("wp_fractional_scale_manager_v1")) && !wayland.fractional) {
        wayland.fractional = WaylandBind(registry, name, &wayland_fractional_manager_iface, version, 1);
    } else if (StrEq(i, STR("wp_viewporter")) && !wayland.viewporter) {
        wayland.viewporter = WaylandBind(registry, name, &wayland_viewporter_iface, version, 1);
    } else if (StrEq(i, STR("wp_cursor_shape_manager_v1")) && !wayland.cursors) {
        wayland.cursors = WaylandBind(registry, name, &wayland_cursor_manager_iface, version, 1);
    } else if (StrEq(i, STR("wl_data_device_manager")) && !wayland.clips[CLIPBOARD_CLIPBOARD].manager) {
        wayland.clips[CLIPBOARD_CLIPBOARD].manager = WaylandBind(registry, name, wayland_data_manager_iface, version, 1);
    } else if (StrEq(i, STR("zwp_primary_selection_device_manager_v1")) && !wayland.clips[CLIPBOARD_PRIMARY].manager) {
        wayland.clips[CLIPBOARD_PRIMARY].manager = WaylandBind(registry, name, &wayland_primary_manager_iface, version, 1);
    } else if (StrEq(i, STR("wp_alpha_modifier_v1")) && !wayland.alphas) {
        wayland.alphas = WaylandBind(registry, name, &wayland_alpha_manager_iface, version, 1);
    } else if (StrEq(i, STR("wl_output"))) {
        for (int k = 0; k < WAYLAND_OUTPUTS; k++) {
            wayland_output *out = &wayland.outputs[k];

            if (!out->proxy) {
                out->proxy = WaylandBind(registry, name, &wayland_output_iface, version, 4);
                out->name = name;
                out->scale = 1;
                WaylandListen(out->proxy, &wayland_output_listener, out);
                break;
            }
        }
    }
}

static void
WaylandGlobalRemove(void *data, wl_proxy *registry, uint32_t name)
{
    (void)data, (void)registry;
    for (int k = 0; k < WAYLAND_OUTPUTS; k++) {
        wayland_output *out = &wayland.outputs[k];

        if (out->proxy && out->name == name) {
            wl.wl_proxy_destroy(out->proxy);
            memset(out, 0, sizeof *out);
        }
    }
}

static const struct {
    void (*global)(void *, wl_proxy *, uint32_t, const char *, uint32_t);
    void (*global_remove)(void *, wl_proxy *, uint32_t);
} wayland_registry_listener = { WaylandGlobal, WaylandGlobalRemove };

/* Requests whose numbers differ between the two selection protocols. */
static const struct {
    uint32_t set_selection;
    uint32_t receive;
    uint32_t offer_destroy;
} wayland_clip_ops[] = { [CLIPBOARD_CLIPBOARD] = { 1, 1, 2 }, [CLIPBOARD_PRIMARY] = { 0, 0, 1 } };

/* The text types we offer and take, best first. */
static const char *const wayland_mimes[] = { "text/plain;charset=utf-8", "UTF8_STRING", "text/plain" };

static clipboard
WaylandClipOf(const wayland_clip *c)
{
    return c == &wayland.clips[CLIPBOARD_PRIMARY] ? CLIPBOARD_PRIMARY : CLIPBOARD_CLIPBOARD;
}

static void
WaylandOfferMime(void *data, wl_proxy *offer, const char *mime)
{
    wayland_clip *c = data;

    if (offer != c->fresh) {
        return;
    }
    for (size_t i = 0; i < sizeof wayland_mimes / sizeof *wayland_mimes; i++) {
        if (c->fresh_mime == wayland_mimes[i]) {
            return;
        }
        if (!strcmp(mime, wayland_mimes[i])) {
            c->fresh_mime = wayland_mimes[i];
            return;
        }
    }
}

static const struct {
    void (*offer)(void *, wl_proxy *, const char *);
} wayland_offer_listener = { WaylandOfferMime };

static void
WaylandClipOffer(void *data, wl_proxy *device, wl_proxy *offer)
{
    wayland_clip *c = data;

    (void)device;
    WaylandDestroy(&c->fresh, wayland_clip_ops[WaylandClipOf(c)].offer_destroy);
    c->fresh = offer;
    c->fresh_mime = NULL;
    WaylandListen(offer, &wayland_offer_listener, c);
}

static void
WaylandClipSelection(void *data, wl_proxy *device, wl_proxy *offer)
{
    wayland_clip *c = data;

    (void)device;
    if (offer && offer == c->offer) {
        return;
    }
    WaylandDestroy(&c->offer, wayland_clip_ops[WaylandClipOf(c)].offer_destroy);
    if (offer && offer == c->fresh) {
        c->offer = offer;
        c->mime = c->fresh_mime;
        c->fresh = NULL;
    }
}

/* Drags are not taken: drop their offer. */
static void
WaylandDragEnter(void *data, wl_proxy *device, uint32_t serial, wl_proxy *surface, wl_fixed x, wl_fixed y, wl_proxy *offer)
{
    wayland_clip *c = data;

    (void)device, (void)serial, (void)surface, (void)x, (void)y;
    if (offer && offer == c->fresh) {
        WaylandDestroy(&c->fresh, wayland_clip_ops[CLIPBOARD_CLIPBOARD].offer_destroy);
    }
}

static void
WaylandDragMotion(void *data, wl_proxy *device, uint32_t time, wl_fixed x, wl_fixed y)
{
    (void)data, (void)device, (void)time, (void)x, (void)y;
}

static void
WaylandDragEnd(void *data, wl_proxy *device)
{
    (void)data, (void)device;
}

static const struct {
    void (*data_offer)(void *, wl_proxy *, wl_proxy *);
    void (*enter)(void *, wl_proxy *, uint32_t, wl_proxy *, wl_fixed, wl_fixed, wl_proxy *);
    void (*leave)(void *, wl_proxy *);
    void (*motion)(void *, wl_proxy *, uint32_t, wl_fixed, wl_fixed);
    void (*drop)(void *, wl_proxy *);
    void (*selection)(void *, wl_proxy *, wl_proxy *);
} wayland_data_listener = {
    WaylandClipOffer, WaylandDragEnter, WaylandDragEnd, WaylandDragMotion, WaylandDragEnd, WaylandClipSelection,
};

static const struct {
    void (*data_offer)(void *, wl_proxy *, wl_proxy *);
    void (*selection)(void *, wl_proxy *, wl_proxy *);
} wayland_primary_listener = { WaylandClipOffer, WaylandClipSelection };

/* A reader that stalls loses the rest rather than hang the window. */
static void
WaylandSourceSend(void *data, wl_proxy *source, const char *mime, int32_t fd)
{
    str text = StrBufView(&linux_clip[WaylandClipOf(data)]);

    (void)source, (void)mime;
    LinuxCloexec(fd, true);
    while (text.len) {
        struct pollfd pfd = { fd, POLLOUT, 0 };
        ssize_t n = write(fd, text.ptr, text.len);

        if (n > 0) {
            text = StrDrop(text, (size_t)n);
        } else if (errno != EINTR && (errno != EAGAIN || poll(&pfd, 1, WAYLAND_CLIP_WAIT_MS) <= 0)) {
            break;
        }
    }
    close(fd);
}

static void
WaylandSourceCancelled(void *data, wl_proxy *source)
{
    wayland_clip *c = data;

    if (source == c->source) {
        WaylandDestroy(&c->source, WAYLAND_OP_SOURCE_DESTROY);
    }
}

static void
WaylandSourceTarget(void *data, wl_proxy *source, const char *mime)
{
    (void)data, (void)source, (void)mime;
}

static const struct {
    void (*target)(void *, wl_proxy *, const char *);
    void (*send)(void *, wl_proxy *, const char *, int32_t);
    void (*cancelled)(void *, wl_proxy *);
} wayland_data_source_listener = { WaylandSourceTarget, WaylandSourceSend, WaylandSourceCancelled };

static const struct {
    void (*send)(void *, wl_proxy *, const char *, int32_t);
    void (*cancelled)(void *, wl_proxy *);
} wayland_primary_source_listener = { WaylandSourceSend, WaylandSourceCancelled };

static void
WaylandClipDevices(void)
{
    wayland_argument args[] = { { .o = NULL }, { .o = (wl_object *)wayland.seat } };
    wayland_clip *c = &wayland.clips[CLIPBOARD_CLIPBOARD], *p = &wayland.clips[CLIPBOARD_PRIMARY];

    if (!wayland.seat) {
        return;
    }
    c->device = WaylandRequest(c->manager, WAYLAND_OP_CLIP_GET_DEVICE, wayland_data_device_iface, 0, args);
    WaylandListen(c->device, &wayland_data_listener, c);
    args[0].o = NULL;
    p->device = WaylandRequest(p->manager, WAYLAND_OP_CLIP_GET_DEVICE, &wayland_primary_device_iface, 0, args);
    WaylandListen(p->device, &wayland_primary_listener, p);
}

static void
WaylandQuit(void)
{
    if (wayland.compose) {
        xkb.xkb_compose_state_unref(wayland.compose);
    }
    if (wayland.compose_table) {
        xkb.xkb_compose_table_unref(wayland.compose_table);
    }
    if (wayland.state) {
        xkb.xkb_state_unref(wayland.state);
    }
    if (wayland.keymap) {
        xkb.xkb_keymap_unref(wayland.keymap);
    }
    if (wayland.xkb) {
        xkb.xkb_context_unref(wayland.xkb);
    }
    if (wayland.timer_fd >= 0) {
        close(wayland.timer_fd);
    }
    if (wayland.display) {
        wl.wl_display_disconnect(wayland.display);
    }
    memset(&wayland, 0, sizeof wayland);
    wayland.timer_fd = -1;
}

static bool
WaylandInit(void)
{
    if (!WaylandLoad()) {
        return false;
    }
    wayland.display = wl.wl_display_connect(NULL);
    if (!wayland.display) {
        return false;
    }
    wayland.repeat_rate = 25;
    wayland.repeat_delay = 600;
    wayland.timer_fd = timerfd_create(CLOCK_MONOTONIC, TFD_CLOEXEC | TFD_NONBLOCK);
    wayland.registry = WaylandRequest(wayland.display, WAYLAND_OP_DISPLAY_GET_REGISTRY, wayland_registry_iface, 0,
                                      (wayland_argument[]){ { .o = NULL } });
    WaylandListen(wayland.registry, &wayland_registry_listener, NULL);
    if (!wayland.registry || wl.wl_display_roundtrip(wayland.display) < 0 || wl.wl_display_roundtrip(wayland.display) < 0 ||
        !wayland.compositor || !wayland.shm || !wayland.wm) {
        WaylandQuit();
        return false;
    }
    WaylandClipDevices();
    return true;
}

static int
WaylandWindowOpen(window *w, const char *title, const char *class_name, uint32_t width, uint32_t height)
{
    wayland_window *ww = calloc(1, sizeof *ww);

    if (!ww || wayland.win) {
        free(ww);
        return -1;
    }
    w->native = ww;
    wayland.win = w;
    ww->logical_w = width ? width : 1;
    ww->logical_h = height ? height : 1;
    ww->int_scale = 1;
    ww->opacity = 255;
    ww->surface = WaylandRequest(wayland.compositor, WAYLAND_OP_COMPOSITOR_CREATE_SURFACE, &wayland_surface_iface, 0,
                                 (wayland_argument[]){ { .o = NULL } });
    WaylandListen(ww->surface, &wayland_surface_listener, NULL);
    if (ww->surface && wayland.viewporter) {
        ww->viewport = WaylandRequest(wayland.viewporter, WAYLAND_OP_VIEWPORTER_GET, &wayland_viewport_iface, 0,
                                      (wayland_argument[]){ { .o = NULL }, { .o = (wl_object *)ww->surface } });
    }
    if (ww->surface && wayland.alphas) {
        ww->alpha = WaylandRequest(wayland.alphas, WAYLAND_OP_ALPHA_GET, &wayland_alpha_iface, 0,
                                   (wayland_argument[]){ { .o = NULL }, { .o = (wl_object *)ww->surface } });
    }
    if (ww->viewport && wayland.fractional) {
        ww->fractional = WaylandRequest(wayland.fractional, WAYLAND_OP_FRACTIONAL_GET, &wayland_fractional_iface, 0,
                                        (wayland_argument[]){ { .o = NULL }, { .o = (wl_object *)ww->surface } });
        WaylandListen(ww->fractional, &wayland_fractional_listener, NULL);
    }
    ww->xdg_surface = WaylandRequest(wayland.wm, WAYLAND_OP_WM_BASE_GET_XDG_SURFACE, &wayland_xdg_surface_iface, 0,
                                     (wayland_argument[]){ { .o = NULL }, { .o = (wl_object *)ww->surface } });
    WaylandListen(ww->xdg_surface, &wayland_xdg_surface_listener, NULL);
    ww->toplevel = WaylandRequest(ww->xdg_surface, WAYLAND_OP_XDG_SURFACE_GET_TOPLEVEL, &wayland_xdg_toplevel_iface, 0,
                                  (wayland_argument[]){ { .o = NULL } });
    WaylandListen(ww->toplevel, &wayland_toplevel_listener, NULL);
    if (!ww->surface || !ww->xdg_surface || !ww->toplevel) {
        PlatformWindowClose(w);
        return -1;
    }
    WaylandRequest(ww->toplevel, WAYLAND_OP_TOPLEVEL_SET_TITLE, NULL, 0,
                   (wayland_argument[]){ { .s = title ? title : IDENTITY_PROGRAM } });
    WaylandRequest(ww->toplevel, WAYLAND_OP_TOPLEVEL_SET_APP_ID, NULL, 0,
                   (wayland_argument[]){ { .s = class_name ? class_name : IDENTITY_PROGRAM } });
    if (wayland.decorations) {
        ww->decoration = WaylandRequest(wayland.decorations, WAYLAND_OP_DECORATION_GET, &wayland_decoration_iface, 0,
                                        (wayland_argument[]){ { .o = NULL }, { .o = (wl_object *)ww->toplevel } });
        WaylandRequest(ww->decoration, WAYLAND_OP_DECORATION_SET_MODE, NULL, 0,
                       (wayland_argument[]){ { .u = WAYLAND_DECORATION_SERVER } });
    }
    WaylandRequest(ww->surface, WAYLAND_OP_SURFACE_COMMIT, NULL, 0, NULL);
    for (int i = 0; i < WAYLAND_ROUNDTRIPS && !ww->configured; i++) {
        if (wl.wl_display_roundtrip(wayland.display) < 0) {
            break;
        }
    }
    WaylandFit(w, false);
    if (!ww->configured || !ww->buffers[0]) {
        PlatformWindowClose(w);
        return -1;
    }
    return 0;
}

static void
WaylandWindowClose(window *w)
{
    wayland_window *ww = w->native;

    WaylandRepeatStop();
    WaylandDestroy(&ww->decoration, WAYLAND_OP_DECORATION_DESTROY);
    WaylandDestroy(&ww->fractional, WAYLAND_OP_FRACTIONAL_DESTROY);
    WaylandDestroy(&ww->viewport, WAYLAND_OP_VIEWPORT_DESTROY);
    WaylandDestroy(&ww->alpha, WAYLAND_OP_ALPHA_DESTROY);
    WaylandDestroy(&ww->toplevel, WAYLAND_OP_TOPLEVEL_DESTROY);
    WaylandDestroy(&ww->xdg_surface, WAYLAND_OP_XDG_SURFACE_DESTROY);
    WaylandDestroy(&ww->buffers[0], WAYLAND_OP_BUFFER_DESTROY);
    WaylandDestroy(&ww->buffers[1], WAYLAND_OP_BUFFER_DESTROY);
    WaylandDestroy(&ww->surface, WAYLAND_OP_SURFACE_DESTROY);
    if (ww->shm) {
        munmap(ww->shm, ww->shm_len);
    }
    wl.wl_display_flush(wayland.display);
    free(ww);
    w->native = NULL;
    wayland.win = NULL;
    wayland.hover = false;
}

static float
WaylandWindowScale(window *w)
{
    return (float)WaylandScale120(w->native) / (float)WAYLAND_SCALE_ONE;
}

static uint32_t
WaylandWindowRefreshRate(window *w)
{
    wayland_output *out = WaylandOutput(((wayland_window *)w->native)->output);

    return out && out->refresh_mhz > 1000 ? (uint32_t)((out->refresh_mhz + 500) / 1000) : 60;
}

/* Copy rows [y, y+h) to the shared buffer and damage only those. A new
 * buffer, or a new scale, takes the whole surface. */
/* Copy n pixels at an opacity, as the premultiplied alpha wl_shm wants. */
static void
WaylandFade(uint32_t *dst, const uint32_t *src, size_t n, uint8_t alpha)
{
    for (size_t i = 0; i < n; i++) {
        uint32_t rb = (src[i] & 0xFF00FF) * alpha + 0x800080;
        uint32_t g = (src[i] >> 8 & 0xFF) * alpha + 0x80;

        rb = (rb + (rb >> 8 & 0xFF00FF)) >> 8 & 0xFF00FF;
        g = (g + (g >> 8)) & 0xFF00;
        dst[i] = (uint32_t)alpha << 24 | rb | g;
    }
}

static void
WaylandWindowPresent(window *w, uint32_t y, uint32_t h)
{
    wayland_window *ww = w->native;
    framebuffer *fb = &w->fb;
    size_t row = (size_t)fb->stride * sizeof *fb->pixels;

    if (!ww->configured || !ww->buffers[0]) {
        return;
    }
    if (ww->attached_w != fb->width || ww->attached_h != fb->height) {
        y = 0;
        h = fb->height;
        if (ww->viewport) {
            WaylandRequest(ww->viewport, WAYLAND_OP_VIEWPORT_SET_DESTINATION, NULL, 0,
                           (wayland_argument[]){ { .i = (int32_t)ww->logical_w }, { .i = (int32_t)ww->logical_h } });
        } else {
            WaylandRequest(ww->surface, WAYLAND_OP_SURFACE_SET_BUFFER_SCALE, NULL, 0,
                           (wayland_argument[]){ { .i = (int32_t)(WaylandScale120(ww) / WAYLAND_SCALE_ONE) } });
        }
    }
    if (ww->opacity == 255) {
        memcpy(ww->shm + (size_t)y * row, (const uint8_t *)fb->pixels + (size_t)y * row, (size_t)h * row);
    } else {
        WaylandFade((uint32_t *)ww->shm + (size_t)y * fb->stride, fb->pixels + (size_t)y * fb->stride, (size_t)h * fb->stride,
                    ww->opacity);
    }
    WaylandRequest(ww->surface, WAYLAND_OP_SURFACE_ATTACH, NULL, 0,
                   (wayland_argument[]){ { .o = (wl_object *)ww->buffers[ww->opacity != 255] }, { .i = 0 }, { .i = 0 } });
    if (wl.wl_proxy_get_version(ww->surface) >= 4) {
        WaylandRequest(ww->surface, WAYLAND_OP_SURFACE_DAMAGE_BUFFER, NULL, 0,
                       (wayland_argument[]){ { .i = 0 }, { .i = (int32_t)y }, { .i = (int32_t)fb->width }, { .i = (int32_t)h } });
    } else {
        WaylandRequest(ww->surface, WAYLAND_OP_SURFACE_DAMAGE, NULL, 0,
                       (wayland_argument[]){ { .i = 0 }, { .i = 0 }, { .i = INT32_MAX }, { .i = INT32_MAX } });
    }
    WaylandRequest(ww->surface, WAYLAND_OP_SURFACE_COMMIT, NULL, 0, NULL);
    ww->attached_w = fb->width;
    ww->attached_h = fb->height;
    wl.wl_display_flush(wayland.display);
}

static int
WaylandEventFd(void)
{
    return wl.wl_display_get_fd(wayland.display);
}

static void
WaylandWindowSetTitle(window *w, const char *title)
{
    WaylandRequest(((wayland_window *)w->native)->toplevel, WAYLAND_OP_TOPLEVEL_SET_TITLE, NULL, 0,
                   (wayland_argument[]){ { .s = title } });
    wl.wl_display_flush(wayland.display);
}

static void
WaylandWindowSetClass(window *w, const char *class_name)
{
    WaylandRequest(((wayland_window *)w->native)->toplevel, WAYLAND_OP_TOPLEVEL_SET_APP_ID, NULL, 0,
                   (wayland_argument[]){ { .s = class_name } });
    wl.wl_display_flush(wayland.display);
}

static void
WaylandWindowSetPointer(cursor_shape shape)
{
    wayland.shape = shape;
    WaylandApplyShape();
    wl.wl_display_flush(wayland.display);
}

/* Without the compositor's alpha-modifier the next present fades the pixels. */
static void
WaylandWindowSetOpacity(window *w, uint8_t alpha)
{
    wayland_window *ww = w->native;

    if (ww->alpha) {
        WaylandRequest(ww->alpha, WAYLAND_OP_ALPHA_SET_MULTIPLIER, NULL, 0,
                       (wayland_argument[]){ { .u = alpha * 0x01010101u } });
        WaylandRequest(ww->surface, WAYLAND_OP_SURFACE_COMMIT, NULL, 0, NULL);
        wl.wl_display_flush(wayland.display);
    } else if (ww->opacity != alpha) {
        ww->opacity = alpha;
        ww->attached_w = 0;
    }
}

static void
WaylandWindowOwnClip(clipboard which)
{
    wayland_clip *c = &wayland.clips[which];
    bool primary = which == CLIPBOARD_PRIMARY;

    if (!c->device) {
        return;
    }
    WaylandDestroy(&c->source, WAYLAND_OP_SOURCE_DESTROY);
    c->source = WaylandRequest(c->manager, WAYLAND_OP_CLIP_CREATE_SOURCE,
                               primary ? &wayland_primary_source_iface : wayland_data_source_iface, 0,
                               (wayland_argument[]){ { .o = NULL } });
    if (!c->source) {
        return;
    }
    WaylandListen(c->source, primary ? (const void *)&wayland_primary_source_listener : &wayland_data_source_listener, c);
    for (size_t i = 0; i < sizeof wayland_mimes / sizeof *wayland_mimes; i++) {
        WaylandRequest(c->source, WAYLAND_OP_SOURCE_OFFER, NULL, 0, (wayland_argument[]){ { .s = wayland_mimes[i] } });
    }
    WaylandRequest(c->device, wayland_clip_ops[which].set_selection, NULL, 0,
                   (wayland_argument[]){ { .o = (wl_object *)c->source }, { .u = wayland.serial } });
    wl.wl_display_flush(wayland.display);
}

/* Our own selection, the only one if the compositor lacks the protocol, is
   pasted directly: reading it through a pipe would wait on ourselves. */
static void
WaylandWindowRequestPaste(window *w, clipboard from)
{
    wayland_clip *c = &wayland.clips[from];
    str_buf text = { 0 };
    int fds[2];

    if (c->source || !c->device) {
        if (!StrBufSet(&text, StrBufView(&linux_clip[from]))) {
            return;
        }
    } else {
        if (!c->offer || !c->mime || pipe(fds)) {
            return;
        }
        LinuxCloexec(fds[0], false);
        LinuxCloexec(fds[1], false);
        WaylandRequest(c->offer, wayland_clip_ops[from].receive, NULL, 0,
                       (wayland_argument[]){ { .s = c->mime }, { .h = fds[1] } });
        wl.wl_display_flush(wayland.display);
        close(fds[1]);
        while (text.len < LINUX_CLIP_MAX) {
            struct pollfd pfd = { fds[0], POLLIN, 0 };
            char buf[4096];
            ssize_t n;

            if (poll(&pfd, 1, WAYLAND_CLIP_WAIT_MS) <= 0) {
                break;
            }
            n = read(fds[0], buf, sizeof buf);
            if (n <= 0 || !StrBufAppend(&text, (str){ buf, (size_t)n })) {
                break;
            }
        }
        close(fds[0]);
    }
    if (text.len) {
        LinuxPushPaste(w, &((wayland_window *)w->native)->q, text.ptr, text.len);
    } else {
        StrBufFree(&text);
    }
}

/* Read and dispatch whatever the compositor has sent, without blocking. */
static void
WaylandPump(void)
{
    struct pollfd pfd = { wl.wl_display_get_fd(wayland.display), POLLIN, 0 };

    if (wayland.dead) {
        return;
    }
    while (wl.wl_display_prepare_read(wayland.display)) {
        if (wl.wl_display_dispatch_pending(wayland.display) < 0) {
            WaylandFail();
            return;
        }
    }
    if (wl.wl_display_flush(wayland.display) < 0 && errno != EAGAIN) {
        wl.wl_display_cancel_read(wayland.display);
        WaylandFail();
        return;
    }
    if (poll(&pfd, 1, 0) <= 0) {
        wl.wl_display_cancel_read(wayland.display);
    } else if (wl.wl_display_read_events(wayland.display) < 0) {
        WaylandFail();
        return;
    }
    if (wl.wl_display_dispatch_pending(wayland.display) < 0) {
        WaylandFail();
    }
}

static bool
WaylandWindowPollEvent(window *w, event *ev)
{
    wayland_window *ww = w->native;

    if (!ww->q.len) {
        WaylandPump();
        WaylandRepeatTick();
    }
    return LinuxQueuePop(&ww->q, ev);
}

static int
WaylandWaitBegin(window *w, struct pollfd *pfd)
{
    wayland_window *ww = w->native;
    int n = 0;

    if (ww->q.len || wayland.dead) {
        return -1;
    }
    while (wl.wl_display_prepare_read(wayland.display)) {
        if (wl.wl_display_dispatch_pending(wayland.display) < 0) {
            WaylandFail();
            return -1;
        }
        if (ww->q.len) {
            return -1;
        }
    }
    if (wl.wl_display_flush(wayland.display) < 0 && errno != EAGAIN) {
        wl.wl_display_cancel_read(wayland.display);
        WaylandFail();
        return -1;
    }
    pfd[n++] = (struct pollfd){ wl.wl_display_get_fd(wayland.display), POLLIN, 0 };
    if (wayland.timer_fd >= 0) {
        pfd[n++] = (struct pollfd){ wayland.timer_fd, POLLIN, 0 };
    }
    return n;
}

static void
WaylandWaitEnd(const struct pollfd *pfd, int n)
{
    if (n <= 0) {
        return;
    }
    if (pfd[0].revents & (POLLIN | POLLERR | POLLHUP)) {
        if (wl.wl_display_read_events(wayland.display) < 0) {
            WaylandFail();
        }
    } else {
        wl.wl_display_cancel_read(wayland.display);
    }
}
