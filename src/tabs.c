static void
TabOpen(void *ctx)
{
    tab *t = ctx;

    t->failed = PlatformPtyOpen(&t->pty, t->how.dims, (spawn_options){ t->how.cmd, t->how.cwd, IDENTITY_TERM, IDENTITY_PROGRAM }) != 0;
}

#if PLATFORM_HAS_TABS
static tab_icon
TabsNewIcon(tabs *t, const char *file, int32_t size)
{
    size_t n = strlen(file) + 1;
    char *name = ArenaPush(&t->icons_memory, n);

    memcpy(name, file, n);
    return (tab_icon){ name, ArenaPush(&t->icons_memory, (size_t)size * (size_t)size * sizeof(uint32_t)) };
}

static void
TabNameRun(void *ctx)
{
    tab *t = ctx;

    PlatformShellAbout(t->how.cmd, &t->shell);
    if (t->icon) { /* The first tab. */
        PlatformUiPrepare(t->window);
        t->has_icon = PlatformUiIcon(t->shell.icon, t->icon_size, t->icon);
    }
    __atomic_store_n(&t->named, true, __ATOMIC_RELEASE);
}
#endif

/* Start a shell. Its screen comes with TabsAdd, its name with TabName, and
   whether it runs is for TabOpened to say. */
static tab *
TabStart(const tab_options *o)
{
    arena memory = { .size = TAB_RESERVE };
    tab *t = ArenaPush(&memory, sizeof *t);

    t->pty.memory = ArenaSplit(&memory, TAB_PTY_RESERVE); /* TabOpen uses it on a thread. */
    t->memory = memory;
    t->how = *o;
    t->pty.fd = PLATFORM_HANDLE_INVALID;
    if (!PLATFORM_LATE_SHOW || !PlatformThreadStart(&t->opening, TabOpen, t)) {
        TabOpen(t);
    }
#if !PLATFORM_HAS_TABS
    TabSetTitle(t, StrCstr(o->title));
#endif
    return t;
}

/* Find out what to call the tab, and its icon, on a thread. Until TabNamed
   takes them the strip has neither. */
static void
TabName(window *w, tab *t)
{
#if PLATFORM_HAS_TABS
    /* Later tabs find the icon of an earlier one, or get it as they are drawn. */
    if (w->tabs->count == 1) {
        t->icon_size = TabsPx(w, TABS_ICON);
        t->icon = ArenaPush(&t->memory, (size_t)t->icon_size * (size_t)t->icon_size * sizeof *t->icon);
    }
    t->window = w;
    if (!PlatformThreadStart(&t->naming, TabNameRun, t)) {
        TabNameRun(t);
    }
#else
    (void)w;
    (void)t;
#endif
}

/* Take what TabName found. True if it was not there before. */
static bool
TabNamed(window *w, tab *t, bool wait)
{
#if PLATFORM_HAS_TABS
    tabs *all = w->tabs;

    if (!t->naming.fn || !(wait || __atomic_load_n(&t->named, __ATOMIC_ACQUIRE))) {
        return false;
    }
    PlatformThreadJoin(&t->naming);
    if (!t->title[0]) {
        TabSetTitle(t, StrCstr(t->how.title ? t->how.title : t->shell.name));
    }
    if (t->has_icon && t->icon_size == TabsPx(w, TABS_ICON) && all->icons_len < TABS_MAX_ICONS) {
        tab_icon icon = TabsNewIcon(all, t->shell.icon, t->icon_size);

        memcpy(icon.pixels, t->icon, (size_t)t->icon_size * (size_t)t->icon_size * sizeof *icon.pixels);
        all->icons[all->icons_len++] = icon;
    }
    return true;
#else
    (void)w;
    (void)t;
    (void)wait;
    return false;
#endif
}

/* Wait for the shell to run, and tell it if its screen came out in another
   size than it started with. */
static int
TabOpened(tab *t)
{
    PlatformThreadJoin(&t->opening);
    if (t->failed) {
        PlatformDiagnosticsReport("cannot start the shell or command");
        return -1;
    }
    if (t->vt && (t->vt->cols != t->how.dims.cols || t->vt->rows != t->how.dims.rows)) {
        PlatformPtySetWinsize(&t->pty, (dimensions){ .cols = t->vt->cols, .rows = t->vt->rows });
    }
    return 0;
}

/* Start another command in a tab whose own did not. */
static int
TabRetry(tab *t, const char *const *cmd)
{
    PlatformThreadJoin(&t->naming); /* It reads the command. */
    t->has_icon = false;
    t->named = false;
    t->how.cmd = cmd;
    TabOpen(t);
    return TabOpened(t);
}

static void
TabClose(tab *t)
{
    arena memory = t->memory;

    PlatformThreadJoin(&t->opening);
    PlatformThreadJoin(&t->naming);
    PlatformPtyClose(&t->pty);
    RingRelease(t->ring);
    if (t->vt) {
        GraphicsKittyStoreRelease(&t->vt->kitty);
    }
    ArenaRelease(&memory);
}

/* Consoles are titled by the program's path at first: say its name instead. */
static void
TabSetTitle(tab *t, str title)
{
    str program = StrCstr(t->shell.program), name = { 0 };

    if (!title.len) {
        title = StrCstr(t->shell.name);
    }
    if (program.len && title.len >= program.len && StrEqNoCase(StrTake(title, program.len), program)) {
        title = StrDrop(title, program.len);
        name = StrCstr(t->shell.name);
    }
    title = StrTakeUtf8(title, sizeof t->title - 1 - name.len);
    stbsp_snprintf(t->title, sizeof t->title, "%.*s%.*s", (int)name.len, name.len ? name.ptr : "", (int)title.len,
                   title.len ? title.ptr : "");
}

/* Neither a drag nor a multi-click sequence may span focus changes. */
static void
TabMouseReset(tab_mouse *m)
{
    m->held = MOUSE_BUTTON_NONE;
    m->dragging = false;
    m->clicks = 0;
}

static void
TabFlushReply(tab *t)
{
    str reply = VtTakeReply(t->vt);

    if (reply.len) {
        PlatformPtyWrite(&t->pty, reply);
    }
}

static void
TabFocus(tab *t, bool on)
{
    TabMouseReset(&t->mouse);
    if (t->vt->flags.focus_event) {
        PlatformPtyWrite(&t->pty, on ? STR("\x1b[I") : STR("\x1b[O"));
    }
    VtSetVisible(t->vt, on);
    TabFlushReply(t);
}

static int
TabRead(void *ctx, char *dest, size_t cap)
{
    tab *t = ctx;
    int n = t->budget ? PlatformPtyRead(&t->pty, dest, MIN(cap, t->budget)) : PTY_WOULD_BLOCK;

    t->budget -= n > 0 ? (size_t)n : 0;
    return n;
}

static void
TabWait(void *ctx, bool window_events, int timeout_ms)
{
    (void)ctx;
    (void)window_events;
    (void)timeout_ms;
}

/* Take what a tab off screen wrote, without waiting for more. */
static void
TabServe(tab *t)
{
    ring_source source = { t, TabRead, TabWait };
    ring_sink sink = VtSink(t->vt);

    t->budget = TAB_BACKGROUND_BYTES;
    if (RingReadSource(t->ring, source, (ring_read_options){ .hz = RING_UNPACED_HZ }, &sink)) {
        t->closing = true;
    }
    VtCollectImages(t->vt);
    RingDrain(t->ring, sink, DRAIN_FRAME);
    t->ring->fed = false;
    PlatformPtyFlush(&t->pty);
}

/* Give a new tab its screen and the last place, or close it. */
static int
TabsAdd(window *w, tab *t, const tab_options *o)
{
    ring_params ring = { .capacity = RING_DEFAULT_CAPACITY };
    tabs *all = w->tabs;

    assert(all->count < PLATFORM_MAX_TABS);
    t->ring = RingPlaceInMemory(ring, PlatformMirrorMap(RingMemory(ring), ring.capacity));
    if (!t->ring) {
        TabClose(t);
        return -1;
    }
    t->vt = VtPlaceInMemory((vt_params){ o->dims.cols, o->dims.rows, o->scrollback }, &t->memory);
#if defined(_WIN32)
    /* ConPTY repaints its own screen, top-aligned, after every resize. */
    t->vt->grids[0].keep_top_on_grow = true;
#endif
    VtDecodeImagesInBackground(t->vt);
    VtApplyScheme(t->vt, o->scheme);
    VtSetPixelSize(t->vt, o->cell_w, o->cell_h, w->fb.width, w->fb.height);
#if PLATFORM_HAS_TABS
    TabsRelease(w);
#endif
    all->list[all->count++] = t;
    return 0;
}

static int
TabsIndex(const tabs *t, const tab *which)
{
    for (int i = 0; i < t->count; i++) {
        if (t->list[i] == which) {
            return i;
        }
    }
    return -1;
}

/* The tab there, the last if negative, or NULL. */
static tab *
TabsAt(const tabs *t, int at)
{
    at = at < 0 ? t->count - 1 : at;
    return at >= 0 && at < t->count ? t->list[at] : NULL;
}

static void
TabsMove(tabs *t, int from, int to)
{
    tab *moved = t->list[from];
    int step = to > from ? 1 : -1;

    assert(from >= 0 && from < t->count && to >= 0 && to < t->count);
    for (int i = from; i != to; i += step) {
        t->list[i] = t->list[i + step];
    }
    t->list[to] = moved;
}

/* What to show once the tabs marked closing are gone: the same tab, else the
   next one, else the one before. NULL if none stays. */
static tab *
TabsSurvivor(const tabs *t)
{
    int at = TabsIndex(t, t->shown);

    for (int i = at; i >= 0 && i < t->count; i++) {
        if (!t->list[i]->closing) {
            return t->list[i];
        }
    }
    for (int i = at - 1; i >= 0; i--) {
        if (!t->list[i]->closing) {
            return t->list[i];
        }
    }
    return NULL;
}

/* Close the tabs marked closing. */
static void
TabsSweep(window *w)
{
    tabs *t = w->tabs;
    int n = 0;

    for (int i = 0; i < t->count; i++) {
        if (t->list[i]->closing) {
            TabClose(t->list[i]);
        } else {
            t->list[n++] = t->list[i];
        }
    }
#if PLATFORM_HAS_TABS
    if (n != t->count) {
        TabsRelease(w); /* The tab in hand may be gone. */
    }
#endif
    t->count = n;
}

static void
TabsClose(tabs *t)
{
    for (int i = 0; i < t->count; i++) {
        TabClose(t->list[i]);
    }
    ArenaRelease(&t->icons_memory);
    ArenaRelease(&t->pixels_memory);
    memset(t, 0, sizeof *t);
}

#if PLATFORM_HAS_TABS
static int32_t
TabsPx(const window *w, int32_t v)
{
    return (int32_t)((float)v * w->tabs->scale + 0.5f);
}

static int32_t
TabsHeight(const window *w)
{
    return TabsPx(w, PlatformWindowMaximized(w) ? TABS_MAXIMIZED : TABS_HEIGHT);
}

static int32_t
TabsMinWidth(const window *w)
{
    return TabsPx(w, TABS_LEFT + TABS_TAB_MIN + TABS_NEW_GAP + TABS_NEW_W + TABS_GRIP + TABS_CAPTIONS * TABS_CAPTION_W);
}

static int32_t
TabsEach(const window *w)
{
    const tabs *t = w->tabs;
    int32_t room = t->width - TabsPx(w, TABS_LEFT + TABS_NEW_GAP + TABS_NEW_W + TABS_GRIP + TABS_CAPTIONS * TABS_CAPTION_W);
    int32_t each = t->count ? room / t->count : room, most = TabsPx(w, TABS_TAB_W);

    return each > most ? most : MAX(each, 1);
}

/* The tab in hand is where the mouse holds it. */
static ui_rect
TabsRect(const window *w, tab_part part)
{
    const tabs *t = w->tabs;
    int32_t height = TabsHeight(w), tab_h = TabsPx(w, TABS_TAB_H), each = TabsEach(w), left = TabsPx(w, TABS_LEFT);
    int32_t top = height - tab_h, caption = TabsPx(w, TABS_CAPTION_W), cross = TabsPx(w, TABS_CROSS);
    ui_rect r = { 0, 0, 0, height };

    switch (part.kind) {
    case TAB_PART_TAB:
    case TAB_PART_CROSS:
        r.x0 = t->dragging && part.at == t->down.at ? t->drag_x : left + part.at * each;
        r.x1 = r.x0 + each;
        r.y0 = top;
        if (part.kind == TAB_PART_CROSS) {
            r.x1 -= each > 2 * cross ? TabsPx(w, 6) : (each - cross) / 2;
            r.x0 = r.x1 - cross;
            r.y0 += (tab_h - cross) / 2;
            r.y1 = r.y0 + cross;
        }
        break;
    case TAB_PART_NEW:
        r.x0 = left + t->count * each + TabsPx(w, TABS_NEW_GAP);
        r.x1 = r.x0 + TabsPx(w, TABS_NEW_W);
        r.y0 = top + (tab_h - TabsPx(w, TABS_NEW_H)) / 2;
        r.y1 = r.y0 + TabsPx(w, TABS_NEW_H);
        break;
    case TAB_PART_SETTINGS:
    case TAB_PART_MINIMIZE:
    case TAB_PART_MAXIMIZE:
    case TAB_PART_CLOSE:
        r.x0 = t->width - (TAB_PART_CLOSE - (int32_t)part.kind + 1) * caption;
        r.x1 = r.x0 + caption;
        break;
    default:
        r.y1 = 0;
        break;
    }
    return r;
}

static bool
TabsInside(ui_rect r, int32_t x, int32_t y)
{
    return x >= r.x0 && x < r.x1 && y >= r.y0 && y < r.y1;
}

static bool
TabsHasCross(const window *w, int at)
{
    int32_t each = TabsEach(w);

    return each >= TabsPx(w, TABS_CROSS_SHOW) || (w->tabs->list[at] == w->tabs->shown && each >= TabsPx(w, TABS_CROSS));
}

static tab_part
TabsHit(const window *w, int32_t x, int32_t y)
{
    static const tab_part_kind buttons[] = { TAB_PART_SETTINGS, TAB_PART_MINIMIZE, TAB_PART_MAXIMIZE, TAB_PART_CLOSE, TAB_PART_NEW };
    const tabs *t = w->tabs;

    if (x < 0 || y < 0 || x >= t->width || y >= TabsHeight(w)) {
        return (tab_part){ TAB_PART_NONE, 0 };
    }
    for (size_t i = 0; i < sizeof buttons / sizeof *buttons; i++) {
        tab_part part = { buttons[i], 0 };

        if (TabsInside(TabsRect(w, part), x, y)) {
            return part;
        }
    }
    for (int i = 0; i < t->count; i++) {
        tab_part cross = { TAB_PART_CROSS, i }, body = { TAB_PART_TAB, i };

        if (TabsHasCross(w, i) && TabsInside(TabsRect(w, cross), x, y)) {
            return cross;
        }
        if (TabsInside(TabsRect(w, body), x, y)) {
            return body;
        }
    }
    return (tab_part){ TAB_PART_GRIP, 0 };
}

static bool
TabsPartEq(tab_part a, tab_part b)
{
    return a.kind == b.kind && a.at == b.at;
}

/* Fill r with round corners. With a flare, the bottom corners instead curve
   outwards, as those of the tab on screen do. */
static void
TabsFill(tabs *t, ui_rect r, int32_t round, int32_t flare, uint32_t color, uint32_t alpha)
{
    for (int32_t y = MAX(r.y0, 0); y < r.y1 && y < t->height; y++) {
        for (int32_t x = r.x0 > flare ? r.x0 - flare : 0; x < r.x1 + flare && x < t->width; x++) {
            int32_t in = MIN(x - r.x0, r.x1 - 1 - x);
            float cover = 1, dx, dy;

            if (in < 0) {
                dx = (float)(in + flare) + 0.5f;
                dy = (float)(y - (r.y1 - flare)) + 0.5f;
                cover = dy < 0 ? 0 : sqrtf(dx * dx + dy * dy) - (float)flare + 0.5f;
            } else if (in < round && (y - r.y0 < round || (!flare && r.y1 - 1 - y < round))) {
                int32_t down = y - r.y0 < round ? y - r.y0 : r.y1 - 1 - y;

                dx = (float)(round - in) - 0.5f;
                dy = (float)(round - down) - 0.5f;
                cover = (float)round - sqrtf(dx * dx + dy * dy) + 0.5f;
            }
            cover = CLAMP(cover, 0, 1);
            if (cover > 0) {
                uint32_t *p = &t->pixels[(size_t)y * (size_t)t->width + (size_t)x];

                *p = ColorMix(*p, color, (uint32_t)(cover * (float)alpha + 0.5f));
            }
        }
    }
}

/* Cut r down to what the mask holds. */
static bool
TabsMaskSize(const tabs *t, ui_rect r, int32_t *width, int32_t *height)
{
    *width = MIN(r.x1 - r.x0, t->width);
    *height = MIN(r.y1 - r.y0, t->height);
    return *width > 0 && *height > 0;
}

static void
TabsInk(tabs *t, ui_rect r, int32_t width, int32_t height, uint32_t color, uint32_t alpha)
{
    for (int32_t y = 0; y < height && r.y0 + y < t->height; y++) {
        for (int32_t x = r.x0 < 0 ? -r.x0 : 0; x < width && r.x0 + x < t->width; x++) {
            uint32_t cover = t->mask[(size_t)y * (size_t)width + (size_t)x];

            if (cover) {
                uint32_t *p = &t->pixels[(size_t)(r.y0 + y) * (size_t)t->width + (size_t)(r.x0 + x)];

                *p = ColorMix(*p, color, cover * alpha / 255);
            }
        }
    }
}

static void
TabsText(window *w, const char *text, ui_rect r, uint32_t color, uint32_t alpha)
{
    int32_t width, height;

    if (text[0] && TabsMaskSize(w->tabs, r, &width, &height) && PlatformUiText(w, text, w->tabs->mask, width, height)) {
        TabsInk(w->tabs, r, width, height, color, alpha);
    }
}

static void
TabsSymbol(window *w, ui_symbol symbol, ui_rect r, uint32_t color, uint32_t alpha)
{
    int32_t width, height;

    if (TabsMaskSize(w->tabs, r, &width, &height) && PlatformUiSymbol(w, symbol, w->tabs->mask, width, height)) {
        TabsInk(w->tabs, r, width, height, color, alpha);
    }
}

/* The file's icon at the strip's size, kept until the scale changes. */
static const uint32_t *
TabsIcon(window *w, const char *file)
{
    tabs *t = w->tabs;
    size_t before = t->icons_memory.used;
    tab_icon icon;

    for (int i = 0; i < t->icons_len; i++) {
        if (!strcmp(t->icons[i].file, file)) {
            return t->icons[i].pixels;
        }
    }
    if (t->icons_len == TABS_MAX_ICONS) {
        return NULL;
    }
    icon = TabsNewIcon(t, file, TabsPx(w, TABS_ICON));
    if (!PlatformUiIcon(file, TabsPx(w, TABS_ICON), icon.pixels)) {
        ArenaRewind(&t->icons_memory, before);
        return NULL;
    }
    t->icons[t->icons_len++] = icon;
    return icon.pixels;
}

static void
TabsDrawIcon(window *w, const char *file, int32_t x0, int32_t y0)
{
    tabs *t = w->tabs;
    const uint32_t *icon = file[0] ? TabsIcon(w, file) : NULL; /* None yet, before TabNamed. */
    int32_t size = TabsPx(w, TABS_ICON);

    if (!icon) {
        return;
    }
    for (int32_t y = 0; y < size && y0 + y < t->height; y++) {
        for (int32_t x = 0; x < size && x0 + x < t->width; x++) {
            uint32_t *p = &t->pixels[(size_t)(y0 + y) * (size_t)t->width + (size_t)(x0 + x)];
            uint32_t over = icon[y * size + x];

            /* over is premultiplied already. */
            *p = ColorMix(*p, 0, over >> 24) + (over & 0xFFFFFF);
        }
    }
}

static void
TabsDrawTab(window *w, int at, uint32_t ink)
{
    tabs *t = w->tabs;
    const tab *one = t->list[at];
    tab_part body = { TAB_PART_TAB, at }, x = { TAB_PART_CROSS, at };
    ui_rect r = TabsRect(w, body), cross = TabsRect(w, x), text = r;
    bool on = one == t->shown, has_cross = TabsHasCross(w, at), hot = TabsPartEq(t->hover, body) || TabsPartEq(t->hover, x);
    int32_t icon = TabsPx(w, TABS_ICON);
    uint32_t alpha = on || hot ? 255 : 190;

    if (on) {
        uint32_t c = t->color, luma = ((c >> 16 & 0xFF) * 299 + (c >> 8 & 0xFF) * 587 + (c & 0xFF) * 114) / 1000;

        TabsFill(t, r, TabsPx(w, TABS_ROUND), TabsPx(w, TABS_FLARE), c, 255);
        ink = luma < 128 ? 0xFFFFFF : 0;
    } else if (hot) {
        TabsFill(t, r, TabsPx(w, TABS_ROUND), 0, ink, 18);
    }
    text.x0 += TabsPx(w, 10);
    text.x1 = (has_cross ? cross.x0 : r.x1) - TabsPx(w, 4);
    if (r.x1 - r.x0 >= TabsPx(w, TABS_ICON_SHOW) || !has_cross) {
        if (text.x0 + icon <= r.x1) {
            TabsDrawIcon(w, one->naming.fn ? "" : one->shell.icon, text.x0, r.y0 + (r.y1 - r.y0 - icon) / 2);
        }
        text.x0 += icon + TabsPx(w, 8);
    }
    TabsText(w, one->title, text, ink, alpha);
    if (has_cross) {
        if (TabsPartEq(t->hover, x)) {
            TabsFill(t, cross, TabsPx(w, 4), 0, ink, TabsPartEq(t->down, x) ? 14 : 24);
        }
        TabsSymbol(w, UI_SYMBOL_CLOSE, cross, ink, alpha);
    }
}

static void
TabsDrawButton(window *w, tab_part_kind kind, ui_symbol symbol, uint32_t ink)
{
    tabs *t = w->tabs;
    ui_rect r = TabsRect(w, (tab_part){ kind, 0 });
    bool hot = t->hover.kind == kind, held = hot && t->down.kind == kind;
    uint32_t alpha = t->focused || hot ? 255 : 110;

    if (hot && kind == TAB_PART_CLOSE) {
        TabsFill(t, r, 0, 0, TABS_RED, held ? 230 : 255);
        ink = 0xFFFFFF;
    } else if (hot) {
        TabsFill(t, r, kind == TAB_PART_NEW ? TabsPx(w, 4) : 0, 0, ink, held ? 12 : 22);
    }
    TabsSymbol(w, symbol, r, ink, held ? alpha * 3 / 4 : alpha);
}

/* A line between two tabs, unless either is lit. */
static void
TabsDrawBorder(window *w, int at, uint32_t ink)
{
    const tabs *t = w->tabs;
    bool lit = t->hover.kind == TAB_PART_TAB || t->hover.kind == TAB_PART_CROSS;
    int shown = TabsIndex(t, t->shown);
    ui_rect r = TabsRect(w, (tab_part){ TAB_PART_TAB, at });

    if (at == shown || at + 1 == shown || t->hover.kind == TAB_PART_NEW || (lit && (t->hover.at == at || t->hover.at == at + 1))) {
        return;
    }
    r.x0 = TabsPx(w, TABS_LEFT) + (at + 1) * TabsEach(w);
    r.x1 = r.x0 + TabsPx(w, 1);
    r.y0 += TabsPx(w, 8);
    r.y1 -= TabsPx(w, 8);
    TabsFill(w->tabs, r, 0, 0, ink, 36);
}

static bool
TabsFit(window *w)
{
    tabs *t = w->tabs;
    int32_t height = TabsHeight(w);
    size_t n = t->width > 0 && height > 0 ? (size_t)t->width * (size_t)height : 0;

    if (n > t->pixels_len) {
        ArenaRewind(&t->pixels_memory, 0);
        t->pixels = ArenaPush(&t->pixels_memory, n * sizeof *t->pixels);
        t->mask = ArenaPush(&t->pixels_memory, n);
        t->pixels_len = n;
    }
    t->height = height;
    return n != 0;
}

static void
TabsDraw(window *w)
{
    tabs *t = w->tabs;
    uint32_t back = t->light ? TABS_LIGHT : TABS_DARK, ink = t->light ? 0 : 0xFFFFFF;
    int shown = TabsIndex(t, t->shown);
    size_t n;

    if (!t->count || !TabsFit(w)) {
        return;
    }
    n = (size_t)t->width * (size_t)t->height;
    for (size_t i = 0; i < n; i++) {
        t->pixels[i] = back;
    }
    for (int i = 0; i < t->count; i++) {
        if (i != shown) {
            TabsDrawTab(w, i, ink);
        }
        TabsDrawBorder(w, i, ink);
    }
    TabsDrawButton(w, TAB_PART_NEW, UI_SYMBOL_NEW, ink);
    if (shown >= 0) {
        TabsDrawTab(w, shown, ink);
    }
    TabsDrawButton(w, TAB_PART_SETTINGS, UI_SYMBOL_SETTINGS, ink);
    TabsDrawButton(w, TAB_PART_MINIMIZE, UI_SYMBOL_MINIMIZE, ink);
    TabsDrawButton(w, TAB_PART_MAXIMIZE, PlatformWindowMaximized(w) ? UI_SYMBOL_RESTORE : UI_SYMBOL_MAXIMIZE, ink);
    TabsDrawButton(w, TAB_PART_CLOSE, UI_SYMBOL_CLOSE, ink);
    for (size_t i = 0; i < n; i++) {
        t->pixels[i] |= 0xFF000000;
    }
    PlatformWindowPresentTabs(w, t->pixels, (uint32_t)t->width, (uint32_t)t->height);
}

/* Take the window's scale. What was drawn for the old one goes. */
static void
TabsRescale(window *w)
{
    w->tabs->scale = PlatformWindowScale(w);
    w->tabs->icons_len = 0;
    ArenaRewind(&w->tabs->icons_memory, 0);
}

static void
TabsResize(window *w, int32_t width)
{
    w->tabs->width = width;
    TabsDraw(w);
}

static void
TabsSetColor(window *w, uint32_t color)
{
    color &= 0xFFFFFF;
    if (w->tabs->color != color) {
        w->tabs->color = color;
        TabsDraw(w);
    }
}

static void
TabsSetFocused(window *w, bool on)
{
    w->tabs->focused = on;
    TabsDraw(w);
}

static void
TabsSetLight(window *w, bool on)
{
    w->tabs->light = on;
    TabsDraw(w);
}

static void
TabsPush(window *w, event_kind kind, int at)
{
    event ev;

    memset(&ev, 0, sizeof ev);
    ev.kind = kind;
    ev.tab.at = at;
    PlatformWindowPush(w, &ev);
}

/* Light up what the mouse is over. */
static void
TabsHover(window *w)
{
    tabs *t = w->tabs;
    ui_pointer at = PlatformWindowPointer(w);
    tab_part next = TabsHit(w, at.x, at.y);

    /* The window's own buttons are held without the capture. */
    if (t->down.kind >= TAB_PART_MINIMIZE && !at.left) {
        t->down.kind = TAB_PART_NONE;
    }
    /* A held button keeps the rest dark. */
    if (t->down.kind && !TabsPartEq(next, t->down)) {
        next.kind = TAB_PART_NONE;
    }
    if (!TabsPartEq(next, t->hover)) {
        t->hover = next;
        TabsDraw(w);
    }
}

static void
TabsRelease(window *w)
{
    tabs *t = w->tabs;

    t->down.kind = TAB_PART_NONE;
    t->dragging = false;
    if (t->captured) {
        t->captured = false;
        PlatformWindowCapture(w, false);
    }
}

static void
TabsPress(window *w, int32_t x, int32_t y)
{
    tabs *t = w->tabs;
    tab_part part = TabsHit(w, x, y);

    if (part.kind == TAB_PART_NONE || part.kind == TAB_PART_GRIP) {
        return;
    }
    t->down = t->hover = part;
    t->captured = true;
    PlatformWindowCapture(w, true);
    if (part.kind == TAB_PART_TAB) {
        t->press_x = x;
        t->grab_x = x - TabsRect(w, part).x0;
        TabsPush(w, EVENT_TAB_SELECT, part.at);
    }
    TabsDraw(w);
}

/* Tabs trade places as the one in hand passes half of another. */
static void
TabsDrag(window *w, int32_t x)
{
    tabs *t = w->tabs;
    int32_t each = TabsEach(w), left = TabsPx(w, TABS_LEFT), last = left + (t->count - 1) * each;
    int to;

    if (t->down.kind != TAB_PART_TAB || t->count < 2) {
        TabsHover(w);
        return;
    }
    if (!t->dragging && abs(x - t->press_x) < TabsPx(w, TABS_DRAG)) {
        return;
    }
    t->dragging = true;
    t->drag_x = x - t->grab_x;
    t->drag_x = CLAMP(t->drag_x, left, last);
    to = (t->drag_x - left + each / 2) / each;
    if (to != t->down.at) {
        TabsMove(t, t->down.at, to);
        t->down.at = t->hover.at = to;
    }
    TabsDraw(w);
}

static void
TabsLift(window *w, int32_t x, int32_t y)
{
    tab_part down = w->tabs->down, part = TabsHit(w, x, y);

    TabsRelease(w);
    if (TabsPartEq(part, down) && part.kind == TAB_PART_NEW) {
        TabsPush(w, EVENT_TAB_PICK, 0);
    } else if (TabsPartEq(part, down) && part.kind == TAB_PART_SETTINGS) {
        TabsPush(w, EVENT_SETTINGS_OPEN, 0);
    } else if (TabsPartEq(part, down) && part.kind == TAB_PART_CROSS) {
        TabsPush(w, EVENT_TAB_CLOSE, part.at);
    }
    TabsHover(w);
    TabsDraw(w);
}

static void
TabsMiddle(window *w, int32_t x, int32_t y)
{
    tab_part part = TabsHit(w, x, y);

    if (part.kind == TAB_PART_TAB || part.kind == TAB_PART_CROSS) {
        TabsPush(w, EVENT_TAB_CLOSE, part.at);
    }
}

/* The window's own buttons, for platforms that must act on them. */
static void
TabsHold(window *w, tab_part_kind kind)
{
    w->tabs->down = w->tabs->hover = (tab_part){ kind, 0 };
    TabsDraw(w);
}

/* Whether that was a click on the button held. */
static bool
TabsLetGo(window *w, tab_part_kind kind)
{
    bool held = kind && w->tabs->down.kind == kind;

    w->tabs->down.kind = TAB_PART_NONE;
    TabsDraw(w);
    return held;
}
#endif
