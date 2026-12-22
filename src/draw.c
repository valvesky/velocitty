static const uint16_t draw_box_table[0xA0] = {
    [0x00] = BOX_BDL + BOX_LH,
    [0x02] = BOX_BDL + BOX_LV,
    [0x0c] = BOX_BDL + BOX_LD + BOX_LR,
    [0x10] = BOX_BDL + BOX_LD + BOX_LL,
    [0x14] = BOX_BDL + BOX_LU + BOX_LR,
    [0x18] = BOX_BDL + BOX_LU + BOX_LL,
    [0x1c] = BOX_BDL + BOX_LV + BOX_LR,
    [0x24] = BOX_BDL + BOX_LV + BOX_LL,
    [0x2c] = BOX_BDL + BOX_LH + BOX_LD,
    [0x34] = BOX_BDL + BOX_LH + BOX_LU,
    [0x3c] = BOX_BDL + BOX_LV + BOX_LH,
    [0x74] = BOX_BDL + BOX_LL,
    [0x75] = BOX_BDL + BOX_LU,
    [0x76] = BOX_BDL + BOX_LR,
    [0x77] = BOX_BDL + BOX_LD,
    [0x01] = BOX_BDL + BOX_HH,
    [0x03] = BOX_BDL + BOX_HV,
    [0x0d] = BOX_BDL + BOX_HR + BOX_LD,
    [0x0e] = BOX_BDL + BOX_HD + BOX_LR,
    [0x0f] = BOX_BDL + BOX_HD + BOX_HR,
    [0x11] = BOX_BDL + BOX_HL + BOX_LD,
    [0x12] = BOX_BDL + BOX_HD + BOX_LL,
    [0x13] = BOX_BDL + BOX_HD + BOX_HL,
    [0x15] = BOX_BDL + BOX_HR + BOX_LU,
    [0x16] = BOX_BDL + BOX_HU + BOX_LR,
    [0x17] = BOX_BDL + BOX_HU + BOX_HR,
    [0x19] = BOX_BDL + BOX_HL + BOX_LU,
    [0x1a] = BOX_BDL + BOX_HU + BOX_LL,
    [0x1b] = BOX_BDL + BOX_HU + BOX_HL,
    [0x1d] = BOX_BDL + BOX_HR + BOX_LV,
    [0x1e] = BOX_BDL + BOX_HU + BOX_LD + BOX_LR,
    [0x1f] = BOX_BDL + BOX_HD + BOX_LR + BOX_LU,
    [0x20] = BOX_BDL + BOX_HV + BOX_LR,
    [0x21] = BOX_BDL + BOX_HU + BOX_HR + BOX_LD,
    [0x22] = BOX_BDL + BOX_HD + BOX_HR + BOX_LU,
    [0x23] = BOX_BDL + BOX_HV + BOX_HR,
    [0x25] = BOX_BDL + BOX_HL + BOX_LV,
    [0x26] = BOX_BDL + BOX_HU + BOX_LD + BOX_LL,
    [0x27] = BOX_BDL + BOX_HD + BOX_LU + BOX_LL,
    [0x28] = BOX_BDL + BOX_HV + BOX_LL,
    [0x29] = BOX_BDL + BOX_HU + BOX_HL + BOX_LD,
    [0x2a] = BOX_BDL + BOX_HD + BOX_HL + BOX_LU,
    [0x2b] = BOX_BDL + BOX_HV + BOX_HL,
    [0x2d] = BOX_BDL + BOX_HL + BOX_LD + BOX_LR,
    [0x2e] = BOX_BDL + BOX_HR + BOX_LL + BOX_LD,
    [0x2f] = BOX_BDL + BOX_HH + BOX_LD,
    [0x30] = BOX_BDL + BOX_HD + BOX_LH,
    [0x31] = BOX_BDL + BOX_HD + BOX_HL + BOX_LR,
    [0x32] = BOX_BDL + BOX_HR + BOX_HD + BOX_LL,
    [0x33] = BOX_BDL + BOX_HH + BOX_HD,
    [0x35] = BOX_BDL + BOX_HL + BOX_LU + BOX_LR,
    [0x36] = BOX_BDL + BOX_HR + BOX_LU + BOX_LL,
    [0x37] = BOX_BDL + BOX_HH + BOX_LU,
    [0x38] = BOX_BDL + BOX_HU + BOX_LH,
    [0x39] = BOX_BDL + BOX_HU + BOX_HL + BOX_LR,
    [0x3a] = BOX_BDL + BOX_HU + BOX_HR + BOX_LL,
    [0x3b] = BOX_BDL + BOX_HH + BOX_HU,
    [0x3d] = BOX_BDL + BOX_HL + BOX_LV + BOX_LR,
    [0x3e] = BOX_BDL + BOX_HR + BOX_LV + BOX_LL,
    [0x3f] = BOX_BDL + BOX_HH + BOX_LV,
    [0x40] = BOX_BDL + BOX_HU + BOX_LH + BOX_LD,
    [0x41] = BOX_BDL + BOX_HD + BOX_LH + BOX_LU,
    [0x42] = BOX_BDL + BOX_HV + BOX_LH,
    [0x43] = BOX_BDL + BOX_HU + BOX_HL + BOX_LD + BOX_LR,
    [0x44] = BOX_BDL + BOX_HU + BOX_HR + BOX_LD + BOX_LL,
    [0x45] = BOX_BDL + BOX_HD + BOX_HL + BOX_LU + BOX_LR,
    [0x46] = BOX_BDL + BOX_HD + BOX_HR + BOX_LU + BOX_LL,
    [0x47] = BOX_BDL + BOX_HH + BOX_HU + BOX_LD,
    [0x48] = BOX_BDL + BOX_HH + BOX_HD + BOX_LU,
    [0x49] = BOX_BDL + BOX_HV + BOX_HL + BOX_LR,
    [0x4a] = BOX_BDL + BOX_HV + BOX_HR + BOX_LL,
    [0x4b] = BOX_BDL + BOX_HV + BOX_HH,
    [0x78] = BOX_BDL + BOX_HL,
    [0x79] = BOX_BDL + BOX_HU,
    [0x7a] = BOX_BDL + BOX_HR,
    [0x7b] = BOX_BDL + BOX_HD,
    [0x7c] = BOX_BDL + BOX_HR + BOX_LL,
    [0x7d] = BOX_BDL + BOX_HD + BOX_LU,
    [0x7e] = BOX_BDL + BOX_HL + BOX_LR,
    [0x7f] = BOX_BDL + BOX_HU + BOX_LD,
    [0x50] = BOX_BDL + BOX_DH,
    [0x51] = BOX_BDL + BOX_DV,
    [0x52] = BOX_BDL + BOX_DR + BOX_LD,
    [0x53] = BOX_BDL + BOX_DD + BOX_LR,
    [0x54] = BOX_BDL + BOX_DR + BOX_DD,
    [0x55] = BOX_BDL + BOX_DL + BOX_LD,
    [0x56] = BOX_BDL + BOX_DD + BOX_LL,
    [0x57] = BOX_BDL + BOX_DL + BOX_DD,
    [0x58] = BOX_BDL + BOX_DR + BOX_LU,
    [0x59] = BOX_BDL + BOX_DU + BOX_LR,
    [0x5a] = BOX_BDL + BOX_DU + BOX_DR,
    [0x5b] = BOX_BDL + BOX_DL + BOX_LU,
    [0x5c] = BOX_BDL + BOX_DU + BOX_LL,
    [0x5d] = BOX_BDL + BOX_DL + BOX_DU,
    [0x5e] = BOX_BDL + BOX_DR + BOX_LV,
    [0x5f] = BOX_BDL + BOX_DV + BOX_LR,
    [0x60] = BOX_BDL + BOX_DV + BOX_DR,
    [0x61] = BOX_BDL + BOX_DL + BOX_LV,
    [0x62] = BOX_BDL + BOX_DV + BOX_LL,
    [0x63] = BOX_BDL + BOX_DV + BOX_DL,
    [0x64] = BOX_BDL + BOX_DH + BOX_LD,
    [0x65] = BOX_BDL + BOX_DD + BOX_LH,
    [0x66] = BOX_BDL + BOX_DD + BOX_DH,
    [0x67] = BOX_BDL + BOX_DH + BOX_LU,
    [0x68] = BOX_BDL + BOX_DU + BOX_LH,
    [0x69] = BOX_BDL + BOX_DH + BOX_DU,
    [0x6a] = BOX_BDL + BOX_DH + BOX_LV,
    [0x6b] = BOX_BDL + BOX_DV + BOX_LH,
    [0x6c] = BOX_BDL + BOX_DH + BOX_DV,
    [0x6d] = BOX_BDA + BOX_LD + BOX_LR,
    [0x6e] = BOX_BDA + BOX_LD + BOX_LL,
    [0x6f] = BOX_BDA + BOX_LU + BOX_LL,
    [0x70] = BOX_BDA + BOX_LU + BOX_LR,
    [0x81] = BOX_BBD + 7,
    [0x82] = BOX_BBD + 6,
    [0x83] = BOX_BBD + 5,
    [0x84] = BOX_BBD + 4,
    [0x85] = BOX_BBD + 3,
    [0x86] = BOX_BBD + 2,
    [0x87] = BOX_BBD + 1,
    [0x88] = BOX_BBD + 0,
    [0x89] = BOX_BBL + 7,
    [0x8a] = BOX_BBL + 6,
    [0x8b] = BOX_BBL + 5,
    [0x8c] = BOX_BBL + 4,
    [0x8d] = BOX_BBL + 3,
    [0x8e] = BOX_BBL + 2,
    [0x8f] = BOX_BBL + 1,
    [0x80] = BOX_BBU + 4,
    [0x94] = BOX_BBU + 1,
    [0x90] = BOX_BBR + 4,
    [0x95] = BOX_BBR + 7,
    [0x96] = BOX_BBQ + BOX_QBL,
    [0x97] = BOX_BBQ + BOX_QBR,
    [0x98] = BOX_BBQ + BOX_QTL,
    [0x99] = BOX_BBQ + BOX_QTL + BOX_QBL + BOX_QBR,
    [0x9a] = BOX_BBQ + BOX_QTL + BOX_QBR,
    [0x9b] = BOX_BBQ + BOX_QTL + BOX_QTR + BOX_QBL,
    [0x9c] = BOX_BBQ + BOX_QTL + BOX_QTR + BOX_QBR,
    [0x9d] = BOX_BBQ + BOX_QTR,
    [0x9e] = BOX_BBQ + BOX_QBL + BOX_QTR,
    [0x9f] = BOX_BBQ + BOX_QBL + BOX_QTR + BOX_QBR,
    [0x91] = BOX_BBS + 1,
    [0x92] = BOX_BBS + 2,
    [0x93] = BOX_BBS + 3,

};

static const uint16_t draw_hud_font[128] = {
    ['0'] = 0x7B6F,
    ['1'] = 0x74B2,
    ['2'] = 0x79CF,
    ['3'] = 0x73CF,
    ['4'] = 0x13ED,
    ['5'] = 0x73E7,
    ['6'] = 0x7BE7,
    ['7'] = 0x124F,
    ['8'] = 0x7BEF,
    ['9'] = 0x73EF,
    ['A'] = 0x5BEA,
    ['B'] = 0x7BAE,
    ['C'] = 0x7927,
    ['D'] = 0x6B6E,
    ['E'] = 0x79E7,
    ['F'] = 0x49E7,
    ['G'] = 0x7B67,
    ['H'] = 0x5BED,
    ['I'] = 0x7497,
    ['J'] = 0x6A49,
    ['K'] = 0x5BAD,
    ['L'] = 0x7924,
    ['M'] = 0x5B7D,
    ['N'] = 0x5B6B,
    ['O'] = 0x7B6F,
    ['P'] = 0x49EF,
    ['Q'] = 0x1F6F,
    ['R'] = 0x5DEE,
    ['S'] = 0x73E7,
    ['T'] = 0x2497,
    ['U'] = 0x7B6D,
    ['V'] = 0x2B6D,
    ['W'] = 0x5F6D,
    ['X'] = 0x5AAD,
    ['Y'] = 0x24AD,
    ['Z'] = 0x788F,
    ['-'] = 0x01C0,
    ['='] = 0x0E38,
    [':'] = 0x0410,
    [','] = 0x2200,
    ['.'] = 0x2000,
    ['+'] = 0x05D0,
    ['/'] = 0x4491,

};

static int32_t
DrawBoxDiv(int32_t n, int32_t d)
{
    if (d == 0) {
        return 0;
    }
    return (n + d / 2) / d;
}

static int32_t
DrawBoxStem(int32_t w, int32_t h, bool bold)
{
    int32_t mwh = w < h ? w : h;
    int32_t base = DrawBoxDiv(mwh, 8);

    if (base < 1) {
        base = 1;
    }
    if (bold && mwh >= 6) {
        int32_t wide = DrawBoxDiv(3 * base, 2);

        return wide > base + 1 ? wide : base + 1;
    }
    return base;
}

static uint32_t
DrawBoxMix(uint32_t bg, uint32_t fg, uint32_t num, uint32_t den)
{
    uint32_t t = num, u = den - num;
    uint32_t r = (((bg >> 16) & 0xff) * u + ((fg >> 16) & 0xff) * t) / den;
    uint32_t g = (((bg >> 8) & 0xff) * u + ((fg >> 8) & 0xff) * t) / den;
    uint32_t b = ((bg & 0xff) * u + (fg & 0xff) * t) / den;

    return (bg & 0xff000000u) | r << 16 | g << 8 | b;
}

static void
DrawBoxFill(uint32_t *pixels, uint32_t stride, uint32_t height, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t color, clip c)
{
    int32_t x0 = x, y0 = y, x1 = x + w, y1 = y + h;

    if (w <= 0 || h <= 0) {
        return;
    }
    x0 = x0 > c.x0 ? x0 : c.x0;
    y0 = y0 > c.y0 ? y0 : c.y0;
    x1 = x1 < c.x1 ? x1 : c.x1;
    y1 = y1 < c.y1 ? y1 : c.y1;
    x0 = x0 > 0 ? x0 : 0;
    y0 = y0 > 0 ? y0 : 0;
    x1 = x1 < (int32_t)stride ? x1 : (int32_t)stride;
    y1 = y1 < (int32_t)height ? y1 : (int32_t)height;
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    for (int32_t row = y0; row < y1; row++) {
        uint32_t *p = pixels + (size_t)row * stride + (size_t)x0;

        for (int32_t i = 0; i < x1 - x0; i++) {
            p[i] = color;
        }
    }
}

static bool
DrawBoxShape(uint32_t cp, bool bold, uint16_t *out)
{
    uint16_t d;

    if (cp >= 0x2800 && cp <= 0x28FF) {
        *out = (uint16_t)(BOX_BRL | (cp & 0xff));
        return true;
    }
    if (cp < 0x2500 || cp > 0x259F) {
        return false;
    }
    d = draw_box_table[cp - 0x2500];
    if (d == 0) {
        return false;
    }
    *out = bold ? (uint16_t)(d | BOX_BDB) : d;
    return true;
}

static void
DrawBoxPaintScanline(uint32_t *pixels, uint32_t stride, uint32_t height, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t fg,
                     clip c, uint32_t cp, bool bold)
{
    int32_t s = DrawBoxStem(w, h, bold), t;

    switch (cp) {
    case 0x23BA:
        t = 0;
        break;
    case 0x23BB:
        t = DrawBoxDiv(h, 3) - s / 2;
        break;
    case 0x23BC:
        t = DrawBoxDiv(2 * h, 3) - s / 2;
        break;
    default:
        t = h - s;
        break;
    }
    DrawBoxFill(pixels, stride, height, x, y + (t > 0 ? t : 0), w, s, fg, c);
}

static void
DrawBoxPaintBraille(uint32_t *pixels, uint32_t stride, uint32_t height, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t fg,
                    clip c, uint8_t bits)
{
    int32_t w1 = DrawBoxDiv(w, 2), h1 = DrawBoxDiv(h, 4), h2 = DrawBoxDiv(h, 2), h3 = DrawBoxDiv(3 * h, 4);

    if (bits & 1) {
        DrawBoxFill(pixels, stride, height, x, y, w1, h1, fg, c);
    }
    if (bits & 2) {
        DrawBoxFill(pixels, stride, height, x, y + h1, w1, h2 - h1, fg, c);
    }
    if (bits & 4) {
        DrawBoxFill(pixels, stride, height, x, y + h2, w1, h3 - h2, fg, c);
    }
    if (bits & 8) {
        DrawBoxFill(pixels, stride, height, x + w1, y, w - w1, h1, fg, c);
    }
    if (bits & 16) {
        DrawBoxFill(pixels, stride, height, x + w1, y + h1, w - w1, h2 - h1, fg, c);
    }
    if (bits & 32) {
        DrawBoxFill(pixels, stride, height, x + w1, y + h2, w - w1, h3 - h2, fg, c);
    }
    if (bits & 64) {
        DrawBoxFill(pixels, stride, height, x, y + h3, w1, h - h3, fg, c);
    }
    if (bits & 128) {
        DrawBoxFill(pixels, stride, height, x + w1, y + h3, w - w1, h - h3, fg, c);
    }
}

static void
DrawBoxPaintLines(uint32_t *pixels, uint32_t stride, uint32_t height, int32_t x, int32_t y, int32_t w, int32_t h, uint32_t fg,
                  clip c, uint16_t bd)
{
    int32_t s = DrawBoxStem(w, h, (bd & BOX_BDB) != 0);
    int32_t w2 = DrawBoxDiv(w - s, 2), h2 = DrawBoxDiv(h - s, 2);
    uint16_t light = bd & (BOX_LL | BOX_LU | BOX_LR | BOX_LD);
    uint16_t dbl = bd & (BOX_DL | BOX_DU | BOX_DR | BOX_DD);

    if (light) {
        bool arc = (bd & BOX_BDA) != 0;
        bool multi_light = (light & (light - 1)) != 0;
        bool multi_double = (dbl & (dbl - 1)) != 0;
        int32_t d = arc || (multi_double && !multi_light) ? -s : 0;

        if (bd & BOX_LL) {
            DrawBoxFill(pixels, stride, height, x, y + h2, w2 + s + d, s, fg, c);
        }
        if (bd & BOX_LU) {
            DrawBoxFill(pixels, stride, height, x + w2, y, s, h2 + s + d, fg, c);
        }
        if (bd & BOX_LR) {
            DrawBoxFill(pixels, stride, height, x + w2 - d, y + h2, w - w2 + d, s, fg, c);
        }
        if (bd & BOX_LD) {
            DrawBoxFill(pixels, stride, height, x + w2, y + h2 - d, s, h - h2 + d, fg, c);
        }
    }
    if (dbl) {
        bool has_dl = (bd & BOX_DL) != 0, has_du = (bd & BOX_DU) != 0;
        bool has_dr = (bd & BOX_DR) != 0, has_dd = (bd & BOX_DD) != 0;

        if (has_dl) {
            int32_t p = has_dd ? -s : 0, n = has_du ? -s : has_dd ? s : 0;

            DrawBoxFill(pixels, stride, height, x, y + h2 + s, w2 + s + p, s, fg, c);
            DrawBoxFill(pixels, stride, height, x, y + h2 - s, w2 + s + n, s, fg, c);
        }
        if (has_du) {
            int32_t p = has_dl ? -s : 0, n = has_dr ? -s : has_dl ? s : 0;

            DrawBoxFill(pixels, stride, height, x + w2 - s, y, s, h2 + s + p, fg, c);
            DrawBoxFill(pixels, stride, height, x + w2 + s, y, s, h2 + s + n, fg, c);
        }
        if (has_dr) {
            int32_t p = has_du ? -s : 0, n = has_dd ? -s : has_du ? s : 0;

            DrawBoxFill(pixels, stride, height, x + w2 - p, y + h2 - s, w - w2 + p, s, fg, c);
            DrawBoxFill(pixels, stride, height, x + w2 - n, y + h2 + s, w - w2 + n, s, fg, c);
        }
        if (has_dd) {
            int32_t p = has_dr ? -s : 0, n = has_dl ? -s : has_dr ? s : 0;

            DrawBoxFill(pixels, stride, height, x + w2 + s, y + h2 - p, s, h - h2 + p, fg, c);
            DrawBoxFill(pixels, stride, height, x + w2 - s, y + h2 - n, s, h - h2 + n, fg, c);
        }
    }
}

static bool
DrawBoxPaint(uint32_t *pixels, uint32_t stride, uint32_t height, int32_t x, int32_t y, uint32_t w, uint32_t h,
             uint32_t fg, uint32_t bg, clip c, uint32_t cp, bool bold)
{
    int32_t wi = (int32_t)w, hi = (int32_t)h;
    uint16_t bd, cat;

    if (w == 0 || h == 0) {
        return false;
    }
    if (cp >= 0x23BA && cp <= 0x23BD) {
        DrawBoxPaintScanline(pixels, stride, height, x, y, wi, hi, fg, c, cp, bold);
        return true;
    }
    if (!DrawBoxShape(cp, bold, &bd)) {
        return false;
    }
    cat = bd & (uint16_t) ~(BOX_BDB | 0xff);
    if (bd & (BOX_BDL | BOX_BDA)) {
        DrawBoxPaintLines(pixels, stride, height, x, y, wi, hi, fg, c, bd);
    } else if (cat == BOX_BBD) {
        int32_t d = DrawBoxDiv((int32_t)(bd & 0xff) * hi, 8);

        DrawBoxFill(pixels, stride, height, x, y + d, wi, hi - d, fg, c);
    } else if (cat == BOX_BBU) {
        DrawBoxFill(pixels, stride, height, x, y, wi, DrawBoxDiv((int32_t)(bd & 0xff) * hi, 8), fg, c);
    } else if (cat == BOX_BBL) {
        DrawBoxFill(pixels, stride, height, x, y, DrawBoxDiv((int32_t)(bd & 0xff) * wi, 8), hi, fg, c);
    } else if (cat == BOX_BBR) {
        int32_t d = DrawBoxDiv((int32_t)(bd & 0xff) * wi, 8);

        DrawBoxFill(pixels, stride, height, x + d, y, wi - d, hi, fg, c);
    } else if (cat == BOX_BBQ) {
        int32_t w2 = DrawBoxDiv(wi, 2), h2 = DrawBoxDiv(hi, 2);

        if (bd & BOX_QTL) {
            DrawBoxFill(pixels, stride, height, x, y, w2, h2, fg, c);
        }
        if (bd & BOX_QTR) {
            DrawBoxFill(pixels, stride, height, x + w2, y, wi - w2, h2, fg, c);
        }
        if (bd & BOX_QBL) {
            DrawBoxFill(pixels, stride, height, x, y + h2, w2, hi - h2, fg, c);
        }
        if (bd & BOX_QBR) {
            DrawBoxFill(pixels, stride, height, x + w2, y + h2, wi - w2, hi - h2, fg, c);
        }
    } else if (bd & BOX_BBS) {
        DrawBoxFill(pixels, stride, height, x, y, wi, hi, DrawBoxMix(bg, fg, bd & 0xff, 4), c);
    } else if (cat == BOX_BRL) {
        DrawBoxPaintBraille(pixels, stride, height, x, y, wi, hi, fg, c, (uint8_t)bd);
    }
    return true;
}

static void
DrawHudPut(uint32_t *pixels, uint32_t width, uint32_t height, int32_t x, int32_t y, uint32_t color)
{
    if (x < 0 || y < 0 || (uint32_t)x >= width || (uint32_t)y >= height) {
        return;
    }
    pixels[(size_t)y * width + (uint32_t)x] = color;
}

static void
DrawHudHline(uint32_t *pixels, uint32_t width, uint32_t height, int32_t x0, int32_t x1, int32_t y, uint32_t color)
{
    int32_t last = x1 < (int32_t)width ? x1 : (int32_t)width;

    if (y < 0 || x1 <= x0 || (uint32_t)y >= height) {
        return;
    }
    for (int32_t x = x0 > 0 ? x0 : 0; x < last; x++) {
        pixels[(size_t)y * width + (uint32_t)x] = color;
    }
}

static void
DrawHudVline(uint32_t *pixels, uint32_t width, uint32_t height, int32_t x, int32_t y0, int32_t y1, uint32_t color)
{
    int32_t last = y1 < (int32_t)height ? y1 : (int32_t)height;

    if (x < 0 || y1 <= y0 || (uint32_t)x >= width) {
        return;
    }
    for (int32_t y = y0 > 0 ? y0 : 0; y < last; y++) {
        pixels[(size_t)y * width + (uint32_t)x] = color;
    }
}

static void
DrawHudRect(uint32_t *pixels, uint32_t width, uint32_t height, int32_t x0, int32_t y0, int32_t w, int32_t h, uint32_t color)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    DrawHudHline(pixels, width, height, x0, x0 + w, y0, color);
    DrawHudHline(pixels, width, height, x0, x0 + w, y0 + h - 1, color);
    DrawHudVline(pixels, width, height, x0, y0, y0 + h, color);
    DrawHudVline(pixels, width, height, x0 + w - 1, y0, y0 + h, color);
}

static void
DrawHudFill(uint32_t *pixels, uint32_t width, uint32_t height, int32_t x0, int32_t y0, int32_t w, int32_t h, uint32_t color)
{
    int32_t y1 = y0 + h < (int32_t)height ? y0 + h : (int32_t)height;
    int32_t x_lo = x0 > 0 ? x0 : 0;
    int32_t x_hi = x0 + w < (int32_t)width ? x0 + w : (int32_t)width;

    if (w <= 0 || h <= 0 || x_hi <= x_lo) {
        return;
    }
    for (int32_t y = y0 > 0 ? y0 : 0; y < y1; y++) {
        DrawHudHline(pixels, width, height, x_lo, x_hi, y, color);
    }
}

static void
DrawHudText(uint32_t *pixels, uint32_t width, uint32_t height, int32_t x0, int32_t y0, str s, uint32_t color)
{
    int32_t x = x0;

    for (size_t i = 0; i < s.len; i++, x += 4) {
        uint8_t ch = (uint8_t)s.ptr[i];
        uint16_t bits;

        if (ch >= 'a' && ch <= 'z') {
            ch = (uint8_t)(ch - 'a' + 'A');
        }
        bits = ch < 128 ? draw_hud_font[ch] : 0;
        for (int32_t row = 0; bits && row < 5; row++) {
            for (int32_t col = 0; col < 3; col++) {
                if (bits >> (row * 3 + col) & 1) {
                    DrawHudPut(pixels, width, height, x + col, y0 + row, color);
                }
            }
        }
    }
}

static int32_t
DrawHudTextWidth(str s)
{
    return (int32_t)(s.len * 4);
}

static uint32_t
DrawSelPointIdx(sel_point p, uint16_t cols)
{
    return (uint32_t)p.row * cols + p.col;
}

static void
DrawSelClear(selection *s)
{
    *s = (selection){ 0 };
}

static void
DrawSelBegin(selection *s, uint16_t col, uint16_t row)
{
    sel_point p = { col, row };

    *s = (selection){ .on = true, .a = p, .b = p, .anchor = p, .kind = SEL_CELL };
}

static void
DrawSelExtend(selection *s, uint16_t col, uint16_t row)
{
    if (!s->on) {
        DrawSelBegin(s, col, row);
        return;
    }
    s->b = (sel_point){ col, row };
}

static void
DrawSelBounds(const selection *s, uint16_t cols, sel_point *lo, sel_point *hi)
{
    if (DrawSelPointIdx(s->a, cols) <= DrawSelPointIdx(s->b, cols)) {
        *lo = s->a;
        *hi = s->b;
    } else {
        *lo = s->b;
        *hi = s->a;
    }
}

static bool
DrawSelContains(const selection *s, uint16_t col, uint16_t row, uint16_t cols)
{
    sel_point lo, hi;
    uint32_t i;

    if (!s->on) {
        return false;
    }
    DrawSelBounds(s, cols, &lo, &hi);
    i = (uint32_t)row * cols + col;
    return i >= DrawSelPointIdx(lo, cols) && i <= DrawSelPointIdx(hi, cols);
}

static bool
DrawSelCoversRow(const selection *s, uint16_t row, uint16_t cols)
{
    sel_point lo, hi;

    if (!s->on) {
        return false;
    }
    DrawSelBounds(s, cols, &lo, &hi);
    return row >= lo.row && row <= hi.row;
}

static bool
DrawSelOverlapsRows(const selection *s, uint16_t start, uint16_t end, uint16_t cols)
{
    sel_point lo, hi;

    if (!s->on || start >= end) {
        return false;
    }
    DrawSelBounds(s, cols, &lo, &hi);
    return lo.row < end && hi.row >= start;
}

static sel_point
DrawSelClampPoint(const vt_state *vt, uint16_t col, uint16_t row)
{
    uint16_t cmax = vt->cols ? vt->cols - 1 : 0, rmax = vt->rows ? vt->rows - 1 : 0;

    return (sel_point){ col < cmax ? col : cmax, row < rmax ? row : rmax };
}

static sel_point
DrawSelMin(sel_point p, sel_point q, uint16_t cols)
{
    return DrawSelPointIdx(p, cols) <= DrawSelPointIdx(q, cols) ? p : q;
}

static sel_point
DrawSelMax(sel_point p, sel_point q, uint16_t cols)
{
    return DrawSelPointIdx(p, cols) >= DrawSelPointIdx(q, cols) ? p : q;
}

static bool
DrawSelIsWord(uint32_t cp)
{
    if (cp == 0 || cp == ' ') {
        return false;
    }
    if (cp < 0x80) {
        return (cp >= '0' && cp <= '9') || (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') || cp == '_';
    }
    return true;
}

static selection
DrawSelCellAt(uint16_t col, uint16_t row)
{
    sel_point p = { col, row };

    return (selection){ .on = true, .a = p, .b = p };
}

static selection
DrawSelLineAt(const vt_state *vt, uint16_t row)
{
    return (selection){ .on = true, .a = { 0, row }, .b = { vt->cols ? vt->cols - 1 : 0, row } };
}

static selection
DrawSelWordAt(const vt_state *vt, uint16_t col, uint16_t row)
{
    const cell *line = VtRowCells(vt, row);
    uint16_t len = vt->cols, c = col < (len ? len - 1 : 0) ? col : (len ? len - 1 : 0), l, r;

    if (len == 0) {
        return (selection){ .on = true, .a = { 0, row }, .b = { 0, row } };
    }
    if (!DrawSelIsWord(GridStylesBase(vt->styles, line[c]))) {
        return DrawSelCellAt(c, row);
    }
    l = c;
    r = c;
    while (l > 0 && DrawSelIsWord(GridStylesBase(vt->styles, line[l - 1]))) {
        l--;
    }
    while (r + 1 < len && DrawSelIsWord(GridStylesBase(vt->styles, line[r + 1]))) {
        r++;
    }
    return (selection){ .on = true, .a = { l, row }, .b = { r, row } };
}

static selection
DrawSelSpanAt(const vt_state *vt, uint16_t col, uint16_t row, sel_kind kind)
{
    sel_point p = DrawSelClampPoint(vt, col, row);

    switch (kind) {
    case SEL_WORD:
        return DrawSelWordAt(vt, p.col, p.row);
    case SEL_LINE:
        return DrawSelLineAt(vt, p.row);
    default:
        return DrawSelCellAt(p.col, p.row);
    }
}

static void
DrawSelGrab(selection *s, const vt_state *vt, uint16_t col, uint16_t row, sel_kind kind)
{
    selection span = DrawSelSpanAt(vt, col, row, kind);

    *s = (selection){ .on = true, .a = span.a, .b = span.b, .anchor = DrawSelClampPoint(vt, col, row), .kind = kind };
}

static void
DrawSelDrag(selection *s, const vt_state *vt, uint16_t col, uint16_t row)
{
    selection head, tail;
    sel_point lo, hi;
    uint16_t cols = vt->cols;

    if (!s->on) {
        DrawSelGrab(s, vt, col, row, SEL_CELL);
        return;
    }
    head = DrawSelSpanAt(vt, s->anchor.col, s->anchor.row, s->kind);
    tail = DrawSelSpanAt(vt, col, row, s->kind);
    lo = DrawSelMin(DrawSelMin(DrawSelMin(head.a, head.b, cols), tail.a, cols), tail.b, cols);
    hi = DrawSelMax(DrawSelMax(DrawSelMax(head.a, head.b, cols), tail.a, cols), tail.b, cols);
    s->a = lo;
    s->b = hi;
}

static bool
DrawSelAppendLine(str_buf *out, const vt_state *vt, const cell *line, uint16_t len, uint16_t start, uint16_t stop)
{
    uint16_t last, first;
    int32_t end;

    if (len == 0 || start > stop) {
        return true;
    }
    last = stop < len - 1 ? stop : len - 1;
    first = start < last ? start : last;
    for (end = last; end >= first; end--) {
        uint32_t cp = line[end].codepoint;

        if (cp != 0 && cp != ' ') {
            break;
        }
    }
    for (int32_t c = first; c <= end; c++) {
        uint32_t one;
        size_t n;
        const uint32_t *cps;

        if (line[c].codepoint == 0) {
            continue;
        }
        cps = GridStylesText(vt->styles, line[c], &one, &n);
        for (size_t i = 0; i < n; i++) {
            char buf[4];
            size_t k = UnicodeUtf8Encode(cps[i], buf);

            if (!(k ? StrBufAppend(out, (str){ buf, k }) : StrBufAppendByte(out, '?'))) {
                return false;
            }
        }
    }
    return true;
}

static char *
DrawSelCopy(const vt_state *vt, const selection *s, size_t *len)
{
    str_buf out = { 0 };
    sel_point lo, hi;

    *len = 0;
    if (!s->on || vt->cols == 0 || vt->rows == 0) {
        char *empty = malloc(1);

        if (empty) {
            empty[0] = 0;
        }
        return empty;
    }
    DrawSelBounds(s, vt->cols, &lo, &hi);
    for (uint16_t row = lo.row; row <= hi.row; row++) {
        uint16_t start = row == lo.row ? lo.col : 0;
        uint16_t stop = row == hi.row ? hi.col : vt->cols - 1;

        if ((row != lo.row && !StrBufAppendByte(&out, '\n')) ||
            !DrawSelAppendLine(&out, vt, VtRowCells(vt, row), vt->cols, start, stop)) {
            StrBufFree(&out);
            return NULL;
        }
        if (row == hi.row) {
            break;
        }
    }
    if (!StrBufAppendByte(&out, 0)) {
        StrBufFree(&out);
        return NULL;
    }
    *len = out.len - 1;
    return out.ptr;
}

static bool
DrawLinkSpanContains(link_span s, uint32_t i)
{
    return i >= s.lo && i <= s.hi;
}

static bool
DrawLinkSetAt(const link_set *set, uint32_t i, link_span *out)
{
    for (uint16_t k = 0; k < set->n; k++) {
        if (set->spans[k].lo > i) {
            return false;
        }
        if (set->spans[k].hi >= i) {
            *out = set->spans[k];
            return true;
        }
    }
    return false;
}

static void
DrawLinkSetRowSigs(const link_set *set, uint16_t cols, uint32_t *out, uint32_t n)
{
    memset(out, 0, n * sizeof *out);
    for (uint16_t k = 0; k < set->n; k++) {
        link_span s = set->spans[k];
        uint32_t last = s.hi / cols;

        if (n && last > n - 1) {
            last = n - 1;
        }
        for (uint32_t r = s.lo / cols; r <= last && r < n; r++) {
            uint32_t r0 = r * cols;
            uint32_t a = (s.lo > r0 ? s.lo : r0) - r0;
            uint32_t b = (s.hi < r0 + cols - 1 ? s.hi : r0 + cols - 1) - r0;

            out[r] = (out[r] * 0x9E3779B1u) ^ (((a << 16) | b) + 1);
        }
    }
}

static bool
DrawLinkHyperlinkAt(const vt_state *vt, uint16_t col, uint16_t row, str *out)
{
    uint32_t id;

    if (col >= vt->cols || row >= vt->rows) {
        return false;
    }
    id = GridStyleLinkId(VtStyleOf(vt, VtCell(vt, row, col)));
    return id != 0 && VtHyperlinksGet(&vt->hyperlinks, id, out);
}

static inline __attribute__((always_inline)) uint32_t
DrawLinkCp(const vt_state *vt, uint32_t i)
{
    return VtRowCells(vt, (uint16_t)(i / vt->cols))[i % vt->cols].codepoint;
}

static inline __attribute__((always_inline)) bool
DrawLinkWrapped(const vt_state *vt, uint16_t row)
{
    return GridViewRowWrapped(VtGridConst(vt), row);
}

static bool
DrawLinkIsWordChar(uint32_t cp)
{
    return cp < 0x80 && ((cp >= '0' && cp <= '9') || (cp >= 'a' && cp <= 'z') || (cp >= 'A' && cp <= 'Z') || cp == '_');
}

static bool
DrawLinkBoundary(uint32_t cp)
{
    return !DrawLinkIsWordChar(cp) && cp != '.' && cp != '/' && cp != '@' && cp != '-';
}

static bool
DrawLinkMatches(const vt_state *vt, uint32_t i, const char *s)
{
    for (uint32_t k = 0; s[k]; k++) {
        if (DrawLinkCp(vt, i + k) != (uint8_t)s[k]) {
            return false;
        }
    }
    return true;
}

static bool
DrawLinkUrlAt(const vt_state *vt, uint32_t at, uint32_t end, link_span *out)
{
    uint32_t j, body, e;
    int32_t paren = 0, bracket = 0;

    if (DrawLinkCp(vt, at) == 'w') {
        bool dot = false;
        uint32_t host_len = 0;

        if (at + 4 > end || !DrawLinkMatches(vt, at, "www.")) {
            return false;
        }
        for (j = at + 4; j < end; j++) {
            uint32_t c = DrawLinkCp(vt, j);

            if ((DrawLinkIsWordChar(c) && c != '_') || c == '-') {
                host_len++;
            } else if (c == '.' && host_len != 0) {
                if (j + 1 < end && DrawLinkIsWordChar(DrawLinkCp(vt, j + 1))) {
                    dot = true;
                }
            } else {
                break;
            }
        }
        if (!dot) {
            return false;
        }
        j = at + 4;
    } else {
        if (at + 7 > end || !DrawLinkMatches(vt, at, "http")) {
            return false;
        }
        j = at + 4;
        if (DrawLinkCp(vt, j) == 's') {
            j++;
        }
        if (j + 3 > end || !DrawLinkMatches(vt, j, "://")) {
            return false;
        }
        j += 3;
    }
    body = j;
    for (; j < end; j++) {
        uint32_t c = DrawLinkCp(vt, j);

        if (c >= 0x80 || !UnicodeUriIsByte((uint8_t)c)) {
            break;
        }
        paren += c == '(' ? 1 : c == ')' ? -1 : 0;
        bracket += c == '[' ? 1 : c == ']' ? -1 : 0;
    }
    for (e = j; e > body; e--) {
        uint32_t c = DrawLinkCp(vt, e - 1);
        bool drop;

        switch (c) {
        case '.': case ',': case ';': case ':': case '!': case '?': case '\'': case '"': case '*':
            drop = true;
            break;
        case ')':
            drop = paren + 1 <= 0;
            break;
        case ']':
            drop = bracket + 1 <= 0;
            break;
        default:
            drop = false;
            break;
        }
        if (!drop) {
            break;
        }
        paren += c == ')';
        bracket += c == ']';
    }
    if (e == body) {
        return false;
    }
    *out = (link_span){ at, e - 1 };
    return true;
}

static bool
DrawLinkScanLogical(const vt_state *vt, uint16_t r0, uint16_t r1, link_set *out)
{
    uint32_t cols = vt->cols, lo = (uint32_t)r0 * cols, end = (uint32_t)r1 * cols, i = lo;

    while (i < end) {
        uint16_t r = (uint16_t)(i / cols);
        uint32_t base = (uint32_t)r * cols, c = i - base, at;
        const cell *line = VtRowCells(vt, r);
        link_span span;

        while (c < cols && line[c].codepoint != 'h' && line[c].codepoint != 'w') {
            c++;
        }
        if (c >= cols) {
            i = base + cols;
            continue;
        }
        at = base + c;
        if ((at > lo && !DrawLinkBoundary(DrawLinkCp(vt, at - 1))) || !DrawLinkUrlAt(vt, at, end, &span)) {
            i = at + 1;
            continue;
        }
        if (out->n == LINK_SET_MAX) {
            return false;
        }
        out->spans[out->n++] = span;
        i = span.hi + 1;
    }
    return true;
}

static void
DrawLinkScan(const vt_state *vt, link_set *out)
{
    uint16_t rows = vt->rows, r = 0;

    out->n = 0;
    if (vt->cols == 0 || rows == 0) {
        return;
    }
    while (r < rows) {
        uint16_t r0 = r;

        while (r + 1 < rows && DrawLinkWrapped(vt, r)) {
            r++;
        }
        r++;
        if (!DrawLinkScanLogical(vt, r0, r, out)) {
            return;
        }
    }
}

static void
DrawLinkUpdate(const vt_state *vt, const link_set *prev, int32_t scroll, bool *dirty, const bool *old_wraps, link_set *out)
{
    uint16_t cols = vt->cols, rows = vt->rows, r = 0;
    int64_t total = (int64_t)rows * cols, delta = (int64_t)scroll * cols;
    uint32_t k = (uint32_t)(scroll < 0 ? -(int64_t)scroll : scroll);
    link_span carried[LINK_SET_MAX];
    size_t nc = 0, ci = 0;

    if (prev->n == LINK_SET_MAX) {
        DrawLinkScan(vt, out);
        return;
    }
    out->n = 0;
    if (cols == 0 || rows == 0) {
        return;
    }
    for (uint16_t i = 0; i < rows; i++) {
        if (DrawLinkWrapped(vt, i) == old_wraps[i]) {
            continue;
        }
        dirty[i] = true;
        if (i + 1 < rows) {
            dirty[i + 1] = true;
        }
    }
    if (k > rows) {
        k = rows;
    }
    if (scroll > 0) {
        memset(dirty + rows - k, 1, k);
        dirty[0] = true;
    }
    if (scroll < 0) {
        memset(dirty, 1, k);
    }
    for (uint16_t s = 0; s < prev->n; s++) {
        int64_t lo = (int64_t)prev->spans[s].lo - delta, hi = (int64_t)prev->spans[s].hi - delta;

        if (hi < 0 || lo >= total) {
            continue;
        }
        if (lo < 0 || hi >= total) {
            int64_t a = lo < 0 ? 0 : lo, b = hi >= total ? total - 1 : hi;

            dirty[a / cols] = true;
            dirty[b / cols] = true;
            continue;
        }
        carried[nc++] = (link_span){ (uint32_t)lo, (uint32_t)hi };
    }
    while (r < rows) {
        uint16_t r0 = r;
        bool any = dirty[r];
        uint32_t lo, end;

        while (r + 1 < rows && DrawLinkWrapped(vt, r)) {
            r++;
            any = any || dirty[r];
        }
        r++;
        lo = (uint32_t)r0 * cols;
        end = (uint32_t)r * cols;
        while (ci < nc && carried[ci].lo < lo) {
            ci++;
        }
        if (any) {
            if (!DrawLinkScanLogical(vt, r0, r, out)) {
                return;
            }
            while (ci < nc && carried[ci].lo < end) {
                ci++;
            }
            continue;
        }
        for (; ci < nc && carried[ci].lo < end; ci++) {
            if (carried[ci].hi >= end) {
                continue;
            }
            if (out->n == LINK_SET_MAX) {
                return;
            }
            out->spans[out->n++] = carried[ci];
        }
    }
}

static bool
DrawLinkFind(const vt_state *vt, uint16_t col, uint16_t row, link_span *out)
{
    uint16_t cols = vt->cols, rows = vt->rows, r0 = row, r1 = row;
    link_set set;
    link_span span;

    if (cols == 0 || rows == 0 || col >= cols || row >= rows) {
        return false;
    }
    while (r0 > 0 && DrawLinkWrapped(vt, r0 - 1)) {
        r0--;
    }
    while (r1 + 1 < rows && DrawLinkWrapped(vt, r1)) {
        r1++;
    }
    set.n = 0;
    DrawLinkScanLogical(vt, r0, r1 + 1, &set);
    if (!DrawLinkSetAt(&set, (uint32_t)row * cols + col, &span)) {
        return false;
    }
    if (span.hi == (uint32_t)rows * cols - 1 && DrawLinkWrapped(vt, rows - 1)) {
        return false;
    }
    *out = span;
    return true;
}

static bool
DrawLinkText(const vt_state *vt, link_span span, char *buf, size_t cap, str *out)
{
    uint32_t n = span.hi - span.lo + 1;

    if (n > cap) {
        return false;
    }
    for (uint32_t i = 0; i < n; i++) {
        uint32_t c = DrawLinkCp(vt, span.lo + i);

        if (c >= 0x80) {
            return false;
        }
        buf[i] = (char)c;
    }
    *out = (str){ buf, n };
    return true;
}

static bool
DrawLinkUrl(const vt_state *vt, link_span span, char *buf, size_t cap, str *out)
{
    static const char scheme[] = "http://";
    str rest;

    if (DrawLinkCp(vt, span.lo) != 'w') {
        return DrawLinkText(vt, span, buf, cap, out);
    }
    if (cap < sizeof scheme - 1) {
        return false;
    }
    memcpy(buf, scheme, sizeof scheme - 1);
    if (!DrawLinkText(vt, span, buf + sizeof scheme - 1, cap - (sizeof scheme - 1), &rest)) {
        return false;
    }
    *out = (str){ buf, sizeof scheme - 1 + rest.len };
    return true;
}

static bool
DrawLinkTargetAt(const vt_state *vt, uint16_t col, uint16_t row, char *buf, size_t cap, str *out)
{
    link_span span;

    if (DrawLinkHyperlinkAt(vt, col, row, out)) {
        return true;
    }
    return DrawLinkFind(vt, col, row, &span) && DrawLinkUrl(vt, span, buf, cap, out);
}

static uint32_t
DrawFramePack(color c)
{
    return (uint32_t)c.a << 24 | (uint32_t)c.r << 16 | (uint32_t)c.g << 8 | c.b;
}

static inline __attribute__((always_inline)) uint32_t
DrawLerpChan(uint32_t t, uint32_t fg, uint32_t bg)
{
    return (t * fg + (255 - t) * bg) * 257 >> 16;
}

static inline __attribute__((always_inline)) uint32_t
DrawMix(uint32_t bg, uint32_t fg, uint32_t t)
{
    return (bg & 0xff000000u) | DrawLerpChan(t, fg >> 16 & 0xff, bg >> 16 & 0xff) << 16 |
           DrawLerpChan(t, fg >> 8 & 0xff, bg >> 8 & 0xff) << 8 | DrawLerpChan(t, fg & 0xff, bg & 0xff);
}

static inline __attribute__((always_inline)) simd_u32x8
DrawMixVec(simd_u32x8 bg, simd_u32x8 fg, simd_u32x8 t)
{
    simd_u32x8 u = 255 - t;
    simd_u32x8 r = (t * (fg >> 16 & 0xff) + u * (bg >> 16 & 0xff)) * 257 >> 16;
    simd_u32x8 g = (t * (fg >> 8 & 0xff) + u * (bg >> 8 & 0xff)) * 257 >> 16;
    simd_u32x8 b = (t * (fg & 0xff) + u * (bg & 0xff)) * 257 >> 16;

    return (bg & 0xff000000u) | r << 16 | g << 8 | b;
}

static glyphs
DrawGlyphsOf(type_context *fonts, float size_px)
{
    glyphs g = { fonts, size_px, roundf(size_px * 0.8f) };
    cell_metrics m;

    if (fonts && FontTypeCellMetrics(fonts, size_px, &m)) {
        g.baseline = m.baseline;
    }
    return g;
}

static int
DrawFrameInit(frame *f, uint32_t width, uint32_t height)
{
    *f = (frame){ .width = width, .height = height, .dirty_full = true };
    f->pixels = malloc((size_t)width * height * sizeof *f->pixels);
    return f->pixels ? 0 : -1;
}

static int
DrawFrameOf(frame *f, const vt_state *vt)
{
    return DrawFrameInit(f, (uint32_t)vt->cols * vt->cell_px_w, (uint32_t)vt->rows * vt->cell_px_h);
}

static void
DrawFrameForgetPrev(frame *f)
{
    free(f->prev);
    f->prev = NULL;
    f->prev_len = 0;
    f->prev_cols = 0;
    f->prev_rows = 0;
    f->prev_cursor_on = false;
    f->prev_cursor_style = CURSOR_STYLE_BLOCK;
    f->prev_sel = (selection){ 0 };
}

static void
DrawFrameFree(frame *f)
{
    free(f->prev);
    free(f->pixels);
    *f = (frame){ 0 };
}

static int
DrawFrameResize(frame *f, uint32_t width, uint32_t height)
{
    uint32_t *pixels;

    if (width == f->width && height == f->height) {
        return 0;
    }
    pixels = realloc(f->pixels, (size_t)width * height * sizeof *pixels);
    if (!pixels) {
        return -1;
    }
    f->pixels = pixels;
    f->width = width;
    f->height = height;
    DrawFrameForgetPrev(f);
    f->dirty_full = true;
    f->dirty_y = 0;
    f->dirty_h = height;
    return 0;
}

static int
DrawFrameFit(frame *f, const vt_state *vt)
{
    return DrawFrameResize(f, (uint32_t)vt->cols * vt->cell_px_w, (uint32_t)vt->rows * vt->cell_px_h);
}

static bool
DrawFrameDamage(const frame *f, uint32_t *y, uint32_t *h)
{
    if (f->dirty_full) {
        *y = 0;
        *h = f->height;
        return true;
    }
    if (f->dirty_h == 0) {
        return false;
    }
    *y = f->dirty_y;
    *h = f->dirty_h;
    return true;
}

static bool
DrawFrameDamaged(const frame *f)
{
    uint32_t y, h;

    return DrawFrameDamage(f, &y, &h);
}

static void
DrawFrameInvalidate(frame *f)
{
    f->prev_rows = 0;
    f->dirty_full = true;
    f->dirty_y = 0;
    f->dirty_h = f->height;
}

static bool
DrawFrameEnsurePrev(frame *f, uint16_t cols, uint16_t rows)
{
    size_t n = (size_t)cols * rows;

    if (f->prev_len == n && f->prev_cols == cols && f->prev_rows == rows) {
        return true;
    }
    if (f->prev_len == n) {
        f->prev_cols = cols;
        f->prev_rows = rows;
        return false;
    }
    DrawFrameForgetPrev(f);
    f->prev = malloc(n * sizeof *f->prev);
    if (!f->prev) {
        return false;
    }
    f->prev_len = n;
    f->prev_cols = cols;
    f->prev_rows = rows;
    return false;
}

static inline __attribute__((always_inline)) bool
DrawRowEql(const cell *a, const cell *b, uint16_t cols)
{
    return memcmp(a, b, (size_t)cols * sizeof *a) == 0;
}

static color
DrawEffectiveBg(style st, bool reverse)
{
    return ((st.attrs & ATTR_INVERSE) != 0) != reverse ? st.fg : st.bg;
}

static color
DrawEffectiveFg(style st, bool reverse)
{
    color fg = ((st.attrs & ATTR_INVERSE) != 0) != reverse ? st.bg : st.fg;

    if (st.attrs & ATTR_DIM) {
        fg = (color){ fg.r / 2, fg.g / 2, fg.b / 2, fg.a };
    }
    return fg;
}

static inline __attribute__((always_inline)) draw_colors
DrawPaintColors(const vt_state *vt, style st, bool selected)
{
    bool rev = vt->flags.reverse;
    draw_colors c = { DrawEffectiveFg(st, rev), DrawEffectiveBg(st, rev) };

    if (selected) {
        if (vt->has_sel_fg || vt->has_sel_bg) {
            c.fg = vt->has_sel_fg ? vt->sel_fg : c.fg;
            c.bg = vt->has_sel_bg ? vt->sel_bg : c.bg;
        } else {
            color tmp = c.fg;

            c.fg = c.bg;
            c.bg = tmp;
        }
    }
    return c;
}

static uint32_t
DrawPadColor(const vt_state *vt)
{
    return DrawFramePack(vt->flags.reverse ? vt->scheme.fg : vt->scheme.bg);
}

static void
DrawFillRect(frame *f, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, uint32_t color)
{
    if (w == f->width && x0 == 0) {
        uint32_t *p = f->pixels + (size_t)y0 * f->width;
        size_t n = (size_t)h * f->width;

        for (size_t i = 0; i < n; i++) {
            p[i] = color;
        }
        return;
    }
    for (uint32_t y = 0; y < h; y++) {
        uint32_t *p = f->pixels + (size_t)(y0 + y) * f->width + x0;

        for (uint32_t i = 0; i < w; i++) {
            p[i] = color;
        }
    }
}

static void
DrawInvertRect(frame *f, uint32_t x0, uint32_t y0, uint32_t w, uint32_t h)
{
    for (uint32_t y = 0; y < h; y++) {
        uint32_t *p = f->pixels + (size_t)(y0 + y) * f->width + x0;

        for (uint32_t x = 0; x < w; x++) {
            p[x] ^= 0x00ffffffu;
        }
    }
}

static void
DrawPaintCursor(frame *f, uint16_t col, uint16_t row, uint32_t cell_w, uint32_t cell_h, cursor_style style)
{
    uint32_t x0 = (uint32_t)col * cell_w, y0 = (uint32_t)row * cell_h;

    switch (style) {
    case CURSOR_STYLE_UNDERLINE: {
        uint32_t h = cell_h < 2 ? cell_h : 2;

        h = h ? h : 1;
        DrawInvertRect(f, x0, y0 + cell_h - h, cell_w, h);
        break;
    }
    case CURSOR_STYLE_BAR: {
        uint32_t w = cell_w < 2 ? cell_w : 2;

        DrawInvertRect(f, x0, y0, w ? w : 1, cell_h);
        break;
    }
    default:
        DrawInvertRect(f, x0, y0, cell_w, cell_h);
        break;
    }
}

static void
DrawMarkDirtyStrip(frame *f, uint16_t row, uint32_t cell_h)
{
    uint32_t y = (uint32_t)row * cell_h, y0, y1;

    if (f->dirty_h == 0) {
        f->dirty_y = y;
        f->dirty_h = cell_h;
        return;
    }
    y1 = f->dirty_y + f->dirty_h > y + cell_h ? f->dirty_y + f->dirty_h : y + cell_h;
    y0 = f->dirty_y < y ? f->dirty_y : y;
    f->dirty_y = y0;
    f->dirty_h = y1 - y0;
}

static bool
DrawRunUniformBg(const vt_state *vt, uint16_t start, uint16_t end, uint32_t *out)
{
    const styles *st = vt->styles;
    bool rev = vt->flags.reverse;
    style_id id;
    uint32_t bg;

    if (start >= end || vt->cols == 0) {
        return false;
    }
    id = VtRowCells(vt, start)[0].style;
    bg = DrawFramePack(DrawEffectiveBg(GridStylesGet(st, id), rev));
    for (uint16_t r = start; r < end; r++) {
        const cell *line = VtRowCells(vt, r);

        for (uint16_t c = 0; c < vt->cols; c++) {
            if (line[c].style == id) {
                continue;
            }
            if (DrawFramePack(DrawEffectiveBg(GridStylesOf(st, line[c]), rev)) != bg) {
                return false;
            }
            id = line[c].style;
        }
    }
    *out = bg;
    return true;
}

static void
DrawPaintBg(frame *f, const vt_state *vt, const cell *line, uint16_t row, uint32_t cell_w, uint32_t cell_h, const selection *sel)
{
    uint32_t y0 = (uint32_t)row * cell_h;
    uint16_t cols = vt->cols, c = 0;
    const styles *st = vt->styles;

    while (c < cols) {
        bool in_sel = DrawSelContains(sel, c, row, cols);
        uint32_t bg = DrawFramePack(DrawPaintColors(vt, GridStylesOf(st, line[c]), in_sel).bg);
        uint16_t n = 1;

        for (; c + n < cols; n++) {
            bool next_sel = DrawSelContains(sel, c + n, row, cols);

            if (line[c + n].style == line[c].style && next_sel == in_sel) {
                continue;
            }
            if (DrawFramePack(DrawPaintColors(vt, GridStylesOf(st, line[c + n]), next_sel).bg) != bg) {
                break;
            }
        }
        DrawFillRect(f, (uint32_t)c * cell_w, y0, (uint32_t)n * cell_w, cell_h, bg);
        c += n;
    }
}

static void
DrawFillRun(frame *f, const vt_state *vt, uint16_t start, uint16_t end, uint32_t cell_w, uint32_t cell_h, const selection *sel)
{
    uint32_t bg;

    if (!DrawSelOverlapsRows(sel, start, end, vt->cols) && DrawRunUniformBg(vt, start, end, &bg)) {
        DrawFillRect(f, 0, (uint32_t)start * cell_h, f->width, (uint32_t)(end - start) * cell_h, bg);
    } else {
        for (uint16_t r = start; r < end; r++) {
            DrawPaintBg(f, vt, VtRowCells(vt, r), r, cell_w, cell_h, sel);
        }
    }
    for (uint16_t r = start; r < end; r++) {
        DrawMarkDirtyStrip(f, r, cell_h);
    }
}

static bool
DrawMustPaintCursorRow(uint16_t row, cursor prev, bool prev_on, cursor cur, bool cur_on)
{
    bool was = prev_on && prev.row == row, now = cur_on && cur.row == row;

    if (!was && !now) {
        return false;
    }
    return !(was && now && prev.col == cur.col);
}

static bool
DrawMayHaveScrolled(const vt_state *vt, uint16_t rows)
{
    uint32_t dirty = 0;

    if (VtScrollOffset(vt) != 0) {
        return true;
    }
    for (uint16_t r = 0; r < rows; r++) {
        dirty += VtLineDirty(vt, r);
    }
    return dirty * 2 >= rows;
}

static uint32_t
DrawShiftedHits(const vt_state *vt, const cell *prev, uint16_t cols, uint16_t rows, uint16_t k, draw_shift dir, uint32_t beat)
{
    uint32_t hits = 0;

    for (uint16_t r = 0; r + k < rows; r++) {
        uint16_t s = dir == DRAW_SHIFT_UP ? r : r + k, p = dir == DRAW_SHIFT_UP ? r + k : r;

        if (hits + (uint32_t)(rows - k - r) <= beat) {
            return hits;
        }
        hits += DrawRowEql(VtRowCells(vt, s), prev + (size_t)p * cols, cols);
    }
    return hits;
}

static int32_t
DrawScrollDelta(const vt_state *vt, const cell *prev, size_t prev_len, uint16_t cols, uint16_t rows)
{
    int32_t best = 0;
    uint32_t best_hits;
    uint16_t last = rows - 1;

    if (rows < 2 || prev_len != (size_t)cols * rows) {
        return 0;
    }
    best_hits = DrawShiftedHits(vt, prev, cols, rows, 0, DRAW_SHIFT_UP, 0);
    for (int d = 0; d < 2; d++) {
        draw_shift dir = d == 0 ? DRAW_SHIFT_UP : DRAW_SHIFT_DOWN;
        uint16_t edge = dir == DRAW_SHIFT_UP ? 0 : last;
        const cell *edge_row = VtRowCells(vt, edge);
        uint32_t tries = 0;

        for (uint16_t k = 1; k < rows && tries < DRAW_SCROLL_TRIES; k++) {
            uint16_t p = dir == DRAW_SHIFT_UP ? k : last - k;
            uint32_t hits;

            if (!DrawRowEql(edge_row, prev + (size_t)p * cols, cols)) {
                continue;
            }
            tries++;
            hits = DrawShiftedHits(vt, prev, cols, rows, k, dir, best_hits);
            if (hits > best_hits) {
                best_hits = hits;
                best = dir == DRAW_SHIFT_UP ? k : -(int32_t)k;
                if (hits == (uint32_t)(rows - k)) {
                    return best;
                }
            }
        }
    }
    return best;
}

static void
DrawShiftPixels(frame *f, uint32_t px_rows, draw_shift dir)
{
    size_t strip = (size_t)px_rows * f->width, len = (size_t)f->width * f->height, n;

    if (strip == 0 || len <= strip) {
        return;
    }
    n = len - strip;
    if (dir == DRAW_SHIFT_UP) {
        memmove(f->pixels, f->pixels + strip, n * sizeof *f->pixels);
    } else {
        memmove(f->pixels + strip, f->pixels, n * sizeof *f->pixels);
    }
}

static void
DrawShiftPrev(frame *f, uint16_t cols, uint16_t rows, uint16_t k, draw_shift dir)
{
    size_t off = (size_t)cols * k, n;

    if (k >= rows) {
        return;
    }
    n = (size_t)cols * (rows - k);
    if (dir == DRAW_SHIFT_UP) {
        memmove(f->prev, f->prev + off, n * sizeof *f->prev);
    } else {
        memmove(f->prev + off, f->prev, n * sizeof *f->prev);
    }
}

static void
DrawShiftRows(void *flags, size_t elem, uint16_t k, draw_shift dir)
{
    uint8_t *p = flags;

    if (k >= DRAW_MAX_ROWS) {
        memset(p, 0, DRAW_MAX_ROWS * elem);
        return;
    }
    if (dir == DRAW_SHIFT_UP) {
        memmove(p, p + k * elem, (DRAW_MAX_ROWS - k) * elem);
        memset(p + (DRAW_MAX_ROWS - k) * elem, 0, k * elem);
    } else {
        memmove(p + k * elem, p, (DRAW_MAX_ROWS - k) * elem);
        memset(p, 0, k * elem);
    }
}

static void
DrawImageRows(const vt_state *vt, uint16_t rows, bool *out)
{
    const kitty_store *store = &vt->kitty;
    int64_t base = VtImageBase(vt), lim = rows < DRAW_MAX_ROWS ? rows : DRAW_MAX_ROWS;

    for (size_t i = 0; i < store->placements_len; i++) {
        const kitty_placement *p = &store->placements[i];
        int64_t r0, r1;

        if (p->screen != vt->which) {
            continue;
        }
        r0 = p->row - base;
        r0 = r0 > 0 ? r0 : 0;
        r1 = GraphicsKittyPlacementEnd(p) - base;
        r1 = r1 < lim ? r1 : lim;
        for (int64_t r = r0; r < r1; r++) {
            out[r] = true;
        }
    }
    if (store->virtuals_len == 0) {
        return;
    }
    for (uint16_t r = 0; r < lim; r++) {
        const cell *line = VtRowCells(vt, r);

        for (uint16_t c = 0; c < vt->cols; c++) {
            if (GridCellIsCluster(line[c]) && GridStylePlaceholderImage(GridStylesOf(vt->styles, line[c])) != 0) {
                out[r] = true;
                break;
            }
        }
    }
}

static inline uint64_t
DrawHashMix(uint64_t h, uint64_t v)
{
    h = (h ^ v) * 0x9E3779B97F4A7C15ull;
    return h ^ h >> 29;
}

static uint64_t
DrawImageSignature(const vt_state *vt, uint8_t which, uint32_t cell_w, uint32_t cell_h)
{
    const kitty_store *store = &vt->kitty;
    uint64_t h = 0x243F6A8885A308D3ull;
    bool any = false;

    for (size_t i = 0; i < store->placements_len; i++) {
        const kitty_placement *p = &store->placements[i];
        const kitty_image *img;
        uint64_t w, ht;

        if (p->screen != which) {
            continue;
        }
        any = true;
        h = DrawHashMix(h, p->image_id);
        h = DrawHashMix(h, (uint64_t)p->row);
        h = DrawHashMix(h, (uint64_t)(uint32_t)p->col);
        h = DrawHashMix(h, (uint64_t)p->src_x << 32 | p->src_y);
        h = DrawHashMix(h, (uint64_t)p->src_w << 32 | p->src_h);
        img = GraphicsKittyStoreFind(store, p->image_id);
        if (!img) {
            continue;
        }
        GraphicsKittyPlacementPixelSize(p, img, cell_w, cell_h, &w, &ht);
        h = DrawHashMix(h, img->serial);
        h = DrawHashMix(h, img->rgba ? (uint64_t)img->width * img->height * 4 : 0);
        h = DrawHashMix(h, w);
        h = DrawHashMix(h, ht);
    }
    for (size_t i = 0; i < store->virtuals_len; i++) {
        const kitty_virtual *v = &store->virtuals[i];
        const kitty_image *img;

        any = true;
        h = DrawHashMix(h, (uint64_t)v->image_id << 32 | v->place_id);
        h = DrawHashMix(h, (uint64_t)v->columns << 32 | v->rows);
        img = GraphicsKittyStoreFind(store, v->image_id);
        if (!img) {
            continue;
        }
        h = DrawHashMix(h, img->serial);
        h = DrawHashMix(h, img->rgba ? (uint64_t)img->width * img->height * 4 : 0);
    }
    return any ? h | 1 : 0;
}

static draw_step
DrawStepInit(uint64_t n, uint64_t num, uint64_t den)
{
    unsigned __int128 total = (unsigned __int128)n * num;

    return (draw_step){ (uint64_t)(total / den), (uint64_t)(total % den), num / den, num % den, den };
}

static inline __attribute__((always_inline)) void
DrawStepNext(draw_step *s)
{
    s->q += s->q_step;
    if (s->rem >= s->den - s->r_step) {
        s->rem -= s->den - s->r_step;
        s->q++;
    } else {
        s->rem += s->r_step;
    }
}

static void
DrawBlitRgba(frame *f, const uint8_t *rgba, uint32_t stride_w, uint32_t src_x, uint32_t src_y, uint32_t src_w, uint32_t src_h,
             int64_t dest_x, int64_t dest_y, uint64_t dest_w, uint64_t dest_h, uint32_t clip_x0, uint32_t clip_x1, uint32_t clip_y0,
             uint32_t clip_y1)
{
    int64_t x0, y0, x1, y1;
    __int128 ex, ey;
    draw_step xs, ys;

    if (src_w == 0 || src_h == 0 || dest_w == 0 || dest_h == 0) {
        return;
    }
    x0 = (int64_t)clip_x0 > dest_x ? (int64_t)clip_x0 : dest_x;
    y0 = (int64_t)clip_y0 > dest_y ? (int64_t)clip_y0 : dest_y;
    ex = (__int128)dest_x + dest_w;
    ey = (__int128)dest_y + dest_h;
    x1 = (int64_t)(ex < (f->width < clip_x1 ? f->width : clip_x1) ? ex : (f->width < clip_x1 ? f->width : clip_x1));
    y1 = (int64_t)(ey < (f->height < clip_y1 ? f->height : clip_y1) ? ey : (f->height < clip_y1 ? f->height : clip_y1));
    if (x0 >= x1 || y0 >= y1) {
        return;
    }
    xs = DrawStepInit((uint64_t)(x0 - dest_x), src_w, dest_w);
    ys = DrawStepInit((uint64_t)(y0 - dest_y), src_h, dest_h);
    for (int64_t py = y0; py < y1; py++) {
        uint32_t sy = src_y + (uint32_t)ys.q;
        uint32_t *dst = f->pixels + (size_t)py * f->width;
        draw_step xc = xs;

        DrawStepNext(&ys);
        for (int64_t px = x0; px < x1; px++) {
            uint32_t sx = src_x + (uint32_t)xc.q;
            const uint8_t *s = rgba + ((size_t)sy * stride_w + sx) * 4;
            uint32_t a = s[3], c;

            DrawStepNext(&xc);
            if (a == 0) {
                continue;
            }
            c = 0xff000000u | (uint32_t)s[0] << 16 | (uint32_t)s[1] << 8 | s[2];
            dst[px] = a == 255 ? c : DrawMix(dst[px], c, a);
        }
    }
}

static void
DrawBlitKitty(frame *f, const vt_state *vt, uint32_t cell_w, uint32_t cell_h, uint32_t clip_y0, uint32_t clip_y1)
{
    const kitty_store *store = &vt->kitty;
    int64_t base;

    if (store->placements_len == 0) {
        return;
    }
    base = VtImageBase(vt);
    for (size_t i = 0; i < store->placements_len; i++) {
        const kitty_placement *p = &store->placements[i];
        const kitty_image *img;
        uint64_t w, h;
        kitty_rect src;

        if (p->screen != vt->which || !(img = GraphicsKittyStoreFind(store, p->image_id)) || !img->rgba) {
            continue;
        }
        GraphicsKittyPlacementPixelSize(p, img, cell_w, cell_h, &w, &h);
        src = GraphicsKittyPlacementCrop(p, img);
        DrawBlitRgba(f, img->rgba, img->width, src.x, src.y, src.w, src.h, (int64_t)p->col * cell_w, (p->row - base) * cell_h, w, h,
                     0, f->width, clip_y0, clip_y1);
    }
}

static draw_placeholder
DrawPlaceholderOf(const uint32_t *cps, size_t n, uint32_t low, const draw_placeholder *left)
{
    uint32_t row = 0, col = 0, msb = 0;
    bool has_row = n > 1 && GraphicsKittyDiacriticValue(cps[1], &row);
    bool has_col = n > 2 && GraphicsKittyDiacriticValue(cps[2], &col);
    bool has_msb = n > 3 && GraphicsKittyDiacriticValue(cps[3], &msb);
    draw_placeholder ph = { low, has_row ? row : 0, has_col ? col : 0 };

    if (has_msb) {
        ph.image |= (msb & 0xff) << 24;
    }
    if (left) {
        bool same = (left->image & 0xffffff) == low && (!has_msb || left->image == ph.image) && (!has_row || row == left->row);

        if (same && !has_col) {
            ph.image = left->image;
            ph.row = left->row;
            ph.col = left->col + 1;
        }
    }
    return ph;
}

static void
DrawPlaceholder(frame *f, const vt_state *vt, draw_placeholder ph, uint32_t x0, uint32_t y0, uint32_t cell_w, uint32_t cell_h, clip cl)
{
    const kitty_store *store = &vt->kitty;
    const kitty_image *img;
    kitty_virtual v;
    kitty_span box;
    uint64_t box_w, box_h, dest_w, dest_h;
    int64_t dx, dy, cy0, cy1;

    if (!GraphicsKittyStoreVirtualFor(store, ph.image, 0, &v) || !(img = GraphicsKittyStoreFind(store, ph.image))) {
        return;
    }
    if (img->width == 0 || img->height == 0 || !img->rgba) {
        return;
    }
    box = GraphicsKittyVirtualCells(&v, img, cell_w, cell_h);
    if (ph.row >= box.rows || ph.col >= box.cols) {
        return;
    }
    box_w = (uint64_t)box.cols * cell_w;
    box_h = (uint64_t)box.rows * cell_h;
    dest_w = box_w;
    dest_h = box_h;
    if ((unsigned __int128)img->width * box_h > (unsigned __int128)img->height * box_w) {
        dest_h = (uint64_t)((unsigned __int128)img->height * box_w / img->width);
        dest_h = dest_h ? dest_h : 1;
    } else {
        dest_w = (uint64_t)((unsigned __int128)img->width * box_h / img->height);
        dest_w = dest_w ? dest_w : 1;
    }
    dx = (int64_t)x0 - (int64_t)ph.col * cell_w + (int64_t)((box_w - dest_w) / 2);
    dy = (int64_t)y0 - (int64_t)ph.row * cell_h + (int64_t)((box_h - dest_h) / 2);
    cy0 = cl.y0 > (int64_t)y0 ? cl.y0 : (int64_t)y0;
    cy1 = cl.y1 < (int64_t)y0 + cell_h ? cl.y1 : (int64_t)y0 + cell_h;
    cy1 = cy1 > cy0 ? cy1 : cy0;
    DrawBlitRgba(f, img->rgba, img->width, 0, 0, img->width, img->height, dx, dy, dest_w, dest_h, x0, x0 + cell_w, (uint32_t)cy0,
                 (uint32_t)cy1);
}

static void
DrawUnderline(frame *f, uint32_t x0, uint32_t y0, uint32_t cell_w, uint32_t cell_h, uint32_t color, underline style)
{
    uint32_t y_base = y0 + (cell_h > 2 ? cell_h - 2 : 0);
    uint32_t *row = f->pixels + (size_t)y_base * f->width + x0;

    switch (style) {
    case UNDERLINE_DOUBLE: {
        uint32_t y2 = y0 + (cell_h > 4 ? cell_h - 4 : 0);
        uint32_t *row2 = f->pixels + (size_t)y2 * f->width + x0;

        for (uint32_t x = 0; x < cell_w; x++) {
            row[x] = color;
            row2[x] = color;
        }
        break;
    }
    case UNDERLINE_CURLY:
        for (uint32_t x = 0; x < cell_w; x++) {
            uint32_t wave = (x / 2) % 2;
            uint32_t uy = y_base > wave ? y_base - wave : 0;

            f->pixels[(size_t)uy * f->width + x0 + x] = color;
        }
        break;
    case UNDERLINE_DOTTED:
        for (uint32_t x = 0; x < cell_w; x += 2) {
            row[x] = color;
        }
        break;
    case UNDERLINE_DASHED:
        for (uint32_t x = 0; x < cell_w; x++) {
            if (x % 6 < 4) {
                row[x] = color;
            }
        }
        break;
    default:
        for (uint32_t x = 0; x < cell_w; x++) {
            row[x] = color;
        }
        break;
    }
}

static void
DrawStrikethrough(frame *f, uint32_t x0, uint32_t y0, uint32_t cell_w, uint32_t cell_h, float baseline, uint32_t color)
{
    uint32_t thick = cell_h / 16 ? cell_h / 16 : 1;
    float m = roundf(baseline * 0.62f);
    uint32_t mid = m > 0 ? (uint32_t)m : 0;
    uint32_t a = mid > thick / 2 ? mid - thick / 2 : 0, b = cell_h > thick ? cell_h - thick : 0;
    uint32_t top = a < b ? a : b;

    for (uint32_t t = 0; t < thick; t++) {
        uint32_t *row = f->pixels + (size_t)(y0 + top + t) * f->width + x0;

        for (uint32_t x = 0; x < cell_w; x++) {
            row[x] = color;
        }
    }
}

static inline __attribute__((always_inline)) bool
DrawGlyphRect(const glyph *g, int32_t ox, int32_t oy, clip c, draw_glyph_rect *r)
{
    int32_t x0, y0, x1, y1;

    if (g->width == 0 || g->height == 0) {
        return false;
    }
    x0 = ox > c.x0 ? ox : c.x0;
    y0 = oy > c.y0 ? oy : c.y0;
    x1 = ox + g->width < c.x1 ? ox + g->width : c.x1;
    y1 = oy + g->height < c.y1 ? oy + g->height : c.y1;
    if (x0 >= x1 || y0 >= y1) {
        return false;
    }
    *r = (draw_glyph_rect){ (uint32_t)x0, (uint32_t)y0, (uint32_t)(x1 - x0), (uint32_t)(y1 - y0), g->atlas_x + (uint32_t)(x0 - ox),
                            g->atlas_y + (uint32_t)(y0 - oy) };
    return true;
}

static void
DrawBlitColorGlyph(frame *f, const glyph *g, const uint32_t *atlas, uint32_t atlas_w, int32_t ox, int32_t oy, clip c)
{
    draw_glyph_rect r;

    if (!DrawGlyphRect(g, ox, oy, c, &r)) {
        return;
    }
    for (uint32_t row = 0; row < r.h; row++) {
        const uint32_t *src = atlas + (size_t)(r.ay + row) * atlas_w + r.ax;
        uint32_t *dst = f->pixels + (size_t)(r.y + row) * f->width + r.x;

        for (uint32_t col = 0; col < r.w; col++) {
            uint32_t px = src[col], a = px >> 24;

            if (a == 0) {
                continue;
            }
            dst[col] = a == 255 ? px | 0xff000000u : DrawMix(dst[col], px | 0xff000000u, a);
        }
    }
}

static inline __attribute__((always_inline)) void
DrawBlitCover8(uint32_t *dst, const uint8_t *src, simd_u32x8 fg_v, simd_u32x8 bg_v)
{
    typedef uint8_t u8x8 __attribute__((vector_size(8)));
    uint64_t bits;
    u8x8 c8;
    simd_u32x8 t, out, full, zero, dest;

    memcpy(&bits, src, 8);
    if (bits == 0) {
        return;
    }
    if (bits == ~0ull) {
        memcpy(dst, &fg_v, sizeof fg_v);
        return;
    }
    memcpy(&c8, &bits, 8);
    t = __builtin_convertvector(c8, simd_u32x8);
    memcpy(&dest, dst, sizeof dest);
    out = DrawMixVec(bg_v, fg_v, t);
    full = (simd_u32x8)(t == 255);
    zero = (simd_u32x8)(t == 0);
    out = (out & ~full) | (fg_v & full);
    out = (out & ~zero) | (dest & zero);
    memcpy(dst, &out, sizeof out);
}

static void
DrawBlitGlyph(frame *f, const glyph *g, const uint8_t *atlas, uint32_t atlas_w, int32_t ox, int32_t oy, uint32_t fg, uint32_t bg, clip c)
{
    simd_u32x8 fg_v = { fg, fg, fg, fg, fg, fg, fg, fg }, bg_v = { bg, bg, bg, bg, bg, bg, bg, bg };
    draw_glyph_rect r;

    if (!DrawGlyphRect(g, ox, oy, c, &r)) {
        return;
    }
    for (uint32_t row = 0; row < r.h; row++) {
        const uint8_t *src = atlas + (size_t)(r.ay + row) * atlas_w + r.ax;
        uint32_t *dst = f->pixels + (size_t)(r.y + row) * f->width + r.x;
        uint32_t col = 0;

        for (; col + 8 <= r.w; col += 8) {
            DrawBlitCover8(dst + col, src + col, fg_v, bg_v);
        }
        for (; col < r.w; col++) {
            uint32_t cover = src[col];

            if (cover == 0) {
                continue;
            }
            dst[col] = cover == 255 ? fg : DrawMix(bg, fg, cover);
        }
    }
}

static void
DrawBlitAt(frame *f, type_context *ctx, const glyph *g, float x, uint32_t y0, float baseline, uint32_t fg, uint32_t bg, clip c)
{
    int32_t ox = (int32_t)roundf(x + g->bearing_x);
    int32_t oy = (int32_t)roundf((float)y0 + baseline - g->bearing_y);

    if (g->color) {
        DrawBlitColorGlyph(f, g, (const uint32_t *)ctx->color_atlas.pixels, ctx->color_atlas.width, ox, oy, c);
    } else {
        DrawBlitGlyph(f, g, ctx->atlas.pixels, ctx->atlas.width, ox, oy, fg, bg, c);
    }
}

static uint32_t
DrawClusterBase(const uint32_t *cps, size_t n)
{
    uint32_t first = cps[0];

    if (n >= 2) {
        uint32_t second = cps[1], third = n >= 3 ? cps[2] : 0;
        uint32_t t = third > 0x11A7 && third <= 0x11C2 ? third - 0x11A7 : 0;

        if (first >= 0x1100 && first <= 0x1112 && second >= 0x1161 && second <= 0x1175) {
            return 0xAC00 + (first - 0x1100) * 588 + (second - 0x1161) * 28 + t;
        }
        if (first >= 0xAC00 && first <= 0xD7A3 && (first - 0xAC00) % 28 == 0 && second > 0x11A7 && second <= 0x11C2) {
            return first + (second - 0x11A7);
        }
    }
    return first;
}

static bool
DrawnMark(uint32_t cp)
{
    if (cp == 0x200C || cp == 0x200D || (cp >= 0xFE00 && cp <= 0xFE0F) || cp >= 0xE0000 || (cp >= 0x1F3FB && cp <= 0x1F3FF)) {
        return false;
    }
    switch (UnicodeGraphemeProps(cp).klass) {
    case GRAPHEME_EXTEND:
    case GRAPHEME_EXTEND_INCB:
    case GRAPHEME_EXTEND_LINKER:
    case GRAPHEME_SPACING_MARK:
    case GRAPHEME_LINKER_SPACING:
        return true;
    default:
        return false;
    }
}

static float
DrawMarkOverlap(const glyph *g, float origin, float x0, float x1)
{
    float lo = origin + g->bearing_x, hi = lo + g->width;

    lo = lo > x0 ? lo : x0;
    hi = hi < x1 ? hi : x1;
    return hi > lo ? hi - lo : 0;
}

static inline __attribute__((always_inline)) bool
DrawBoxChar(frame *f, uint32_t cp, style st, uint32_t x0, uint32_t y0, uint32_t cell_w, uint32_t cell_h, uint32_t fg, uint32_t bg, clip c)
{
    return cp >= 0x80 && DrawBoxPaint(f->pixels, f->width, f->height, (int32_t)x0, (int32_t)y0, cell_w, cell_h, fg, bg, c, cp,
                                      (st.attrs & ATTR_BOLD) != 0);
}

static void
DrawNoFontBox(frame *f, uint32_t x0, uint32_t y0, uint32_t cell_w, uint32_t cell_h, uint32_t fg, clip c)
{
    if (c.y0 > (int32_t)y0 || c.y1 < (int32_t)(y0 + cell_h) || cell_w <= 2 || cell_h <= 2) {
        return;
    }
    for (uint32_t y = 1; y + 1 < cell_h; y++) {
        uint32_t *row = f->pixels + (size_t)(y0 + y) * f->width + x0 + 1;

        for (uint32_t x = 0; x < cell_w - 2; x++) {
            row[x] = fg;
        }
    }
}

static font_style
DrawFaceOf(style st)
{
    return (font_style)((st.attrs & ATTR_BOLD ? FONT_STYLE_BOLD : 0) | (st.attrs & ATTR_ITALIC ? FONT_STYLE_ITALIC : 0));
}

static __attribute__((noinline)) void
DrawCluster(frame *f, const uint32_t *cps, size_t n, style st, uint32_t x0, uint32_t y0, uint32_t cell_w, uint32_t cell_h,
            type_context *ctx, float size, float baseline, uint32_t fg, uint32_t bg, clip c)
{
    uint32_t base = DrawClusterBase(cps, n);
    font_style face = DrawFaceOf(st);
    float fx0 = (float)x0, pen;
    glyph first;
    bool found;

    if (DrawBoxChar(f, base, st, x0, y0, cell_w, cell_h, fg, bg, c)) {
        return;
    }
    if (!ctx) {
        DrawNoFontBox(f, x0, y0, cell_w, cell_h, fg, c);
        return;
    }
    found = n >= 2 && cps[1] == 0xFE0F ? FontTypeEmojiGlyphFor(ctx, base, size, &first) : FontTypeGlyphFor(ctx, base, size, face, &first);
    if (!found) {
        return;
    }
    if (first.color) {
        DrawBlitAt(f, ctx, &first, fx0, y0, baseline, fg, bg, c);
        return;
    }
    if (base != ' ') {
        DrawBlitAt(f, ctx, &first, fx0, y0, baseline, fg, bg, c);
    }
    pen = fx0 + first.advance;
    for (size_t i = 1; i < n; i++) {
        glyph g;
        bool spacing;

        if (!DrawnMark(cps[i]) || !FontTypeGlyphFor(ctx, cps[i], size, face, &g) || g.color) {
            continue;
        }
        spacing = UnicodeGraphemeProps(cps[i]).width != 0;
        if (spacing) {
            DrawBlitAt(f, ctx, &g, pen, y0, baseline, fg, bg, c);
        } else {
            float cell_x1 = fx0 + (float)cell_w;

            DrawBlitAt(f, ctx, &g, DrawMarkOverlap(&g, pen, fx0, cell_x1) > DrawMarkOverlap(&g, fx0, fx0, cell_x1) ? pen : fx0, y0, baseline, fg, bg, c);
        }
        if (spacing) {
            pen += g.advance;
        }
    }
}

static void
DrawBlitLine(frame *f, const vt_state *vt, const cell *line, uint16_t row, uint32_t cell_w, uint32_t cell_h, type_context *ctx, float size,
             float baseline, clip c, const selection *sel, const link_set *links)
{
    uint32_t y0 = (uint32_t)row * cell_h, row_base = (uint32_t)row * vt->cols;
    uint16_t cols = vt->cols;
    const styles *styles = vt->styles;
    bool full_h = c.y0 <= (int32_t)y0 && c.y1 >= (int32_t)(y0 + cell_h);
    draw_placeholder left;
    bool has_left = false;
    uint16_t li = 0;

    for (uint16_t col = 0; col < cols; col++) {
        cell ce = line[col];
        uint32_t x0 = (uint32_t)col * cell_w, idx, fg, bg;
        style st;
        draw_colors painted;
        bool in_link;

        if (ce.codepoint < 0x20 || ce.codepoint == 0x7F) {
            has_left = false;
            continue;
        }
        st = GridStylesOf(styles, ce);
        if (GridStylePlaceholderImage(st) != 0 && GridCellIsCluster(ce)) {
            uint32_t one;
            size_t n;
            const uint32_t *cps = GridStylesText(styles, ce, &one, &n);

            if (cps[0] == KITTY_PLACEHOLDER) {
                draw_placeholder ph = DrawPlaceholderOf(cps, n, GridStylePlaceholderImage(st), has_left ? &left : NULL);

                DrawPlaceholder(f, vt, ph, x0, y0, cell_w, cell_h, c);
                left = ph;
                has_left = true;
                continue;
            }
        }
        has_left = false;
        if (st.attrs & ATTR_HIDDEN) {
            continue;
        }
        painted = DrawPaintColors(vt, st, DrawSelContains(sel, col, row, cols));
        fg = DrawFramePack(painted.fg);
        bg = DrawFramePack(painted.bg);
        if (GridCellIsCluster(ce)) {
            uint32_t one;
            size_t n;
            const uint32_t *cps = GridStylesText(styles, ce, &one, &n);

            DrawCluster(f, cps, n, st, x0, y0, cell_w, cell_h, ctx, size, baseline, fg, bg, c);
        } else if (ce.codepoint != ' ' && !DrawBoxChar(f, ce.codepoint, st, x0, y0, cell_w, cell_h, fg, bg, c)) {
            if (ctx) {
                glyph g;

                if (FontTypeGlyphFor(ctx, ce.codepoint, size, DrawFaceOf(st), &g)) {
                    DrawBlitAt(f, ctx, &g, (float)x0, y0, baseline, fg, bg, c);
                }
            } else {
                DrawNoFontBox(f, x0, y0, cell_w, cell_h, fg, c);
            }
        }
        idx = row_base + col;
        while (li < links->n && links->spans[li].hi < idx) {
            li++;
        }
        in_link = li < links->n && links->spans[li].lo <= idx;
        if ((GridAttrsUnderline(st.attrs) != UNDERLINE_NONE || (st.attrs & ATTR_LINK) || in_link) && full_h) {
            uint32_t ul = st.attrs & ATTR_UL_COLOR ? DrawFramePack((color){ st.ul.r, st.ul.g, st.ul.b, 255 }) : fg;

            DrawUnderline(f, x0, y0, cell_w, cell_h, ul, GridAttrsUnderline(st.attrs));
        }
        if ((st.attrs & ATTR_STRIKETHROUGH) && full_h) {
            DrawStrikethrough(f, x0, y0, cell_w, cell_h, baseline, fg);
        }
    }
}

static const char *
DrawMouseName(vt_mouse m)
{
    switch (m) {
    case MOUSE_BTN:
        return "btn";
    case MOUSE_DRAG:
        return "drag";
    case MOUSE_ANY:
        return "any";
    default:
        return "off";
    }
}

static void
DrawDebugOverlay(frame *f, const vt_state *vt, uint32_t cell_w, uint32_t cell_h, cursor cur)
{
    debug_overlay ov = vt->debug.overlay;
    const grid *g = VtGridConst(vt);
    uint32_t w = f->width, h = f->height, *pix = f->pixels;
    uint16_t cols = vt->cols, rows = vt->rows, dirty_n = 0;
    int32_t cw = (int32_t)cell_w, ch = (int32_t)cell_h, bar = cw < 2 ? (cw > 1 ? cw : 1) : 2;

    for (uint16_t r = 0; r < rows; r++) {
        int32_t y0 = (int32_t)r * ch, y1 = y0 + ch;
        bool dirty = VtLineDirty(vt, r);

        dirty_n += dirty;
        if (ov.dirty && dirty) {
            DrawHudFill(pix, w, h, 0, y0, bar, ch, HUD_DIRTY);
        }
        if (ov.wrap && GridViewRowWrapped(g, r)) {
            DrawHudFill(pix, w, h, (int32_t)cols * cw - bar, y0, bar, ch, HUD_WRAP);
        }
        if (ov.grid) {
            DrawHudHline(pix, w, h, 0, (int32_t)w, y1 - 1, HUD_GRID);
        }
        if (ov.wide) {
            const cell *line = VtRowCells(vt, r);

            for (uint16_t c = 0; c < cols; c++) {
                bool trail = line[c].codepoint == 0;
                bool lead = c + 1 < cols && line[c].codepoint != 0 && line[c].codepoint != ' ' && line[c + 1].codepoint == 0;
                int32_t x0 = (int32_t)c * cw;

                if (!trail && !lead) {
                    continue;
                }
                DrawHudHline(pix, w, h, x0, x0 + cw, y0, HUD_WIDE);
                if (ch > 1) {
                    DrawHudHline(pix, w, h, x0, x0 + cw, y0 + 1, HUD_WIDE);
                }
            }
        }
    }
    if (ov.grid) {
        for (uint16_t c = 1; c < cols; c++) {
            DrawHudVline(pix, w, h, (int32_t)c * cw, 0, (int32_t)h, HUD_GRID);
        }
    }
    if (ov.region) {
        DrawHudHline(pix, w, h, 0, (int32_t)w, (int32_t)g->scroll_top * ch, HUD_REGION);
        DrawHudHline(pix, w, h, 0, (int32_t)w, ((int32_t)g->scroll_bottom + 1) * ch - 1, HUD_REGION);
    }
    if (ov.cursor) {
        DrawHudRect(pix, w, h, (int32_t)cur.col * cw, (int32_t)cur.row * ch, cw, ch, HUD_CURSOR);
    }
    if (ov.lcf && g->wrap_pending) {
        DrawHudRect(pix, w, h, (int32_t)cur.col * cw, (int32_t)cur.row * ch, cw, ch, HUD_LCF);
    }
    if (ov.hud && h >= 8 && w >= 24) {
        char buf[120];
        int n = stbsp_snprintf(buf, sizeof buf, "%u,%u%s%s%s%s%s %s s%u %u-%u D%u o%u%s%s", cur.row, cur.col, g->wrap_pending ? " LCF" : "",
                         vt->flags.auto_wrap ? " W" : "", vt->flags.insert_mode ? " I" : "", VtAltScreen(vt) ? " ALT" : "",
                         vt->flags.reverse ? " REV" : "", DrawMouseName(vt->mouse), VtScrollOffset(vt), g->scroll_top,
                         g->scroll_bottom, dirty_n, vt->debug.last_osc, vt->flags.sync_output ? " SYNC" : "",
                         vt->host.notify_pending ? " NTF" : "");
        str text = { buf, n < 0 ? 0 : (size_t)n < sizeof buf ? (size_t)n : sizeof buf - 1 };

        DrawHudFill(pix, w, h, 1, 1, DrawHudTextWidth(text) + 4, 9, HUD_BG);
        DrawHudText(pix, w, h, 3, 3, text, HUD_FG);
    }
}

static void
DrawFramePaint(frame *f, const vt_state *vt, glyphs gl, const selection *sel)
{
    uint32_t cell_w = vt->cell_px_w, cell_h = vt->cell_px_h;
    uint16_t cols = vt->cols, rows = vt->rows, nruns = 0;
    bool have_prev, cur_on, style_changed, img_changed, use_bits, tracked = rows <= DRAW_MAX_ROWS, overlay_on, paint_all;
    cursor cur = VtCursorCell(vt);
    cursor_style cstyle = VtCursorStyle(vt);
    bool img_rows[DRAW_MAX_ROWS] = { 0 }, changed[DRAW_MAX_ROWS], wraps[DRAW_MAX_ROWS] = { 0 }, paint_buf[DRAW_MAX_ROWS] = { 0 };
    uint32_t link_rows[DRAW_MAX_ROWS] = { 0 };
    uint8_t img_which = vt->which;
    int64_t img_base = VtImageBase(vt);
    uint64_t img_sig;
    int32_t scroll = 0, erased_row = -1;
    uint16_t exposed, exposed_lo, exposed_hi;
    link_set links;
    draw_run runs[256];

    if (f->prev_styles != vt->styles || f->prev_gen != vt->styles->gen || f->prev_reverse != vt->flags.reverse) {
        f->prev_rows = 0;
        f->prev_styles = vt->styles;
        f->prev_gen = vt->styles->gen;
        f->prev_reverse = vt->flags.reverse;
    }
    have_prev = DrawFrameEnsurePrev(f, cols, rows);
    cur_on = VtCursorVisible(vt) && VtScrollOffset(vt) == 0;
    style_changed = cstyle != f->prev_cursor_style;
    f->dirty_full = false;
    f->dirty_y = 0;
    f->dirty_h = 0;

    DrawImageRows(vt, rows, img_rows);
    img_sig = DrawImageSignature(vt, img_which, cell_w, cell_h);
    if (have_prev && DrawMayHaveScrolled(vt, rows)) {
        scroll = DrawScrollDelta(vt, f->prev, f->prev_len, cols, rows);
    }
    img_changed = !have_prev || img_sig != f->prev_img_sig || img_which != f->prev_img_which || img_base - f->prev_img_base != scroll;
    exposed = 0;
    if (img_sig != 0) {
        uint32_t a = (uint32_t)(scroll < 0 ? -scroll : scroll);

        exposed = (uint16_t)(a < rows ? a : rows);
    }
    exposed_lo = scroll > 0 ? rows - exposed : 0;
    exposed_hi = scroll > 0 ? rows : exposed;
    if (scroll != 0 && f->prev_cursor_on) {
        cursor pc = f->prev_cursor;

        pc.row = pc.row < rows ? pc.row : rows - 1;
        pc.col = pc.col < cols ? pc.col : cols - 1;
        DrawPaintCursor(f, pc.col, pc.row, cell_w, cell_h, f->prev_cursor_style);
        erased_row = (int32_t)pc.row - scroll;
    }
    if (scroll != 0) {
        draw_shift dir = scroll > 0 ? DRAW_SHIFT_UP : DRAW_SHIFT_DOWN;
        uint16_t n = (uint16_t)(scroll < 0 ? -scroll : scroll);

        DrawShiftPixels(f, (uint32_t)n * cell_h, dir);
        DrawShiftPrev(f, cols, rows, n, dir);
        DrawShiftRows(f->prev_img_rows, sizeof f->prev_img_rows[0], n, dir);
        DrawShiftRows(f->prev_link_rows, sizeof f->prev_link_rows[0], n, dir);
        DrawShiftRows(f->prev_wraps, sizeof f->prev_wraps[0], n, dir);
        f->dirty_full = true;
    }

    use_bits = have_prev && VtScrollOffset(vt) == 0 && scroll == 0;
    memset(changed, 1, sizeof changed);
    if (tracked) {
        const grid *g = VtGridConst(vt);

        for (uint16_t i = 0; i < rows; i++) {
            wraps[i] = GridViewRowWrapped(g, i);
            if (use_bits && !VtLineDirty(vt, i)) {
                changed[i] = false;
            } else if (have_prev && DrawRowEql(VtRowCells(vt, i), f->prev + (size_t)i * cols, cols)) {
                changed[i] = false;
            }
        }
    }
    if (tracked && have_prev) {
        bool dirty[DRAW_MAX_ROWS];

        memcpy(dirty, changed, sizeof dirty);
        DrawLinkUpdate(vt, &f->prev_links, scroll, dirty, f->prev_wraps, &links);
    } else {
        DrawLinkScan(vt, &links);
    }
    DrawLinkSetRowSigs(&links, cols, link_rows, rows < DRAW_MAX_ROWS ? rows : DRAW_MAX_ROWS);
    overlay_on = DEBUG_LIVE && VtDebugOverlayAny(vt->debug.overlay);
    paint_all = rows > DRAW_MAX_ROWS || overlay_on;
    if (!paint_all) {
        for (uint16_t r = 0; r < rows; r++) {
            int32_t shifted = (int32_t)r + scroll;
            bool cursor_row = DrawMustPaintCursorRow(r, f->prev_cursor, f->prev_cursor_on, cur, cur_on) ||
                              (style_changed && (r == cur.row || r == f->prev_cursor.row)) || (scroll != 0 && cur_on && r == cur.row) ||
                              (int32_t)r == erased_row;
            bool shifted_sel = scroll != 0 && shifted >= 0 && shifted < rows && DrawSelCoversRow(&f->prev_sel, (uint16_t)shifted, cols);
            bool sel_row = DrawSelCoversRow(sel, r, cols) || DrawSelCoversRow(&f->prev_sel, r, cols) || shifted_sel;
            bool img_row = (r >= exposed_lo && r < exposed_hi) || (img_changed && (img_rows[r] || f->prev_img_rows[r]));
            bool link_row = link_rows[r] != f->prev_link_rows[r];

            paint_buf[r] = cursor_row || sel_row || img_row || link_row || changed[r];
        }
    }
    for (uint16_t r = 0; r < rows;) {
        uint16_t start;

        if (!paint_all && !paint_buf[r]) {
            r++;
            continue;
        }
        start = r++;
        while (r < rows && (paint_all || paint_buf[r])) {
            r++;
        }
        if (nruns == 256) {
            nruns = 1;
            runs[0] = (draw_run){ 0, rows };
            break;
        }
        runs[nruns++] = (draw_run){ start, r };
    }
    for (uint16_t ri = 0; ri < nruns; ri++) {
        draw_run run = runs[ri];
        uint32_t y0 = (uint32_t)run.start * cell_h, y1 = (uint32_t)run.end * cell_h;
        clip c = { 0, (int32_t)y0, (int32_t)f->width, (int32_t)y1 };

        DrawFillRun(f, vt, run.start, run.end, cell_w, cell_h, sel);
        for (int32_t gr = (int32_t)run.start - 1; gr <= (int32_t)run.end; gr++) {
            if (gr < 0 || gr >= rows) {
                continue;
            }
            DrawBlitLine(f, vt, VtRowCells(vt, (uint16_t)gr), (uint16_t)gr, cell_w, cell_h, gl.fonts, gl.size_px, gl.baseline, c, sel,
                         &links);
        }
        if (f->prev_len == (size_t)cols * rows) {
            for (uint16_t rr = run.start; rr < run.end; rr++) {
                memcpy(f->prev + (size_t)rr * cols, VtRowCells(vt, rr), (size_t)cols * sizeof *f->prev);
            }
        }
        if (cur_on && cur.row >= run.start && cur.row < run.end) {
            DrawPaintCursor(f, cur.col, cur.row, cell_w, cell_h, cstyle);
        }
        if (img_sig != 0) {
            DrawBlitKitty(f, vt, cell_w, cell_h, y0, y1);
        }
    }
    if (overlay_on) {
        DrawDebugOverlay(f, vt, cell_w, cell_h, cur);
        f->dirty_full = true;
        f->dirty_y = 0;
        f->dirty_h = f->height;
    }
    f->prev_cursor = cur;
    f->prev_cursor_on = cur_on;
    f->prev_cursor_style = cstyle;
    f->prev_sel = *sel;
    memcpy(f->prev_img_rows, img_rows, sizeof img_rows);
    memcpy(f->prev_link_rows, link_rows, sizeof link_rows);
    f->prev_links = links;
    memcpy(f->prev_wraps, wraps, sizeof wraps);
    f->prev_img_sig = img_sig;
    f->prev_img_which = img_which;
    f->prev_img_base = img_base;
    if (f->dirty_h == f->height) {
        f->dirty_full = true;
    }
}

static void
DrawFrame(frame *f, vt_state *vt, glyphs g, selection sel)
{
    VtPrepareImages(vt);
    DrawFramePaint(f, vt, g, &sel);
    VtClearDirty(vt);
}

static present_origin
DrawPresentOrigin(present_target t, const frame *f)
{
    uint32_t ox = t.width > f->width ? (t.width - f->width) / 2 : 0;
    uint32_t oy = t.height > f->height ? (t.height - f->height) / 2 : 0;
    uint32_t w = t.width > ox ? t.width - ox : 0, h = t.height > oy ? t.height - oy : 0;

    return (present_origin){ ox, oy, w < f->width ? w : f->width, h < f->height ? h : f->height };
}

static void
DrawPresentFill(present_target t, const frame *f, uint32_t bg)
{
    present_origin o = DrawPresentOrigin(t, f);

    if (o.x == 0 && o.y == 0 && o.w == t.width && o.w == f->width && o.h == t.height && o.h == f->height && t.stride == f->width) {
        memcpy(t.pixels, f->pixels, (size_t)f->width * f->height * sizeof *f->pixels);
        return;
    }
    for (uint32_t y = 0; y < t.height; y++) {
        uint32_t *row = t.pixels + (size_t)y * t.stride;

        if (y < o.y || y >= o.y + o.h || o.w == 0) {
            for (uint32_t x = 0; x < t.width; x++) {
                row[x] = bg;
            }
            continue;
        }
        for (uint32_t x = 0; x < o.x; x++) {
            row[x] = bg;
        }
        memcpy(row + o.x, f->pixels + (size_t)(y - o.y) * f->width, (size_t)o.w * sizeof *row);
        for (uint32_t x = o.x + o.w; x < t.width; x++) {
            row[x] = bg;
        }
    }
}

static shown
DrawPresenterUpdate(presenter *p, present_target dst, const frame *f, uint32_t bg)
{
    bool same = !p->force && p->pixels == dst.pixels && p->dst_w == dst.width && p->dst_h == dst.height && p->stride == dst.stride &&
                p->src_w == f->width && p->src_h == f->height && p->bg == bg;
    present_origin o;
    uint32_t dy, dh, rows;

    if (!same) {
        DrawPresentFill(dst, f, bg);
        *p = (presenter){ dst.pixels, dst.width, dst.height, dst.stride, f->width, f->height, bg, false };
        return (shown){ SHOWN_ALL, 0, 0 };
    }
    if (!DrawFrameDamage(f, &dy, &dh)) {
        return (shown){ SHOWN_NONE, 0, 0 };
    }
    o = DrawPresentOrigin(dst, f);
    rows = o.h > dy ? o.h - dy : 0;
    rows = dh < rows ? dh : rows;
    for (uint32_t y = 0; y < rows; y++) {
        memcpy(dst.pixels + (size_t)(dy + y + o.y) * dst.stride + o.x, f->pixels + (size_t)(dy + y) * f->width, (size_t)o.w * sizeof *f->pixels);
    }
    return (shown){ SHOWN_ROWS, o.y + dy, rows };
}
