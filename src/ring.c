#include "ring.h"
#include "simd.h"

typedef char ring_run_is_12_bytes[sizeof(run) == 12 ? 1 : -1];

static inline uint8_t
RunScreen(run r)
{
    return (uint8_t)((r.flags >> RUN_SCREEN_SHIFT) & 1);
}

static inline uint16_t
RunPlain(run r)
{
    return (uint16_t)(r.flags >> RUN_PLAIN_SHIFT);
}

static inline run
RunMake(run_kind kind, run_role role, uint16_t flags, uint32_t off, uint32_t len)
{
    return (run){ (uint8_t)kind, (uint8_t)role, flags, off, len };
}

static int
RingReserveBounded(void **ptr, size_t *cap, size_t len, size_t extra, size_t limit, size_t size)
{
    size_t need = len + extra;
    size_t grow = *cap * 2 > 64 ? *cap * 2 : 64;
    void *p;

    if (need <= *cap) {
        return 0;
    }
    grow = grow > need ? grow : need;
    grow = grow < limit ? grow : limit;
    p = realloc(*ptr, grow * size);
    if (!p) {
        return -1;
    }
    *ptr = p;
    *cap = grow;
    return 0;
}

static int
RingPreparserInit(preparser *p)
{
    memset(p, 0, sizeof *p);
    p->csi_ok = true;
    p->runs = malloc(1024 * sizeof *p->runs);
    if (!p->runs) {
        return -1;
    }
    p->runs_cap = 1024;
    return 0;
}

static void
RingPreparserFree(preparser *p)
{
    free(p->runs);
    free(p->csis);
    free(p->csi_params);
    free(p->csi_subs);
    memset(p, 0, sizeof *p);
}

static size_t
RingPreparserMetadataCapacity(const preparser *p)
{
    return p->runs_cap * sizeof(run) + p->csis_cap * sizeof(csi_head) + p->csi_params_cap * sizeof(csi_param) +
           p->csi_subs_cap * sizeof(uint32_t);
}

static inline csi_seq
RingPreparserCsiAt(const preparser *p, size_t k)
{
    csi_head h = p->csis[k];

    return (csi_seq){ h.private_bytes, h.final, p->csi_params + h.params, h.n, p->csi_subs + h.subs, h.n_subs };
}

static bool
RingPreparserOverwrite(preparser *p, size_t index, const preparse_overwrite *o)
{
    size_t pos = 0, previous = 0, cut = 0;

    if (!p->prune || p->runs[index].kind != RUN_TEXT || o->col != 0) {
        return false;
    }
    while (pos < o->bytes.len) {
        size_t n = SimdSkipOutRange((str){ o->bytes.ptr + pos, o->bytes.len - pos }, 0x20, 0x7E);
        size_t avail = pos == 0 ? (o->cols > o->col ? (size_t)(o->cols - o->col) : 0) : o->cols;

        if (n < PREPARSE_MIN_UPDATE || n >= avail || n < previous) {
            break;
        }
        if (pos) {
            cut = pos - 1;
        }
        previous = n;
        pos += n;
        if (pos == o->bytes.len || o->bytes.ptr[pos] != '\r') {
            break;
        }
        pos++;
    }
    if (!cut) {
        return false;
    }
    *o->cut = cut;
    p->overwrite_proofs++;
    return true;
}

static __attribute__((noinline)) void
RingPreparserPrepareVisibility(preparser *p)
{
    uint32_t need = p->rows ? 2u * p->rows - 1 : 0;
    uint8_t remaining = p->barriers;
    uint32_t lfs[2] = { 0, 0 };
    size_t i = p->runs_len;

    p->visibility_ready = true;
    for (int k = 0; k < 2; k++) {
        if (p->scroll_lfs[k] >= need) {
            remaining |= (uint8_t)(1u << k);
        }
    }
    remaining &= p->screens;
    while (i > 0 && remaining) {
        run r = p->runs[--i];
        uint8_t screen = RunScreen(r);
        uint8_t bit = (uint8_t)(1u << screen);
        uint8_t kills = 0;

        switch (r.role) {
        case ROLE_LF:
            if (!(r.flags & RUN_SCROLLS)) {
                lfs[screen] = 0;
            } else if (++lfs[screen] >= need) {
                kills = bit;
            }
            break;
        case ROLE_MOTION:
            lfs[screen] = 0;
            break;
        case ROLE_BARRIER:
            kills = bit;
            break;
        case ROLE_BARRIER_ALT:
            kills = 2;
            break;
        case ROLE_BARRIER_ALL:
            kills = 3;
            break;
        default:
            break;
        }
        for (int k = 0; k < 2; k++) {
            if (kills & remaining & (1u << k)) {
                p->cut[k] = (uint32_t)i;
            }
        }
        remaining &= (uint8_t)~kills;
        if (r.flags & RUN_MOVES) {
            lfs[screen] = 0;
        }
        if (r.flags & RUN_RESETS) {
            lfs[0] = lfs[1] = 0;
        }
    }
}

static inline bool
RingPreparserIsSpanObsolete(preparser *p, size_t index, const preparse_overwrite *overwrite)
{
    run span;

    if (overwrite) {
        return RingPreparserOverwrite(p, index, overwrite);
    }
    span = p->runs[index];
    if ((span.kind != RUN_TEXT && span.role != ROLE_LF) || !p->prune || p->blind) {
        return false;
    }
    if (!p->visibility_ready) {
        RingPreparserPrepareVisibility(p);
    }
    return index < p->cut[RunScreen(span)];
}

static bool
RingPreparserProofIsCold(const preparser *p, size_t index)
{
    run r = p->runs[index];

    return p->prune && !p->blind && !p->visibility_ready && (r.kind == RUN_TEXT || r.role == ROLE_LF);
}

static inline void
RingScanPushAt(preparse_scan *st, run r)
{
    preparser *p = st->parser;

    st->home = false;
    p->runs[p->runs_len++] = r;
    if (st->track_visibility) {
        uint8_t screen = RunScreen(r);

        p->screens |= (uint8_t)(1u << screen);
        switch (r.role) {
        case ROLE_LF:
            if (r.flags & RUN_SCROLLS) {
                p->scroll_lfs[screen]++;
            }
            break;
        case ROLE_BARRIER:
            p->barriers |= (uint8_t)(1u << screen);
            break;
        case ROLE_BARRIER_ALT:
            p->barriers |= 2;
            break;
        case ROLE_BARRIER_ALL:
            p->barriers = 3;
            break;
        default:
            break;
        }
    }
}

static inline void
RingScanPush(preparse_scan *st, run r)
{
    r.flags = (uint16_t)((r.flags & ~RUN_SCREEN) | (unsigned)st->screen << RUN_SCREEN_SHIFT);
    RingScanPushAt(st, r);
}

static void
RingScanEsc(preparse_scan *st, run *ev, str bytes)
{
    uint8_t final = (uint8_t)bytes.ptr[bytes.len - 1];

    if (bytes.len == 2) {
        switch (final) {
        case '8':
            ev->flags |= RUN_MOVES;
            st->origin_off = false;
            break;
        case 'D':
        case 'E':
            ev->role = ROLE_LF;
            if (st->full[st->screen]) {
                ev->flags |= RUN_SCROLLS;
            }
            break;
        case 'M':
            ev->role = ROLE_MOTION;
            break;
        case 'c':
            ev->role = ROLE_BARRIER_ALL;
            st->screen = 0;
            st->full[0] = st->full[1] = true;
            st->origin_off = true;
            st->rwrap = true;
            break;
        default:
            break;
        }
    } else if (bytes.ptr[1] == '#' && final == '8') {
        ev->flags |= RUN_MOVES;
    }
}

static void
RingScanClassify(preparse_scan *st, run base, str bytes)
{
    base.role = ROLE_OTHER;
    base.flags = (uint16_t)((base.flags & ~RUN_SCREEN) | (unsigned)st->screen << RUN_SCREEN_SHIFT);
    if (st->track_visibility && base.kind == RUN_ESC) {
        RingScanEsc(st, &base, bytes);
    }
    RingScanPushAt(st, base);
}

static void
RingScanDecset(preparse_scan *st, run *ev, const csi_seq *q)
{
    bool set = q->final == 'h';
    bool clears = false, switched = false;
    uint8_t screen = st->screen;

    for (size_t i = 0; i < q->params_len; i++) {
        uint32_t n = q->params[i].value;

        switch (n) {
        case 1049:
        case 1047:
        case 47:
            if (n == 1049 && set && screen == 0) {
                clears = true;
            }
            if (n == 1049 && !set) {
                st->origin_off = false;
            }
            screen = set;
            switched = true;
            ev->flags |= RUN_RESETS;
            break;
        case 1048:
            if (!set) {
                ev->flags |= RUN_RESETS;
                st->origin_off = false;
            }
            break;
        case 6:
            st->origin_off = !set;
            ev->flags |= RUN_MOVES;
            break;
        case 45:
            st->rwrap = set;
            break;
        default:
            break;
        }
    }
    if (clears) {
        ev->role = ROLE_BARRIER_ALT;
    }
    if (switched) {
        st->screen = screen;
    }
}

static inline bool
RingScanCsi(preparse_scan *st, run *ev, const csi_seq *q)
{
    uint32_t p0;
    csi_region region;

    ev->role = ROLE_OTHER;
    if (!q->final) {
        return false;
    }
    p0 = CsiSeqValue(q, 0);
    switch (q->private_bytes) {
    case 0:
        switch (q->final) {
        case 'H':
        case 'f':
            ev->role = ROLE_MOTION;
            ev->flags |= RUN_MOVES;
            return p0 <= 1 && CsiSeqValue(q, 1) <= 1;
        case 'A':
        case 'F':
        case 'd':
        case 'L':
        case 'M':
        case 'S':
        case 'T':
            ev->role = ROLE_MOTION;
            break;
        case 'J':
            if (p0 == 2 || (p0 == 0 && st->home && st->origin_off)) {
                ev->role = ROLE_BARRIER;
            }
            break;
        case 'r':
            if (CsiRegionOf(CsiSat16(p0), CsiSat16(CsiSeqValue(q, 1)), st->rows, &region)) {
                ev->flags |= RUN_MOVES;
                st->full[st->screen] = CsiRegionFull(region, st->rows);
            }
            break;
        case 'u':
            ev->flags |= RUN_MOVES;
            st->origin_off = false;
            break;
        case 't':
            if (p0 == 8) {
                ev->flags |= RUN_MOVES;
            }
            break;
        default:
            break;
        }
        break;
    case '$':
        if (q->final == 'v') {
            ev->role = ROLE_MOTION;
        }
        break;
    case '!':
        ev->flags |= RUN_MOVES;
        if (q->final == 'p') {
            st->origin_off = true;
            st->rwrap = true;
            st->full[st->screen] = true;
        }
        break;
    case '?':
        if (q->final == 'h' || q->final == 'l') {
            RingScanDecset(st, ev, q);
        } else if (q->final == 'r') {
            st->parser->blind = true;
        }
        break;
    default:
        break;
    }
    return false;
}

static inline void
RingScanCsiRun(preparse_scan *st, uint32_t off, uint32_t len, const csi_seq *q)
{
    run r = RunMake(RUN_CSI, ROLE_OTHER, (uint16_t)((unsigned)st->screen << RUN_SCREEN_SHIFT), off, len);
    bool home = st->track_visibility ? RingScanCsi(st, &r, q) : false;

    RingScanPushAt(st, r);
    st->home = home;
}

static bool
RingStringEnd(str slice, size_t from, size_t *end)
{
    size_t idx = from;

    while (idx < slice.len) {
        idx += SimdSkipEqualEither((str){ slice.ptr + idx, slice.len - idx }, 0x07, 0x1B);
        if (idx >= slice.len) {
            return false;
        }
        if (slice.ptr[idx] == 0x07) {
            *end = idx + 1;
            return true;
        }
        if (idx + 1 < slice.len && slice.ptr[idx + 1] == '\\') {
            *end = idx + 2;
            return true;
        }
        idx++;
    }
    return false;
}

static preparse_extent
RingSeqExtent(str rest)
{
    uint32_t len = (uint32_t)rest.len;
    uint32_t i = 1;
    size_t at;

    if (len < 2) {
        return (preparse_extent){ len, RUN_ESC, false, false };
    }
    switch (rest.ptr[1]) {
    case ']':
    case 'P':
    case '_':
    case '^':
    case 'X': {
        run_kind kind = rest.ptr[1] == ']' ? RUN_OSC : RUN_STR;

        if (!RingStringEnd(rest, 2, &at)) {
            return (preparse_extent){ len, kind, false, true };
        }
        return (preparse_extent){ (uint32_t)at, kind, true, true };
    }
    default:
        while (i < len && (uint8_t)rest.ptr[i] >= 0x20 && (uint8_t)rest.ptr[i] <= 0x2F) {
            i++;
        }
        if (i >= len) {
            return (preparse_extent){ len, RUN_ESC, false, false };
        }
        return (preparse_extent){ i + 1, RUN_ESC, true, false };
    }
}

static uint32_t
RingUtf8Tail(const uint8_t *bytes, size_t n)
{
    for (size_t back = 1; back <= (n < 4 ? n : 4); back++) {
        uint8_t b = bytes[n - back];

        if ((b & 0xC0) == 0x80) {
            continue;
        }
        if (b < 0xC0) {
            return 0;
        }
        return back < SimdUtf8SeqLen(b) ? (uint32_t)back : 0;
    }
    return 0;
}

static bool
RingPreparserCsiFailed(preparser *p)
{
    p->csi_ok = false;
    return false;
}

static __attribute__((noinline)) bool
RingPreparserGrowCsi(preparser *p)
{
    if (!p->csi_ok) {
        return false;
    }
    if (RingReserveBounded((void **)&p->csis, &p->csis_cap, p->csis_len, 1, PREPARSE_MAX_CSIS, sizeof *p->csis) ||
        RingReserveBounded((void **)&p->csi_params, &p->csi_params_cap, p->csi_params_len, CSI_PARAM_SLOTS,
                           PREPARSE_MAX_CSI_PARAMS, sizeof *p->csi_params) ||
        RingReserveBounded((void **)&p->csi_subs, &p->csi_subs_cap, p->csi_subs_len, CSI_MAX_SUBS,
                           PREPARSE_MAX_CSI_SUBS, sizeof *p->csi_subs)) {
        return RingPreparserCsiFailed(p);
    }
    return true;
}

static inline bool
RingPreparserReserveCsi(preparser *p)
{
    if (p->csi_ok && p->csis_len < p->csis_cap && p->csi_params_cap - p->csi_params_len >= CSI_PARAM_SLOTS &&
        p->csi_subs_cap - p->csi_subs_len >= CSI_MAX_SUBS) {
        return true;
    }
    return RingPreparserGrowCsi(p);
}

static inline void
RingPreparserRecordCsi(preparser *p, const csi_seq *q)
{
    p->csis[p->csis_len++] = (csi_head){
        q->private_bytes,     (uint32_t)p->csi_params_len, (uint32_t)p->csi_subs_len, q->final,
        (uint8_t)q->params_len, (uint8_t)q->subs_len,
    };
    p->csi_params_len += q->params_len;
    p->csi_subs_len += q->subs_len;
}

static inline bool
RingPreparserEscape(preparser *p, preparse_scan *st, str slice, uint32_t start, uint32_t *i, preparse_result *out)
{
    str rest = { slice.ptr + *i, slice.len - *i };
    preparse_extent seq;

    if (rest.len >= 2 && rest.ptr[1] == '[') {
        bool ok;
        csi_scanned r;

        if (p->csi_ok && (p->csis_len == PREPARSE_MAX_CSIS ||
                          p->csi_params_len + CSI_PARAM_SLOTS > PREPARSE_MAX_CSI_PARAMS ||
                          p->csi_subs_len + CSI_MAX_SUBS > PREPARSE_MAX_CSI_SUBS)) {
            *out = (preparse_result){ .held = (uint32_t)rest.len, .retry = true };
            return true;
        }
        ok = RingPreparserReserveCsi(p);
        r = ok ? CsiScanTo(rest, p->csi_params + p->csi_params_len, p->csi_subs + p->csi_subs_len)
               : CsiScan(rest, &p->csi_spare);
        if (!r.len) {
            *out = (preparse_result){ .held = rest.len <= PREPARSE_MAX_HOLD ? (uint32_t)rest.len : 0 };
            return true;
        }
        if (ok) {
            RingPreparserRecordCsi(p, &r.seq);
        }
        RingScanCsiRun(st, start + *i, r.len, &r.seq);
        *i += r.len;
        return false;
    }
    seq = RingSeqExtent(rest);
    if (!seq.complete) {
        if (seq.string) {
            *out = (preparse_result){ .has_stream = true,
                                      .stream = RunMake(seq.kind, ROLE_OTHER, 0, start + *i, (uint32_t)rest.len) };
            return true;
        }
        *out = (preparse_result){ .held = rest.len <= PREPARSE_MAX_HOLD ? (uint32_t)rest.len : 0 };
        return true;
    }
    RingScanClassify(st, RunMake(seq.kind, ROLE_OTHER, 0, start + *i, seq.len), (str){ rest.ptr, seq.len });
    *i += seq.len;
    return false;
}

static preparse_result
RingPreparserScan(preparser *p, str slice, uint32_t start, run_view view, const preparse_initial *initial)
{
    preparse_scan st = {
        .parser = p,
        .rows = view.rows,
        .screen = view.alt,
        .full = { view.full_region[0], view.full_region[1] },
        .origin_off = !view.origin,
        .rwrap = view.reverse_wrap,
        .track_visibility = p->prune,
    };
    const uint8_t *b = (const uint8_t *)slice.ptr;
    uint32_t to_read = (uint32_t)slice.len;
    uint32_t i = 0;
    preparse_result out = { 0 };

    p->runs_len = 0;
    p->csis_len = 0;
    p->csi_params_len = 0;
    p->csi_subs_len = 0;
    p->csi_ok = true;
    p->blind = false;
    p->screens = 0;
    p->barriers = 0;
    p->scroll_lfs[0] = p->scroll_lfs[1] = 0;
    if (initial) {
        RingScanClassify(&st, initial->run, initial->bytes);
    }
    while (i < to_read) {
        uint32_t text_start = i;
        text_scan t;
        uint16_t plain;
        uint8_t c;

        if (p->runs_len + 2 > PREPARSE_MAX_RUNS ||
            RingReserveBounded((void **)&p->runs, &p->runs_cap, p->runs_len, 2, PREPARSE_MAX_RUNS, sizeof *p->runs)) {
            return (preparse_result){ .held = to_read - i, .retry = true };
        }
        if (b[i] == 0x1B) {
            if (RingPreparserEscape(p, &st, slice, start, &i, &out)) {
                return out;
            }
            continue;
        }
        if (st.rwrap) {
            t = SimdScanText((str){ slice.ptr + i, to_read - i }, STR("\x08\x0A\x0B\x0C\x0E\x0F\x1B"));
        } else {
            t = SimdScanText((str){ slice.ptr + i, to_read - i }, STR("\x0A\x0B\x0C\x0E\x0F\x1B"));
        }
        i += t.stop;
        plain = (uint16_t)((t.plain < RUN_MAX_PLAIN ? t.plain : RUN_MAX_PLAIN) << RUN_PLAIN_SHIFT);
        if (i >= to_read) {
            uint32_t cut = RingUtf8Tail(b + text_start, i - text_start);

            if (i - cut > text_start) {
                RingScanPush(&st, RunMake(RUN_TEXT, ROLE_OTHER, plain, start + text_start, i - cut - text_start));
            }
            return (preparse_result){ .held = cut };
        }
        if (i > text_start) {
            RingScanPush(&st, RunMake(RUN_TEXT, ROLE_OTHER, plain, start + text_start, i - text_start));
        }
        c = b[i];
        if (c != 0x1B) {
            bool lf = c >= 0x0A && c <= 0x0C;
            run_role role = lf ? ROLE_LF : c == 0x08 ? ROLE_MOTION : ROLE_OTHER;

            RingScanPush(&st, RunMake(RUN_C0, role, lf && st.full[st.screen] ? RUN_SCROLLS : 0, start + i, 1));
            i++;
            continue;
        }
        if (RingPreparserEscape(p, &st, slice, start, &i, &out)) {
            return out;
        }
    }
    return out;
}

static preparse_result
RingPreparserPrepare(preparser *p, str slice, uint32_t start, run_view view, bool prune,
                     const preparse_initial *initial)
{
    p->prune = prune;
    p->rows = view.rows;
    p->visibility_ready = false;
    p->cut[0] = p->cut[1] = 0;
    return RingPreparserScan(p, slice, start, view, initial);
}

static int
RingCreate(ring *r, size_t capacity)
{
    memset(r, 0, sizeof *r);
    if (!capacity || (capacity & (capacity - 1))) {
        return -1;
    }
    if (RingPreparserInit(&r->preparser)) {
        return -1;
    }
    r->storage = PlatformMirrorMap(capacity);
    if (!r->storage) {
        RingPreparserFree(&r->preparser);
        return -1;
    }
    r->capacity = capacity;
    r->max_stream = RING_DEFAULT_MAX_STREAM;
    return 0;
}

static void
RingDestroy(ring *r)
{
    PlatformMirrorUnmap(r->storage, r->capacity);
    RingPreparserFree(&r->preparser);
    free(r->stream);
    memset(r, 0, sizeof *r);
}

static inline size_t
RingFreeSpace(const ring *r)
{
    return (size_t)(r->capacity - (r->head - r->tail));
}

static inline bool
RingUnderPressure(const ring *r)
{
    return RingFreeSpace(r) < r->capacity / 4;
}

static bool
RingPending(const ring *r)
{
    if (r->open && r->open_state.closed) {
        return true;
    }
    if (r->head == r->tail) {
        return false;
    }
    return !(r->hold_at_head && r->head == r->hold_at_head);
}

static inline uint8_t *
RingReadDest(ring *r, size_t *cap)
{
    *cap = RingFreeSpace(r);
    return r->storage + (r->head & (r->capacity - 1));
}

static void
RingCommitRead(ring *r, size_t n)
{
    r->head += n;
}

static void
RingAppend(ring *r, str src)
{
    size_t cap;
    uint8_t *dst = RingReadDest(r, &cap);

    memcpy(dst, src.ptr, src.len);
    RingCommitRead(r, src.len);
}

static int
RingStreamReserve(ring *r, size_t need)
{
    uint8_t *p;

    if (need <= r->stream_cap) {
        return 0;
    }
    p = realloc(r->stream, need);
    if (!p) {
        return -1;
    }
    r->stream = p;
    r->stream_cap = need;
    return 0;
}

static void
RingAppendStream(ring *r, str bytes)
{
    ring_stream_state *sp = &r->open_state;
    size_t need;

    if (sp->discard) {
        return;
    }
    need = r->stream_len + bytes.len;
    if (r->stream_len - sp->base + bytes.len > r->max_stream ||
        (need > r->stream_cap &&
         RingStreamReserve(r, need > r->stream_cap * 2 ? need : r->stream_cap * 2) &&
         RingStreamReserve(r, need))) {
        sp->discard = true;
        r->stream_len = sp->base;
        return;
    }
    memcpy(r->stream + r->stream_len, bytes.ptr, bytes.len);
    r->stream_len = need;
}

static void
RingOpenStream(ring *r, str bytes, run_kind kind)
{
    r->open = true;
    r->open_state = (ring_stream_state){ kind, r->stream_len, bytes.ptr[bytes.len - 1] == 0x1B, false, false };
    RingAppendStream(r, bytes);
}

static bool
RingFinishStream(ring *r, preparse_initial *out)
{
    ring_stream_state done = r->open_state;
    str bytes;

    r->open = false;
    if (done.discard) {
        return false;
    }
    bytes = (str){ (const char *)r->stream + done.base, r->stream_len - done.base };
    *out = (preparse_initial){ RunMake(done.kind, ROLE_OTHER, RUN_STREAM, (uint32_t)done.base, (uint32_t)bytes.len),
                               bytes };
    return true;
}

static ring_stream_result
RingContinueStream(ring *r, str slice)
{
    ring_stream_state *sp = &r->open_state;
    ring_stream_result res = { 0 };
    size_t end;
    bool found;
    size_t take;

    if (sp->closed) {
        res.has_initial = RingFinishStream(r, &res.initial);
        return res;
    }
    if (sp->esc && slice.len && slice.ptr[0] == '\\') {
        end = 1;
        found = true;
    } else {
        found = RingStringEnd(slice, 0, &end);
    }
    take = found ? end : slice.len;
    sp->esc = !found && slice.len && slice.ptr[slice.len - 1] == 0x1B;
    RingAppendStream(r, (str){ slice.ptr, take });
    if (!found) {
        res.consumed = (uint32_t)slice.len;
        return res;
    }
    res.consumed = (uint32_t)take;
    res.has_initial = RingFinishStream(r, &res.initial);
    return res;
}

static uint8_t *
RingDirectDest(ring *r, size_t *want_out)
{
    ring_stream_state *sp = &r->open_state;
    size_t len, room, want;

    if (!r->open || sp->closed || sp->discard || r->head != r->tail) {
        return NULL;
    }
    len = r->stream_len - sp->base;
    room = (r->max_stream > len ? r->max_stream - len : 0) + 2;
    want = room < r->capacity ? room : r->capacity;
    if (want > (len > 4096 ? len : 4096)) {
        want = len > 4096 ? len : 4096;
    }
    if (r->stream_cap - r->stream_len < want) {
        size_t grown = r->stream_len + want > r->stream_cap * 2 ? r->stream_len + want : r->stream_cap * 2;

        if (grown > r->stream_len + room) {
            grown = r->stream_len + room;
        }
        if (RingStreamReserve(r, grown)) {
            return NULL;
        }
    }
    *want_out = want;
    return r->stream + r->stream_len;
}

static void
RingStreamRead(ring *r, size_t n)
{
    ring_stream_state *sp = &r->open_state;
    size_t at = r->stream_len;
    const uint8_t *fresh = r->stream + at;
    size_t end = 0;
    bool found;
    size_t take;
    size_t off;

    if (sp->esc && fresh[0] == '\\') {
        end = 1;
        found = true;
    } else {
        found = RingStringEnd((str){ (const char *)fresh, n }, 0, &end);
    }
    take = found ? end : n;
    sp->esc = !found && fresh[n - 1] == 0x1B;
    if (at - sp->base + take > r->max_stream) {
        sp->discard = true;
        r->stream_len = sp->base;
    } else {
        r->stream_len = at + take;
    }
    if (!found) {
        return;
    }
    if (sp->discard) {
        r->open = false;
    } else {
        sp->closed = true;
    }
    if (n == end) {
        return;
    }
    off = (size_t)(r->head & (r->capacity - 1));
    memcpy(r->storage + off, fresh + end, n - end);
    r->head += n - end;
}

static uint8_t *
RingTakeStream(ring *r, size_t off, size_t len)
{
    uint8_t *buf = r->stream;
    size_t cap = r->stream_cap;

    if (r->open || len < r->capacity / 2 || off + len != r->stream_len) {
        return NULL;
    }
    r->stream = NULL;
    r->stream_len = 0;
    r->stream_cap = 0;
    if (cap - (off + len) > cap / 8) {
        uint8_t *small = realloc(buf, off + len);

        if (small) {
            buf = small;
        }
    }
    return buf;
}

static void
RingCompactStream(ring *r)
{
    ring_stream_state *st = &r->open_state;
    size_t rest;

    if (!r->open || !st->base) {
        return;
    }
    rest = r->stream_len - st->base;
    memmove(r->stream, r->stream + st->base, rest);
    r->stream_len = rest;
    st->base = 0;
}

static void
RingTidyStream(ring *r)
{
    if (r->open) {
        RingCompactStream(r);
        return;
    }
    if (r->stream_cap > RING_STREAM_KEEP) {
        free(r->stream);
        r->stream = NULL;
        r->stream_cap = 0;
    }
    r->stream_len = 0;
}

static preparse_result
RingScan(ring *r, run_view view, ring_drain kind)
{
    uint32_t to_read = (uint32_t)(r->head - r->tail);
    uint32_t start = (uint32_t)(r->tail & (r->capacity - 1));
    str slice = { (const char *)r->storage + start, to_read };
    ring_stream_result prev = { 0 };

    if (r->open) {
        prev = RingContinueStream(r, slice);
    }
    r->tail += prev.consumed;
    return RingPreparserPrepare(&r->preparser, (str){ slice.ptr + prev.consumed, slice.len - prev.consumed },
                                start + prev.consumed, view, kind == DRAIN_PRESSURE && !r->exact,
                                prev.has_initial ? &prev.initial : NULL);
}

static bool
RingCanPauseBefore(const ring *r, run next)
{
    size_t start = (size_t)(r->tail & (r->capacity - 1));
    size_t before = ((size_t)next.off - start) & (r->capacity - 1);

    return r->tail + before >= r->pause_tail;
}

static void
RingDrainRuns(ring *r, ring_sink sink, ring_drain kind)
{
    while (RingPending(r)) {
        preparse_result result = RingScan(r, sink.view(sink.ctx), kind);
        const run *runs = r->preparser.runs;
        size_t n = r->preparser.runs_len;

        if (n) {
            ring_batch batch = { r, runs, n, false };
            size_t consumed = sink.feed(sink.ctx, &batch);

            r->fed = r->fed || consumed;
            if (consumed < n) {
                run next = runs[consumed];
                size_t start = (size_t)(r->tail & (r->capacity - 1));

                r->tail += ((size_t)next.off - start) & (r->capacity - 1);
                r->hold_at_head = 0;
                RingTidyStream(r);
                if (!consumed || (!result.retry && !RingUnderPressure(r))) {
                    return;
                }
                continue;
            }
        }
        if (result.has_stream) {
            RingOpenStream(r, (str){ (const char *)r->storage + result.stream.off, result.stream.len },
                           (run_kind)result.stream.kind);
        }
        r->tail = r->head - result.held;
        r->hold_at_head = result.held && !result.retry ? r->head : 0;
        RingTidyStream(r);
        if (!result.retry) {
            return;
        }
    }
}

static void
RingDrain(ring *r, ring_sink sink, ring_drain kind)
{
    r->retain_live = kind == DRAIN_PRESSURE && !r->exact && RingUnderPressure(r);
    r->pause_tail = r->tail + r->capacity / 4;
    RingDrainRuns(r, sink, kind);
    r->retain_live = false;
    r->pause_tail = 0;
}

static void
RingFeedAll(ring *r, ring_sink sink, str bytes)
{
    while (bytes.len) {
        size_t n;

        if (!RingFreeSpace(r)) {
            RingDrain(r, sink, DRAIN_PRESSURE);
        }
        n = RingFreeSpace(r) < bytes.len ? RingFreeSpace(r) : bytes.len;
        RingAppend(r, (str){ bytes.ptr, n });
        bytes.ptr += n;
        bytes.len -= n;
        if (RingUnderPressure(r)) {
            RingDrain(r, sink, DRAIN_PRESSURE);
        }
    }
    RingDrain(r, sink, DRAIN_FRAME);
}

static int
RingTimeoutMs(uint64_t remaining_ns)
{
    uint64_t ms = (remaining_ns + 999999) / 1000000;

    return (int)(ms < 1 ? 1 : ms > 1000 ? 1000 : ms);
}

static int
RingReadSource(ring *r, ring_source source, ring_read_options options, const ring_sink *sink)
{
    uint64_t period = 1000000000ull / (options.hz ? options.hz : 1);
    uint64_t start = PlatformTime();
    bool idle = false, read_any = false, read_after_idle = false;

    for (;;) {
        size_t cap = 0;
        uint8_t *dest;
        bool direct;
        int n;

        if (RingUnderPressure(r)) {
            if (!sink) {
                return 0;
            }
            RingDrain(r, *sink, DRAIN_PRESSURE);
        }
        dest = RingDirectDest(r, &cap);
        direct = dest != NULL;
        if (!direct) {
            dest = RingReadDest(r, &cap);
        }
        if (!cap) {
            return 0;
        }
        n = source.read(source.ctx, (char *)dest, cap);
        if (n == PTY_WOULD_BLOCK) {
            uint64_t elapsed;

            if (options.interactive && read_after_idle) {
                return 0;
            }
            if (options.interactive && !read_any) {
                idle = true;
            }
            elapsed = PlatformTime() - start;
            if (elapsed >= period) {
                return 0;
            }
            if (options.pump) {
                uint64_t t0 = PlatformTime();

                source.wait(source.ctx, true, RingTimeoutMs(period - elapsed));
                options.pump(options.pump_ctx);
                if (options.pump_floods && PlatformTime() - t0 < 200000) {
                    uint64_t elapsed2 = PlatformTime() - start;

                    if (elapsed2 >= period) {
                        return 0;
                    }
                    source.wait(source.ctx, false, RingTimeoutMs(period - elapsed2));
                }
            } else {
                source.wait(source.ctx, false, RingTimeoutMs(period - elapsed));
            }
            continue;
        }
        if (n <= 0) {
            return -1;
        }
        if (options.interactive) {
            read_any = true;
            if (idle) {
                read_after_idle = true;
            }
        }
        if (direct) {
            RingStreamRead(r, (size_t)n);
            continue;
        }
        RingCommitRead(r, (size_t)n);
    }
}

static inline str
RingBatchBytes(const ring_batch *b, run r)
{
    const uint8_t *src = (r.flags & RUN_STREAM) ? b->ring->stream : b->ring->storage;

    return (str){ (const char *)src + r.off, r.len };
}

static inline bool
RingBatchStep(ring_batch *b, size_t index, bool *ghost)
{
    ring *rg = b->ring;
    run r = b->runs[index];
    bool dead = RingPreparserIsSpanObsolete(&rg->preparser, index, NULL);

    if (rg->retain_live) {
        if (!dead && (r.kind == RUN_TEXT || r.role == ROLE_LF) && (b->obsolete_prefix || RingCanPauseBefore(rg, r))) {
            return false;
        }
        b->obsolete_prefix = b->obsolete_prefix || dead;
    }
    *ghost = dead;
    return true;
}

static bool
RingBatchRetainsLive(const ring_batch *b)
{
    return b->ring->retain_live;
}

static uint8_t *
RingBatchTakeStream(const ring_batch *b, run r)
{
    if (!(r.flags & RUN_STREAM)) {
        return NULL;
    }
    return RingTakeStream(b->ring, r.off, r.len);
}

static bool
RingBatchOverwritten(const ring_batch *b, size_t index, preparse_overwrite query)
{
    return RingPreparserIsSpanObsolete(&b->ring->preparser, index, &query);
}

static inline bool
RingBatchCsi(const ring_batch *b, size_t k, csi_seq *out)
{
    const preparser *p = &b->ring->preparser;

    if (!p->csi_ok) {
        return false;
    }
    *out = RingPreparserCsiAt(p, k);
    return true;
}

static bool
RingBatchCsiCount(const ring_batch *b, size_t *count)
{
    const preparser *p = &b->ring->preparser;

    if (!p->csi_ok) {
        return false;
    }
    *count = p->csis_len;
    return true;
}
