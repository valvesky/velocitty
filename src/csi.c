#include "csi.h"
#include "vt.h"

static const uint8_t csi_char_map[256] = {
    ['0' ... '9'] = CSI_CHAR_DIGIT,
    [';'] = CSI_CHAR_SEMI,
    [':'] = CSI_CHAR_COLON,
    [0x20 ... 0x2F] = CSI_CHAR_COLLECT,
    [0x3C ... 0x3F] = CSI_CHAR_COLLECT,
    [0x40 ... 0x7E] = CSI_CHAR_FINAL,
};

static inline uint32_t
CsiSeqValue(const csi_seq *s, size_t i)
{
    return i < s->params_len ? s->params[i].value : 0;
}

static inline const uint32_t *
CsiSeqSubs(const csi_seq *s, csi_param p, size_t *len)
{
    *len = p.sub_len;
    return s->subs + p.sub_off;
}

static bool
CsiRegionOf(uint16_t top, uint16_t bottom, uint16_t rows, csi_region *out)
{
    csi_region r = { top ? top : 1, bottom ? bottom : rows };

    if (r.top > r.bottom || r.bottom > rows) {
        return false;
    }
    *out = r;
    return true;
}

static bool
CsiRegionFull(csi_region r, uint16_t rows)
{
    return r.top == 1 && r.bottom == rows;
}

static inline uint32_t
CsiParam(const csi_param *params, size_t len, size_t idx, uint32_t def)
{
    if (idx >= len || !params[idx].value) {
        return def;
    }
    return params[idx].value;
}

static inline uint16_t
CsiSat16(uint32_t v)
{
    return (uint16_t)(v < 65535 ? v : 65535);
}

static uint32_t
CsiPrivates(const char *chars)
{
    uint32_t v = 0;

    for (unsigned i = 0; chars[i] && i < 4; i++) {
        v |= (uint32_t)(uint8_t)chars[i] << (8 * i);
    }
    return v;
}

static __attribute__((noinline)) void
CsiAddSub(csi_param *p, uint32_t *subs, size_t *ns, uint32_t val)
{
    if (p->sub_len >= CSI_MAX_PARAM_SUBS || *ns >= CSI_MAX_SUBS) {
        return;
    }
    if (!p->sub_len) {
        p->sub_off = (uint8_t)*ns;
    }
    subs[(*ns)++] = val;
    p->sub_len++;
}

static inline void
CsiPush(csi_param *params, uint32_t *subs, size_t *n, size_t *ns, uint32_t val, bool in_sub)
{
    csi_param *p;

    if (!*n) {
        params[0] = (csi_param){ 0 };
        *n = 1;
    }
    p = &params[*n - 1];
    if (in_sub) {
        CsiAddSub(p, subs, ns, val);
    } else {
        p->value = val;
    }
}

static inline __attribute__((always_inline)) csi_scanned
CsiScanTo(str rest, csi_param *params, uint32_t *subs)
{
    const uint8_t *b = (const uint8_t *)rest.ptr;
    uint32_t private_bytes = 0;
    unsigned priv_n = 0;
    size_t n = 0;
    size_t ns = 0;
    uint32_t val = 0;
    bool have = false;
    bool in_sub = false;
    bool bad = false;
    size_t i = 2;

    while (i < rest.len) {
        uint8_t c = b[i++];

        if ((uint8_t)(c - '0') < 10) {
            uint32_t v = val * 10 + (uint32_t)(c - '0');

            while (i < rest.len && (uint8_t)(b[i] - '0') < 10) {
                v = v * 10 + (uint32_t)(b[i++] - '0');
            }
            val = v;
            have = true;
            continue;
        }
        switch (csi_char_map[c]) {
        case CSI_CHAR_SEMI:
            CsiPush(params, subs, &n, &ns, val, in_sub);
            if (n < CSI_MAX_PARAMS) {
                params[n++] = (csi_param){ 0 };
            } else if (n == CSI_MAX_PARAMS) {
                params[n++] = (csi_param){ 0, 0, CSI_MAX_PARAM_SUBS };
            }
            val = 0;
            have = false;
            in_sub = false;
            break;
        case CSI_CHAR_COLON:
            if (!n) {
                params[0] = (csi_param){ 0 };
                n = 1;
            }
            if (!in_sub) {
                params[n - 1].value = val;
                in_sub = true;
            } else {
                CsiAddSub(&params[n - 1], subs, &ns, val);
            }
            val = 0;
            have = false;
            break;
        case CSI_CHAR_COLLECT:
            if (priv_n < 4) {
                private_bytes |= (uint32_t)c << (8 * priv_n++);
            }
            break;
        case CSI_CHAR_FINAL:
            if (bad) {
                return (csi_scanned){ (uint32_t)i, { 0 } };
            }
            if (have || in_sub || n > 0 || i > 3) {
                CsiPush(params, subs, &n, &ns, val, in_sub);
            }
            if (n > CSI_MAX_PARAMS) {
                n = CSI_MAX_PARAMS;
            }
            return (csi_scanned){ (uint32_t)i, { private_bytes, c, params, n, subs, ns } };
        default:
            bad = true;
            break;
        }
    }
    return (csi_scanned){ 0, { 0 } };
}

static inline csi_scanned
CsiScan(str rest, csi_bufs *bufs)
{
    return CsiScanTo(rest, bufs->params, bufs->subs);
}

static csi_seq
CsiParse(str seq, csi_bufs *bufs)
{
    csi_scanned r;

    if (seq.len < 3 || seq.ptr[0] != 0x1b || seq.ptr[1] != '[') {
        return (csi_seq){ 0 };
    }
    r = CsiScan(seq, bufs);
    return r.len == seq.len ? r.seq : (csi_seq){ 0 };
}

static size_t
CsiCopyParams(const csi_param *params, size_t len, uint32_t *out)
{
    size_t n = len < CSI_MAX_PARAMS ? len : CSI_MAX_PARAMS;

    for (size_t i = 0; i < n; i++) {
        out[i] = params[i].value;
    }
    return n;
}

static void
CsiRespondCursor(vt_state *vt)
{
    unsigned row = VtCursorReportRow(vt);
    unsigned col = VtGrid(vt)->cursor.col;

    col = (col < (unsigned)vt->cols - 1 ? col : (unsigned)vt->cols - 1) + 1;
    VtRespondFmt(vt, "\x1b[%u;%uR", row, col);
}

static vt_rect
CsiRectAt(const csi_seq *s, size_t first, const vt_state *vt)
{
    return (vt_rect){
        CsiParam(s->params, s->params_len, first + 0, 1) - 1,
        CsiParam(s->params, s->params_len, first + 1, 1) - 1,
        CsiParam(s->params, s->params_len, first + 2, vt->rows) - 1,
        CsiParam(s->params, s->params_len, first + 3, vt->cols) - 1,
    };
}

static void
CsiWindowOp(const csi_seq *s, vt_state *vt)
{
    uint32_t op = CsiSeqValue(s, 0);
    uint32_t p1 = CsiSeqValue(s, 1);

    switch (op) {
    case 11:
        VtRespond(vt, STR("\x1b[1t"));
        break;
    case 13:
        VtRespond(vt, STR("\x1b[3;0;0t"));
        break;
    case 14:
        VtRespondFmt(vt, "\x1b[4;%u;%ut", (unsigned)VtPixelHeight(vt, p1 == 2), (unsigned)VtPixelWidth(vt, p1 == 2));
        break;
    case 15:
        VtRespondFmt(vt, "\x1b[5;%u;%ut", (unsigned)VtPixelHeight(vt, true), (unsigned)VtPixelWidth(vt, true));
        break;
    case 16:
        VtRespondFmt(vt, "\x1b[6;%u;%ut", (unsigned)vt->cell_px_h, (unsigned)vt->cell_px_w);
        break;
    case 18:
        VtRespondFmt(vt, "\x1b[8;%u;%ut", (unsigned)vt->rows, (unsigned)vt->cols);
        break;
    case 19:
        VtRespondFmt(vt, "\x1b[9;%u;%ut", (unsigned)vt->rows, (unsigned)vt->cols);
        break;
    case 22:
        if (p1 == 0 || p1 == 2) {
            VtOutboxPushTitle(&vt->host);
        }
        break;
    case 23:
        if (p1 == 0 || p1 == 2) {
            VtOutboxPopTitle(&vt->host);
        }
        break;
    default:
        break;
    }
}

static void
CsiApplyColor(vt_state *vt, int target, bool indexed, uint32_t idx, uint32_t r, uint32_t g, uint32_t b)
{
    color c;

    if (indexed) {
        if (target == 0) {
            VtSetFgIndex(vt, idx);
            return;
        }
        c = VtColorIndex(vt, idx);
    } else {
        c = (color){ (uint8_t)(r < 255 ? r : 255), (uint8_t)(g < 255 ? g : 255), (uint8_t)(b < 255 ? b : 255), 255 };
        if (target == 0) {
            VtSetPenColor(vt, PEN_FG, &c);
            return;
        }
    }
    if (target == 1) {
        VtSetPenColor(vt, PEN_BG, &c);
    } else {
        VtSetUnderlineColor(vt, c);
    }
}

static size_t
CsiSgrColor(vt_state *vt, const csi_seq *s, size_t i, int target)
{
    const csi_param *params = s->params;
    size_t len = s->params_len;
    size_t nsub;
    const uint32_t *sub = CsiSeqSubs(s, params[i], &nsub);

    if (nsub >= 2 && sub[0] == 5) {
        CsiApplyColor(vt, target, true, sub[1], 0, 0, 0);
        return 0;
    }
    if (nsub >= 4 && sub[0] == 2) {
        size_t at = nsub >= 5 ? 2 : 1;

        CsiApplyColor(vt, target, false, 0, sub[at], sub[at + 1], sub[at + 2]);
        return 0;
    }
    if (i + 1 >= len) {
        return 0;
    }
    if (params[i + 1].value == 5) {
        if (i + 2 >= len) {
            return len - i - 1;
        }
        CsiApplyColor(vt, target, true, params[i + 2].value, 0, 0, 0);
        return 2;
    }
    if (params[i + 1].value == 2) {
        size_t rest = len - i - 1;

        if (rest >= 4) {
            CsiApplyColor(vt, target, false, 0, params[i + 2].value, params[i + 3].value, params[i + 4].value);
            return 4;
        }
        return rest;
    }
    return 1;
}

static void
CsiSgr(const csi_seq *s, vt_state *vt)
{
    if (!s->params_len) {
        VtResetPen(vt);
        return;
    }
    for (size_t i = 0; i < s->params_len; i++) {
        csi_param p = s->params[i];
        attrs *a = &VtGrid(vt)->pen.attrs;
        uint32_t v = p.value;

        switch (v) {
        case 0: VtResetPen(vt); break;
        case 1: *a |= ATTR_BOLD; break;
        case 2: *a |= ATTR_DIM; break;
        case 3: *a |= ATTR_ITALIC; break;
        case 4: {
            size_t nsub;
            const uint32_t *sub = CsiSeqSubs(s, p, &nsub);

            *a = GridAttrsWithUnderline(*a, !nsub || sub[0] > 5 ? UNDERLINE_SINGLE : (underline)sub[0]);
            break;
        }
        case 5: *a |= ATTR_BLINK; break;
        case 7: *a |= ATTR_INVERSE; break;
        case 8: *a |= ATTR_HIDDEN; break;
        case 9: *a |= ATTR_STRIKETHROUGH; break;
        case 21: *a = GridAttrsWithUnderline(*a, UNDERLINE_DOUBLE); break;
        case 22: *a &= (attrs)~(ATTR_BOLD | ATTR_DIM); break;
        case 23: *a &= (attrs)~ATTR_ITALIC; break;
        case 24: *a &= (attrs)~ATTR_UNDERLINE; break;
        case 25: case 26: *a &= (attrs)~ATTR_BLINK; break;
        case 27: *a &= (attrs)~ATTR_INVERSE; break;
        case 28: *a &= (attrs)~ATTR_HIDDEN; break;
        case 29: *a &= (attrs)~ATTR_STRIKETHROUGH; break;
        case 38: i += CsiSgrColor(vt, s, i, 0); break;
        case 39: VtSetPenColor(vt, PEN_FG, NULL); break;
        case 48: i += CsiSgrColor(vt, s, i, 1); break;
        case 49: VtSetPenColor(vt, PEN_BG, NULL); break;
        case 58: i += CsiSgrColor(vt, s, i, 2); break;
        case 59: VtClearUnderlineColor(vt); break;
        default:
            if (v >= 30 && v <= 37) {
                VtSetFgIndex(vt, v - 30);
            } else if (v >= 40 && v <= 47) {
                color c = VtColorIndex(vt, v - 40);

                VtSetPenColor(vt, PEN_BG, &c);
            } else if (v >= 90 && v <= 97) {
                VtSetFgIndex(vt, v - 90 + 8);
            } else if (v >= 100 && v <= 107) {
                color c = VtColorIndex(vt, v - 100 + 8);

                VtSetPenColor(vt, PEN_BG, &c);
            }
            break;
        }
    }
}

static void
CsiApplyAnsi(const csi_seq *s, vt_state *vt)
{
    const csi_param *params = s->params;
    size_t len = s->params_len;
    uint16_t p0 = CsiSat16(CsiSeqValue(s, 0));
    uint16_t n1 = CsiSat16(CsiParam(params, len, 0, 1));
    uint32_t buf[CSI_MAX_PARAMS];

    switch (s->final) {
    case 'b': VtRep(vt, n1); break;
    case 'c':
        if (!p0) {
            VtRespond(vt, STR(IDENTITY_DA1));
        }
        break;
    case 'd': VtCup(vt, n1, (uint16_t)(VtGrid(vt)->cursor.col + 1)); break;
    case 'm': CsiSgr(s, vt); break;
    case 'n':
        if (p0 == 5) {
            VtRespond(vt, STR("\x1b[0n"));
        } else if (p0 == 6) {
            CsiRespondCursor(vt);
        }
        break;
    case 'A': VtCuu(vt, n1); break;
    case 'e': case 'B': VtCud(vt, n1); break;
    case 'a': case 'C': VtCuf(vt, n1); break;
    case 'D': VtCub(vt, n1); break;
    case 'E': VtCud(vt, n1); VtCarriageReturn(vt); break;
    case 'F': VtCuu(vt, n1); VtCarriageReturn(vt); break;
    case 'g': VtTabClear(vt, p0); break;
    case '`': case 'G': VtSetCol(vt, (uint16_t)(n1 - 1)); break;
    case 'f': case 'H': VtCup(vt, n1, CsiSat16(CsiParam(params, len, 1, 1))); break;
    case 'J': VtEd(vt, p0); break;
    case 'K': VtEl(vt, p0); break;
    case 'L': VtIl(vt, n1); VtCarriageReturn(vt); break;
    case 'M': VtDl(vt, n1); VtCarriageReturn(vt); break;
    case 'P': VtDch(vt, n1); break;
    case '@': VtIch(vt, n1); break;
    case 'S': VtRegionScrollUp(vt, n1); break;
    case 'T': VtRegionScrollDown(vt, n1); break;
    case 'X': VtEch(vt, n1); break;
    case 'I': VtTabForward(vt, n1); break;
    case 'Z': VtTabBack(vt, n1); break;
    case 'h': VtSetMode(vt, buf, CsiCopyParams(params, len, buf), true); break;
    case 'l': VtSetMode(vt, buf, CsiCopyParams(params, len, buf), false); break;
    case 'r': VtDecstbm(vt, p0, CsiSat16(CsiSeqValue(s, 1))); break;
    case 's': VtSaveCursor(vt); break;
    case 'u': VtRestoreCursor(vt); break;
    case 't': CsiWindowOp(s, vt); break;
    default: break;
    }
}

static void
CsiApplyDec(const csi_seq *s, vt_state *vt)
{
    const csi_param *params = s->params;
    size_t len = s->params_len;
    uint32_t p0 = CsiSeqValue(s, 0);
    uint32_t buf[CSI_MAX_PARAMS];

    switch (s->final) {
    case 'h': VtSetPrivate(vt, buf, CsiCopyParams(params, len, buf), true); break;
    case 'l': VtSetPrivate(vt, buf, CsiCopyParams(params, len, buf), false); break;
    case 's': VtSavePrivate(vt, buf, CsiCopyParams(params, len, buf)); break;
    case 'r': VtRestorePrivate(vt, buf, CsiCopyParams(params, len, buf)); break;
    case 'n':
        if (p0 == 6) {
            CsiRespondCursor(vt);
        } else if (p0 == 996) {
            VtReportTheme(vt);
        } else if (p0 == 998) {
            VtReportVisibility(vt);
        }
        break;
    case 'm': {
        uint32_t resource = CsiParam(params, len, 0, 0);
        unsigned value;

        if (resource == 0) {
            value = 0;
        } else if (resource == 1 || resource == 2) {
            value = 1;
        } else if (resource == 4) {
            value = vt->modify_other_keys == 2 ? 2 : 1;
        } else {
            break;
        }
        VtRespondFmt(vt, "\x1b[>%u;%um", (unsigned)resource, value);
        break;
    }
    case 'u': VtKittyKbdQuery(vt); break;
    case 'S':
        VtXtsmgraphics(vt, CsiParam(params, len, 0, 0), CsiParam(params, len, 1, 0), CsiParam(params, len, 2, 0),
                       CsiSeqValue(s, 3));
        break;
    default: break;
    }
}

static void
CsiApplyDollar(const csi_seq *s, vt_state *vt)
{
    const csi_param *params = s->params;
    size_t len = s->params_len;
    size_t skip = len < 4 ? len : 4;
    uint32_t buf[CSI_MAX_PARAMS];

    switch (s->final) {
    case 'r': VtDeccara(vt, CsiRectAt(s, 0, vt), buf, CsiCopyParams(params + skip, len - skip, buf)); break;
    case 't': VtDecrara(vt, CsiRectAt(s, 0, vt), buf, CsiCopyParams(params + skip, len - skip, buf)); break;
    case 'v':
        if (CsiParam(params, len, 4, 1) == 1 && CsiParam(params, len, 7, 1) == 1) {
            VtDeccra(vt, CsiRectAt(s, 0, vt), CsiParam(params, len, 5, 1) - 1, CsiParam(params, len, 6, 1) - 1);
        }
        break;
    case 'x': VtDecfra(vt, CsiParam(params, len, 0, 0), CsiRectAt(s, 1, vt)); break;
    case 'z': VtDecera(vt, CsiRectAt(s, 0, vt)); break;
    case 'p': {
        uint32_t mode = CsiParam(params, len, 0, 0);

        VtRespondFmt(vt, "\x1b[%u;%u$y", (unsigned)mode, (unsigned)VtAnsiMode(vt, mode));
        break;
    }
    default: break;
    }
}

static void
CsiApply(const csi_seq *s, struct vt_state *vt)
{
    const csi_param *params = s->params;
    size_t len = s->params_len;
    uint32_t p0 = CsiSeqValue(s, 0);
    uint32_t buf[CSI_MAX_PARAMS];

    if (s->final != 'm' || s->private_bytes) {
        vt->join.ok = false;
    }
    if (!s->final) {
        return;
    }
    switch (s->private_bytes) {
    case 0:
        CsiApplyAnsi(s, vt);
        break;
    case '?':
        CsiApplyDec(s, vt);
        break;
    case '>':
        switch (s->final) {
        case 'c':
            if (!p0) {
                VtRespond(vt, STR(IDENTITY_DA2));
            }
            break;
        case 'm': VtSetModifyKeys(vt, buf, CsiCopyParams(params, len, buf)); break;
        case 'n':
            if (CsiParam(params, len, 0, 2) == 4) {
                vt->modify_other_keys = VT_DEFAULT_MODIFY_OTHER_KEYS;
            }
            break;
        case 'u': VtKittyKbdPush(vt, p0); break;
        case 'q':
            if (!p0) {
                VtRespond(vt, STR(IDENTITY_XTVERSION));
            }
            break;
        default: break;
        }
        break;
    case '<':
        if (s->final == 'u') {
            VtKittyKbdPop(vt, CsiParam(params, len, 0, 1));
        }
        break;
    case ' ':
        if (s->final == 'q') {
            VtSetCursorStyle(vt, p0);
        }
        break;
    case '!':
        if (s->final == 'p') {
            VtSoftReset(vt);
        }
        break;
    case '=':
        if (s->final == 'c' && !CsiParam(params, len, 0, 0)) {
            VtRespond(vt, STR(IDENTITY_DA3));
        } else if (s->final == 'u') {
            VtKittyKbdSet(vt, CsiParam(params, len, 0, 0), CsiParam(params, len, 1, 1));
        }
        break;
    case '$':
        CsiApplyDollar(s, vt);
        break;
    case '#': {
        uint32_t slot = CsiParam(params, len, 0, 0);

        if (s->final == 'P') {
            VtXtPushColors(vt, slot);
        } else if (s->final == 'Q') {
            VtXtPopColors(vt, slot);
        } else if (s->final == 'R') {
            VtXtReportColors(vt);
        }
        break;
    }
    case CSI_PRIVATES2('?', '$'):
        if (s->final == 'p') {
            uint32_t mode = CsiParam(params, len, 0, 0);

            VtRespondFmt(vt, "\x1b[?%u;%u$y", (unsigned)mode, (unsigned)VtPrivateMode(vt, mode));
        }
        break;
    default:
        break;
    }
}
