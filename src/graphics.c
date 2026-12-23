#include "graphics.h"
#include "simd.h"

#include <assert.h>
#include <string.h>
#include <wuffs.h>

#define GRAPHICS_KITTY_MAX_DIM    10000u
#define GRAPHICS_KITTY_MAX_BYTES  ((size_t)320 * 1024 * 1024)
#define GRAPHICS_KITTY_TEMP_MARK  "tty-graphics-protocol"
#define GRAPHICS_PATH_MAX         4096
#define GRAPHICS_PNG_HEAD         33

typedef enum {
    GRAPHICS_NONE,
    GRAPHICS_PNG,
    GRAPHICS_JPEG,
    GRAPHICS_GIF,
} graphics_format;

typedef enum {
    GRAPHICS_INFLATE_ERROR,
    GRAPHICS_INFLATE_DONE,
    GRAPHICS_INFLATE_SHORT_READ,
    GRAPHICS_INFLATE_FULL,
} graphics_inflate;

typedef int (*graphics_probe)(str data, bool whole, arena *scratch, uint32_t *w, uint32_t *h);

static const uint32_t graphics_kitty_diacritics[] = {
    0x0305,  0x030D,  0x030E,  0x0310,  0x0312,  0x033D,  0x033E,  0x033F,  0x0346,  0x034A,  0x034B,  0x034C,
    0x0350,  0x0351,  0x0352,  0x0357,  0x035B,  0x0363,  0x0364,  0x0365,  0x0366,  0x0367,  0x0368,  0x0369,
    0x036A,  0x036B,  0x036C,  0x036D,  0x036E,  0x036F,  0x0483,  0x0484,  0x0485,  0x0486,  0x0487,  0x0592,
    0x0593,  0x0594,  0x0595,  0x0597,  0x0598,  0x0599,  0x059C,  0x059D,  0x059E,  0x059F,  0x05A0,  0x05A1,
    0x05A8,  0x05A9,  0x05AB,  0x05AC,  0x05AF,  0x05C4,  0x0610,  0x0611,  0x0612,  0x0613,  0x0614,  0x0615,
    0x0616,  0x0617,  0x0657,  0x0658,  0x0659,  0x065A,  0x065B,  0x065D,  0x065E,  0x06D6,  0x06D7,  0x06D8,
    0x06D9,  0x06DA,  0x06DB,  0x06DC,  0x06DF,  0x06E0,  0x06E1,  0x06E2,  0x06E4,  0x06E7,  0x06E8,  0x06EB,
    0x06EC,  0x0730,  0x0732,  0x0733,  0x0735,  0x0736,  0x073A,  0x073D,  0x073F,  0x0740,  0x0741,  0x0743,
    0x0745,  0x0747,  0x0749,  0x074A,  0x07EB,  0x07EC,  0x07ED,  0x07EE,  0x07EF,  0x07F0,  0x07F1,  0x07F3,
    0x0816,  0x0817,  0x0818,  0x0819,  0x081B,  0x081C,  0x081D,  0x081E,  0x081F,  0x0820,  0x0821,  0x0822,
    0x0823,  0x0825,  0x0826,  0x0827,  0x0829,  0x082A,  0x082B,  0x082C,  0x082D,  0x0951,  0x0953,  0x0954,
    0x0F82,  0x0F83,  0x0F86,  0x0F87,  0x135D,  0x135E,  0x135F,  0x17DD,  0x193A,  0x1A17,  0x1A75,  0x1A76,
    0x1A77,  0x1A78,  0x1A79,  0x1A7A,  0x1A7B,  0x1A7C,  0x1B6B,  0x1B6D,  0x1B6E,  0x1B6F,  0x1B70,  0x1B71,
    0x1B72,  0x1B73,  0x1CD0,  0x1CD1,  0x1CD2,  0x1CDA,  0x1CDB,  0x1CE0,  0x1DC0,  0x1DC1,  0x1DC3,  0x1DC4,
    0x1DC5,  0x1DC6,  0x1DC7,  0x1DC8,  0x1DC9,  0x1DCB,  0x1DCC,  0x1DD1,  0x1DD2,  0x1DD3,  0x1DD4,  0x1DD5,
    0x1DD6,  0x1DD7,  0x1DD8,  0x1DD9,  0x1DDA,  0x1DDB,  0x1DDC,  0x1DDD,  0x1DDE,  0x1DDF,  0x1DE0,  0x1DE1,
    0x1DE2,  0x1DE3,  0x1DE4,  0x1DE5,  0x1DE6,  0x1DFE,  0x20D0,  0x20D1,  0x20D4,  0x20D5,  0x20D6,  0x20D7,
    0x20DB,  0x20DC,  0x20E1,  0x20E7,  0x20E9,  0x20F0,  0x2CEF,  0x2CF0,  0x2CF1,  0x2DE0,  0x2DE1,  0x2DE2,
    0x2DE3,  0x2DE4,  0x2DE5,  0x2DE6,  0x2DE7,  0x2DE8,  0x2DE9,  0x2DEA,  0x2DEB,  0x2DEC,  0x2DED,  0x2DEE,
    0x2DEF,  0x2DF0,  0x2DF1,  0x2DF2,  0x2DF3,  0x2DF4,  0x2DF5,  0x2DF6,  0x2DF7,  0x2DF8,  0x2DF9,  0x2DFA,
    0x2DFB,  0x2DFC,  0x2DFD,  0x2DFE,  0x2DFF,  0xA66F,  0xA67C,  0xA67D,  0xA6F0,  0xA6F1,  0xA8E0,  0xA8E1,
    0xA8E2,  0xA8E3,  0xA8E4,  0xA8E5,  0xA8E6,  0xA8E7,  0xA8E8,  0xA8E9,  0xA8EA,  0xA8EB,  0xA8EC,  0xA8ED,
    0xA8EE,  0xA8EF,  0xA8F0,  0xA8F1,  0xAAB0,  0xAAB2,  0xAAB3,  0xAAB7,  0xAAB8,  0xAABE,  0xAABF,  0xAAC1,
    0xFE20,  0xFE21,  0xFE22,  0xFE23,  0xFE24,  0xFE25,  0xFE26,  0x10A0F, 0x10A38, 0x1D185, 0x1D186, 0x1D187,
    0x1D188, 0x1D189, 0x1D1AA, 0x1D1AB, 0x1D1AC, 0x1D1AD, 0x1D242, 0x1D243, 0x1D244,
};

static graphics_format
GraphicsImageFormat(const uint8_t *d, size_t n)
{
    if (n >= 8 && !memcmp(d, "\x89PNG\r\n\x1a\n", 8)) {
        return GRAPHICS_PNG;
    }
    if (n >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF) {
        return GRAPHICS_JPEG;
    }
    if (n >= 6 && (!memcmp(d, "GIF87a", 6) || !memcmp(d, "GIF89a", 6))) {
        return GRAPHICS_GIF;
    }
    return GRAPHICS_NONE;
}

static bool
GraphicsImageIsEncoded(str data)
{
    return GraphicsImageFormat((const uint8_t *)data.ptr, data.len) != GRAPHICS_NONE;
}

static wuffs_base__image_decoder *
GraphicsImageDecoder(const uint8_t *d, size_t n, arena *scratch, bool *gif)
{
    graphics_format format = GraphicsImageFormat(d, n);
    size_t size = format == GRAPHICS_PNG    ? sizeof__wuffs_png__decoder()
                  : format == GRAPHICS_JPEG ? sizeof__wuffs_jpeg__decoder()
                  : format == GRAPHICS_GIF  ? sizeof__wuffs_gif__decoder()
                                            : 0;
    wuffs_base__image_decoder *dec;
    wuffs_base__status st;
    void *mem;

    *gif = format == GRAPHICS_GIF;
    if (!size) {
        return NULL;
    }
    mem = ArenaTryPush(scratch, size);
    if (!mem) {
        return NULL;
    }
    switch (format) {
    case GRAPHICS_PNG:
        st = wuffs_png__decoder__initialize(mem, size, WUFFS_VERSION, WUFFS_INITIALIZE__ALREADY_ZEROED);
        dec = wuffs_png__decoder__upcast_as__wuffs_base__image_decoder(mem);
        break;
    case GRAPHICS_JPEG:
        st = wuffs_jpeg__decoder__initialize(mem, size, WUFFS_VERSION, WUFFS_INITIALIZE__ALREADY_ZEROED);
        dec = wuffs_jpeg__decoder__upcast_as__wuffs_base__image_decoder(mem);
        break;
    default:
        st = wuffs_gif__decoder__initialize(mem, size, WUFFS_VERSION, WUFFS_INITIALIZE__ALREADY_ZEROED);
        dec = wuffs_gif__decoder__upcast_as__wuffs_base__image_decoder(mem);
        break;
    }
    if (st.repr) {
        return NULL;
    }
    if (*gif) {
        wuffs_base__image_decoder__set_quirk(dec, WUFFS_GIF__QUIRK_HONOR_BACKGROUND_COLOR, 1);
    }
    wuffs_base__image_decoder__set_quirk(dec, WUFFS_BASE__QUIRK_IGNORE_CHECKSUM, 1);
    return dec;
}

static void
GraphicsImageFill(uint8_t *pixels, size_t count, wuffs_base__color_u32_argb_premul argb)
{
    uint32_t a = argb >> 24;
    uint8_t px[4];

    if (!a) {
        return;
    }
    px[0] = (uint8_t)(((argb >> 16) & 0xFF) * 255 / a);
    px[1] = (uint8_t)(((argb >> 8) & 0xFF) * 255 / a);
    px[2] = (uint8_t)((argb & 0xFF) * 255 / a);
    px[3] = (uint8_t)a;
    for (size_t i = 0; i < count; i++) {
        memcpy(pixels + i * 4, px, 4);
    }
}

static bool
GraphicsImageIsCgbi(const uint8_t *d, size_t n)
{
    return n >= 16 && !memcmp(d, "\x89PNG\r\n\x1a\n", 8) && !memcmp(d + 12, "CgBI", 4);
}

static uint8_t *
GraphicsImageCgbiToPng(const uint8_t *d, size_t n, arena *scratch, size_t *out_n, bool *alpha)
{
    uint8_t *out = ArenaTryPush(scratch, n + 64);
    size_t o = 8, pos = 8, idat_len_at = 0;
    bool in_idat = false, done_idat = false;

    if (!out) {
        return NULL;
    }
    memcpy(out, d, 8);
    *alpha = false;
    while (pos + 12 <= n) {
        uint32_t len = NumBe32(d + pos);
        const uint8_t *type = d + pos + 4;
        const uint8_t *body;

        if (len > n - pos - 12) {
            break;
        }
        body = d + pos + 8;
        pos += 12 + (size_t)len;
        if (!memcmp(type, "IEND", 4)) {
            break;
        }
        if (!memcmp(type, "CgBI", 4)) {
            continue;
        }
        if (!memcmp(type, "IDAT", 4)) {
            if (done_idat) {
                continue;
            }
            if (!in_idat) {
                in_idat = true;
                idat_len_at = o;
                memcpy(out + o + 4, "IDAT", 4);
                out[o + 8] = 0x78;
                out[o + 9] = 0x01;
                o += 10;
            }
            memcpy(out + o, body, len);
            o += len;
            continue;
        }
        if (in_idat) {
            done_idat = true;
            continue;
        }
        if (!memcmp(type, "IHDR", 4) && len >= 10) {
            *alpha = body[9] == 6;
        }
        memcpy(out + o, d + pos - 12 - len, 12 + (size_t)len);
        o += 12 + (size_t)len;
    }
    if (!in_idat) {
        return NULL;
    }
    memset(out + o, 0, 8);
    o += 8;
    NumPutBe32(out + idat_len_at, (uint32_t)(o - idat_len_at - 12));
    memcpy(out + o, "\0\0\0\0IEND\xae\x42\x60\x82", 12);
    o += 12;
    *out_n = o;
    return out;
}

static void
GraphicsImageCgbiFix(uint8_t *p, size_t count, bool alpha)
{
    for (size_t i = 0; i < count; i++, p += 4) {
        uint8_t t = p[0];
        unsigned a = p[3];

        p[0] = p[2];
        p[2] = t;
        if (!alpha || a == 255 || a == 0) {
            continue;
        }
        for (int c = 0; c < 3; c++) {
            unsigned v = (p[c] * 255u + a / 2) / a;

            p[c] = (uint8_t)MIN(v, 255);
        }
    }
}

static int
GraphicsImageInfo(str data, bool whole, arena *scratch, uint32_t *w, uint32_t *h)
{
    const uint8_t *d = (const uint8_t *)data.ptr;
    size_t n = data.len;
    wuffs_base__image_decoder *dec;
    wuffs_base__io_buffer src;
    wuffs_base__image_config ic;
    wuffs_base__status st;
    uint32_t iw, ih;
    bool gif;

    if (GraphicsImageIsCgbi(d, n)) {
        if (n < 48) {
            return whole ? 0 : -1;
        }
        if (memcmp(d + 28, "IHDR", 4)) {
            return 0;
        }
        iw = NumBe32(d + 32);
        ih = NumBe32(d + 36);
        if (!iw || !ih || iw > IMAGE_MAX_DIMENSION || ih > IMAGE_MAX_DIMENSION) {
            return 0;
        }
        *w = iw;
        *h = ih;
        return 1;
    }
    dec = GraphicsImageDecoder(d, n, scratch, &gif);
    if (!dec) {
        return !whole && n < 8 ? -1 : 0;
    }
    src = wuffs_base__ptr_u8__reader((uint8_t *)d, n, whole);
    st = wuffs_base__image_decoder__decode_image_config(dec, &ic, &src);
    if (st.repr == wuffs_base__suspension__short_read) {
        return whole ? 0 : -1;
    }
    if (st.repr) {
        return 0;
    }
    iw = wuffs_base__pixel_config__width(&ic.pixcfg);
    ih = wuffs_base__pixel_config__height(&ic.pixcfg);
    if (!iw || !ih || iw > IMAGE_MAX_DIMENSION || ih > IMAGE_MAX_DIMENSION) {
        return 0;
    }
    *w = iw;
    *h = ih;
    return 1;
}

static bool
GraphicsImageDecodeWuffs(const uint8_t *data, size_t n, arena *scratch, bitmap *out)
{
    wuffs_base__image_decoder *dec;
    wuffs_base__io_buffer src;
    wuffs_base__image_config ic;
    wuffs_base__pixel_buffer pb;
    uint8_t *work;
    uint32_t iw, ih;
    uint64_t wl;
    size_t size;
    bool gif;

    dec = GraphicsImageDecoder(data, n, scratch, &gif);
    if (!dec) {
        return false;
    }
    src = wuffs_base__ptr_u8__reader((uint8_t *)data, n, true);
    if (wuffs_base__image_decoder__decode_image_config(dec, &ic, &src).repr) {
        return false;
    }
    iw = wuffs_base__pixel_config__width(&ic.pixcfg);
    ih = wuffs_base__pixel_config__height(&ic.pixcfg);
    if (!iw || !ih || iw > IMAGE_MAX_DIMENSION || ih > IMAGE_MAX_DIMENSION) {
        return false;
    }
    wuffs_base__pixel_config__set(&ic.pixcfg, WUFFS_BASE__PIXEL_FORMAT__RGBA_NONPREMUL,
                                  WUFFS_BASE__PIXEL_SUBSAMPLING__NONE, iw, ih);
    size = (size_t)iw * ih * 4;
    wl = wuffs_base__image_decoder__workbuf_len(dec).max_incl;
    out->width = iw;
    out->height = ih;
    out->rgba = ArenaTryPush(&out->memory, size);
    work = ArenaTryPush(scratch, wl);
    if (!out->rgba || !work) {
        return false;
    }
    if (gif) {
        wuffs_base__frame_config fc;

        if (wuffs_base__image_decoder__decode_frame_config(dec, &fc, &src).repr) {
            return false;
        }
        GraphicsImageFill(out->rgba, (size_t)iw * ih, wuffs_base__frame_config__background_color(&fc));
    }
    return !wuffs_base__pixel_buffer__set_from_slice(&pb, &ic.pixcfg,
                                                     wuffs_base__make_slice_u8(out->rgba, size)).repr &&
           !wuffs_base__image_decoder__decode_frame(dec, &pb, &src, WUFFS_BASE__PIXEL_BLEND__SRC,
                                                    wuffs_base__make_slice_u8(work, wl), NULL).repr;
}

static bool
GraphicsImageDecode(str data, arena *scratch, bitmap *out)
{
    const uint8_t *d = (const uint8_t *)data.ptr;
    size_t n = data.len;
    uint8_t *fixed;

    if (!n) {
        return false;
    }
    if (GraphicsImageIsCgbi(d, n)) {
        bool alpha;
        size_t pn;
        uint8_t *png = GraphicsImageCgbiToPng(d, n, scratch, &pn, &alpha);

        if (!png || !GraphicsImageDecodeWuffs(png, pn, scratch, out)) {
            return false;
        }
        GraphicsImageCgbiFix(out->rgba, (size_t)out->width * out->height, alpha);
        return true;
    }
    if (GraphicsImageDecodeWuffs(d, n, scratch, out)) {
        return true;
    }
    /* A JPEG may lack its end. */
    if (n < 4 || d[0] != 0xFF || d[1] != 0xD8 || (d[n - 2] == 0xFF && d[n - 1] == 0xD9) ||
        !(fixed = ArenaTryPush(scratch, n + 2))) {
        return false;
    }
    memcpy(fixed, d, n);
    fixed[n] = 0xFF;
    fixed[n + 1] = 0xD9;
    ArenaRelease(&out->memory);
    return GraphicsImageDecodeWuffs(fixed, n + 2, scratch, out);
}

static bool
GraphicsZlibHeader(const uint8_t *p)
{
    return ((uint32_t)p[0] << 8 | p[1]) % 31 == 0 && !(p[1] & 0x20);
}

static graphics_inflate
GraphicsInflate(str src, bool closed, arena *scratch, uint8_t *dst, size_t cap, size_t *produced, size_t *consumed)
{
    size_t size = sizeof__wuffs_zlib__decoder();
    wuffs_zlib__decoder *dec = ArenaTryPush(scratch, size);
    wuffs_base__io_buffer in = wuffs_base__ptr_u8__reader((uint8_t *)src.ptr, src.len, closed);
    wuffs_base__io_buffer out = wuffs_base__ptr_u8__writer(dst, cap);
    uint8_t work[WUFFS_ZLIB__DECODER_WORKBUF_LEN_MAX_INCL_WORST_CASE + 1];
    wuffs_base__status st;

    *produced = *consumed = 0;
    if (!dec) {
        return GRAPHICS_INFLATE_ERROR;
    }
    st = wuffs_zlib__decoder__initialize(dec, size, WUFFS_VERSION, WUFFS_INITIALIZE__ALREADY_ZEROED);
    assert(!st.repr);
    st = wuffs_zlib__decoder__transform_io(dec, &out, &in, wuffs_base__make_slice_u8(work, sizeof work));
    *produced = out.meta.wi;
    *consumed = in.meta.ri;
    return !st.repr                                         ? GRAPHICS_INFLATE_DONE
           : st.repr == wuffs_base__suspension__short_read  ? GRAPHICS_INFLATE_SHORT_READ
           : st.repr == wuffs_base__suspension__short_write ? GRAPHICS_INFLATE_FULL
                                                            : GRAPHICS_INFLATE_ERROR;
}

static bool
GraphicsPngSize(str data, bool b64, uint32_t *w, uint32_t *h)
{
    uint8_t head[GRAPHICS_PNG_HEAD];
    const uint8_t *bytes = (const uint8_t *)data.ptr;
    uint32_t pw, ph;

    if (b64) {
        if (data.len < 44 || SimdBase64Decode(data.ptr, 44, head) == SIZE_MAX) {
            return false;
        }
        bytes = head;
    }
    if (data.len < 24 || memcmp(bytes, "\x89PNG\r\n\x1a\n", 8) || memcmp(bytes + 12, "IHDR", 4)) {
        return false;
    }
    pw = NumBe32(bytes + 16);
    ph = NumBe32(bytes + 20);
    if (!pw || !ph || pw > IMAGE_MAX_DIMENSION || ph > IMAGE_MAX_DIMENSION) {
        return false;
    }
    *w = pw;
    *h = ph;
    return true;
}

static int
GraphicsInflatedPngProbe(str data, bool whole, arena *scratch, uint32_t *w, uint32_t *h)
{
    uint8_t head[GRAPHICS_PNG_HEAD];
    size_t produced, consumed;
    graphics_inflate r;

    if (data.len < 2) {
        return whole ? 0 : -1;
    }
    if (!GraphicsZlibHeader((const uint8_t *)data.ptr)) {
        return 0;
    }
    r = GraphicsInflate(data, whole, scratch, head, sizeof head, &produced, &consumed);
    if (produced < sizeof head || (r != GRAPHICS_INFLATE_FULL && r != GRAPHICS_INFLATE_DONE)) {
        return whole ? 0 : -1;
    }
    return GraphicsPngSize((str){ (const char *)head, sizeof head }, false, w, h);
}

/* Find the size of an image with probe, looking at as little of it as will do. */
static bool
GraphicsProbeSize(str data, bool b64, graphics_probe probe, arena *scratch, uint32_t *w, uint32_t *h)
{
    size_t limit = 4096;

    if (!b64) {
        return probe(data, true, scratch, w, h) == 1;
    }
    for (;;) {
        bool whole = data.len <= limit;
        uint8_t *bytes;
        size_t n;
        int r;

        for (size_t i = 0; !whole && i < limit; i++) {
            whole = data.ptr[i] == ' ' || data.ptr[i] == '\n' || data.ptr[i] == '\r' || data.ptr[i] == '\t';
        }
        n = whole ? data.len : limit;
        bytes = ArenaTryPush(scratch, n / 4 * 3 + 3);
        if (!bytes || (n = SimdBase64DecodeText((str){ data.ptr, n }, bytes)) == SIZE_MAX) {
            return false;
        }
        r = probe((str){ (const char *)bytes, n }, whole, scratch, w, h);
        if (r != -1 || whole) {
            return r == 1;
        }
        limit = limit > SIZE_MAX / 16 ? SIZE_MAX : limit * 16;
    }
}

static size_t
GraphicsSixelHeader(str dcs, bool *transparent)
{
    uint32_t p2 = 0, val = 0;
    uint8_t nparam = 0;
    bool have = false;

    for (size_t i = 2; i < dcs.len; i++) {
        uint8_t c = (uint8_t)dcs.ptr[i];

        if (c >= '0' && c <= '9') {
            have = true;
            val = val * 10 + (uint32_t)(c - '0');
        } else if (c == ';' || c == 'q') {
            if (nparam == 1) {
                p2 = have ? val : 0;
            }
            nparam += nparam < 255;
            val = 0;
            have = false;
            if (c == 'q') {
                *transparent = p2 == 1;
                return i + 1;
            }
        } else {
            return 0;
        }
    }
    return 0;
}

static void
GraphicsSixelDefaultPalette(color palette[256])
{
    static const color seed[16] = {
        { 0, 0, 0, 255 },     { 170, 0, 0, 255 },    { 0, 170, 0, 255 },    { 170, 170, 0, 255 },
        { 0, 0, 170, 255 },   { 170, 0, 170, 255 },  { 0, 170, 170, 255 },  { 170, 170, 170, 255 },
        { 85, 85, 85, 255 },  { 255, 85, 85, 255 },  { 85, 255, 85, 255 },  { 255, 255, 85, 255 },
        { 85, 85, 255, 255 }, { 255, 85, 255, 255 }, { 85, 255, 255, 255 }, { 255, 255, 255, 255 },
    };

    for (int i = 0; i < 256; i++) {
        palette[i] = (color){ 0, 0, 0, 255 };
    }
    memcpy(palette, seed, sizeof seed);
}

static uint8_t
GraphicsSixelScale100(uint32_t v)
{
    return (uint8_t)(MIN(v, 100) * 255 / 100);
}

static float
GraphicsSixelHue(float p, float q, float t)
{
    if (t < 0) {
        t += 1;
    }
    if (t > 1) {
        t -= 1;
    }
    if (t < 1.0f / 6.0f) {
        return p + (q - p) * 6 * t;
    }
    if (t < 0.5f) {
        return q;
    }
    if (t < 2.0f / 3.0f) {
        return p + (q - p) * (2.0f / 3.0f - t) * 6;
    }
    return p;
}

static uint8_t
GraphicsSixelUnit(float v)
{
    return (uint8_t)(CLAMP(v, 0, 1) * 255);
}

static color
GraphicsSixelHls(uint32_t h, uint32_t l, uint32_t s)
{
    float hf = (float)MIN(h, 360) / 360.0f;
    float lf = (float)MIN(l, 100) / 100.0f;
    float sf = (float)MIN(s, 100) / 100.0f;
    float r = lf, g = lf, b = lf;

    if (sf > 0) {
        float q = lf < 0.5f ? lf * (1 + sf) : lf + sf - lf * sf;
        float p = 2 * lf - q;

        r = GraphicsSixelHue(p, q, hf + 1.0f / 3.0f);
        g = GraphicsSixelHue(p, q, hf);
        b = GraphicsSixelHue(p, q, hf - 1.0f / 3.0f);
    }
    return (color){ GraphicsSixelUnit(r), GraphicsSixelUnit(g), GraphicsSixelUnit(b), 255 };
}

static inline uint32_t
GraphicsSixelNum(str body, size_t *i)
{
    uint32_t v = 0;

    while (*i < body.len) {
        uint8_t c = (uint8_t)body.ptr[*i];

        if (c < '0' || c > '9') {
            break;
        }
        v = v * 10 + (uint32_t)(c - '0');
        ++*i;
    }
    return v;
}

static inline void
GraphicsSixelSemi(str body, size_t *i)
{
    if (*i < body.len && body.ptr[*i] == ';') {
        ++*i;
    }
}

/* The bytes of c, as they are in an image. */
static inline uint32_t
GraphicsSixelPixel(color c)
{
    uint32_t px;

    memcpy(&px, &c, sizeof px);
    return px;
}

static inline uint32_t
GraphicsSixelFill(sixel_params params, const color *pal)
{
    return params.transparent ? 0 : GraphicsSixelPixel(pal[0]);
}

/* Change the size of the image at the base of a, in place. */
static bool
GraphicsSixelResize(arena *a, uint32_t ow, uint32_t oh, uint32_t nw, uint32_t nh, uint32_t fill)
{
    uint32_t cw = MIN(ow, nw);
    uint32_t ch = MIN(oh, nh);
    uint32_t *pix;

    assert(nw && nh);
    if (!ArenaTryGrow(a, (size_t)nw * nh * sizeof *pix)) {
        return false;
    }
    pix = (uint32_t *)a->base;
    for (uint32_t k = 1; nw != ow && k < ch; k++) {
        uint32_t r = nw > ow ? ch - k : k;

        memmove(pix + (size_t)r * nw, pix + (size_t)r * ow, (size_t)cw * sizeof *pix);
    }
    for (uint32_t r = 0; nw > ow && r < ch; r++) {
        for (uint32_t c = ow; c < nw; c++) {
            pix[(size_t)r * nw + c] = fill;
        }
    }
    for (size_t i = (size_t)ch * nw; i < (size_t)nh * nw; i++) {
        pix[i] = fill;
    }
    return true;
}

static inline __attribute__((always_inline)) bool
GraphicsSixelWalk(const bool paint, str body, sixel_params params, bitmap *out)
{
    color pal[256];
    uint32_t x = 0, y = 0, max_x = 0, max_y = 0, repeat = 1, w = 1, h = 6, out_w, out_h;
    uint16_t color_i = 0;
    bool have_repeat = false;
    uint32_t *pix = NULL;
    size_t i = 0;

    if (params.palette) {
        memcpy(pal, params.palette, sizeof pal);
    } else {
        GraphicsSixelDefaultPalette(pal);
    }
    if (paint) {
        if (!GraphicsSixelResize(&out->memory, 0, 0, w, h, GraphicsSixelFill(params, pal))) {
            return false;
        }
        pix = (uint32_t *)out->memory.base;
    }
    while (i < body.len) {
        uint8_t c = (uint8_t)body.ptr[i++];

        if (c >= 0x3F && c <= 0x7E) {
            uint8_t bits = c - 0x3F;
            uint32_t n = have_repeat ? repeat : 1;

            have_repeat = false;
            repeat = 1;
            if (bits || !params.transparent) {
                uint32_t packed, rows, end;

                if (y + 6 > h && h < params.max_h) {
                    uint32_t nh = MAX(h * 2, y + 6);

                    nh = MIN(nh, params.max_h);
                    if (paint && !GraphicsSixelResize(&out->memory, w, h, w, nh, GraphicsSixelFill(params, pal))) {
                        return false;
                    }
                    h = nh;
                }
                if (!paint) {
                    uint32_t target = x + n < x ? UINT32_MAX : x + n;

                    target = MIN(target, params.max_w);
                    while (w < target) {
                        w = MIN(w * 2, params.max_w);
                    }
                    x = MAX(x, target);
                    max_x = MAX(max_x, x);
                    max_y = MAX(max_y, y + 6);
                    continue;
                }
                packed = GraphicsSixelPixel(pal[MIN(color_i, 255)]);
                rows = h > y ? MIN(h - y, 6) : 0;
                end = x + n < x ? UINT32_MAX : x + n;
                end = MIN(end, params.max_w);
                if (end > w && end > x) {
                    uint32_t nw = w;

                    /* As if by one column after the other: how wide it gets can show. */
                    while (nw < end) {
                        nw = MAX(nw * 2, MAX(x, nw) + 1);
                        nw = MIN(nw, params.max_w);
                    }
                    if (!GraphicsSixelResize(&out->memory, w, h, nw, h, GraphicsSixelFill(params, pal))) {
                        return false;
                    }
                    w = nw;
                }
                for (uint32_t left = bits & ((1u << rows) - 1); left; left &= left - 1) {
                    uint32_t *line = pix + (size_t)(y + (uint32_t)__builtin_ctz(left)) * w;

                    for (uint32_t k = x; k < end; k++) {
                        line[k] = packed;
                    }
                }
                x = MAX(x, end);
            } else {
                x = x + n < x ? UINT32_MAX : x + n;
            }
            max_x = MAX(max_x, x);
            max_y = MAX(max_y, y + 6);
            continue;
        }
        switch (c) {
        case 0x1b:
        case 0x07:
            i = body.len;
            break;
        case '!':
            repeat = GraphicsSixelNum(body, &i);
            repeat = repeat ? repeat : 1;
            have_repeat = true;
            break;
        case '"': {
            uint32_t ph, pv;

            GraphicsSixelNum(body, &i);
            GraphicsSixelSemi(body, &i);
            GraphicsSixelNum(body, &i);
            GraphicsSixelSemi(body, &i);
            ph = GraphicsSixelNum(body, &i);
            GraphicsSixelSemi(body, &i);
            pv = GraphicsSixelNum(body, &i);
            if (ph || pv) {
                uint32_t nw = ph ? MIN(ph, params.max_w) : w;
                uint32_t nh = pv ? MIN(pv, params.max_h) : h;

                if (paint && !GraphicsSixelResize(&out->memory, w, h, nw, nh, GraphicsSixelFill(params, pal))) {
                    return false;
                }
                w = nw;
                h = nh;
            }
            break;
        }
        case '#': {
            uint32_t pc = GraphicsSixelNum(body, &i);
            uint32_t top = params.registers ? params.registers - 1u : 0;

            color_i = (uint16_t)MIN(pc, top);
            GraphicsSixelSemi(body, &i);
            if (i < body.len && body.ptr[i] >= '0' && body.ptr[i] <= '9') {
                uint32_t pu, px, py, pz;

                pu = GraphicsSixelNum(body, &i);
                GraphicsSixelSemi(body, &i);
                px = GraphicsSixelNum(body, &i);
                GraphicsSixelSemi(body, &i);
                py = GraphicsSixelNum(body, &i);
                GraphicsSixelSemi(body, &i);
                pz = GraphicsSixelNum(body, &i);
                if (paint && color_i < 256) {
                    pal[color_i] = pu == 1 ? GraphicsSixelHls(px, py, pz)
                                           : (color){ GraphicsSixelScale100(px), GraphicsSixelScale100(py),
                                                      GraphicsSixelScale100(pz), 255 };
                }
            }
            break;
        }
        case '$':
            x = 0;
            break;
        case '-':
            x = 0;
            y += 6;
            if (y + 6 > h) {
                uint32_t nh = MIN(y + 6, params.max_h);

                if (paint && !GraphicsSixelResize(&out->memory, w, h, w, nh, GraphicsSixelFill(params, pal))) {
                    return false;
                }
                h = nh;
            }
            break;
        default:
            break;
        }
    }

    out_w = max_x == 0 || max_x > w ? w : max_x;
    out_h = max_y == 0 || max_y > h ? h : max_y;
    out_w = out_w ? out_w : 1;
    out_h = out_h ? out_h : 1;
    out->width = out_w;
    out->height = out_h;
    if (!paint) {
        return true;
    }
    if (params.palette) {
        memcpy(params.palette, pal, sizeof pal);
    }
    out->rgba = out->memory.base;
    return GraphicsSixelResize(&out->memory, w, h, out_w, out_h, 0);
}

/* The image is left in out->memory, for the caller to release. */
static bool
GraphicsSixelDecode(str body, sixel_params params, bitmap *out)
{
    return GraphicsSixelWalk(true, body, params, out);
}

static bitmap
GraphicsSixelMeasure(str body, sixel_params params)
{
    bitmap b = { 0 };

    GraphicsSixelWalk(false, body, params, &b);
    return b;
}

static bool
GraphicsKittyDiacriticValue(uint32_t cp, uint32_t *value)
{
    size_t lo = 0, hi = sizeof graphics_kitty_diacritics / sizeof *graphics_kitty_diacritics;

    while (lo < hi) {
        size_t mid = (lo + hi) / 2;

        if (graphics_kitty_diacritics[mid] == cp) {
            *value = (uint32_t)mid;
            return true;
        }
        if (graphics_kitty_diacritics[mid] < cp) {
            lo = mid + 1;
        } else {
            hi = mid;
        }
    }
    return false;
}

static kitty_command
GraphicsKittyCommandDefault(void)
{
    return (kitty_command){
        .action = 't',
        .format = 32,
        .transmission = 'd',
        .delete_what = 'a',
        .cursor_move = true,
        .payload = { "", 0 },
    };
}

static bool
GraphicsKittyNumber(const char *s, size_t n, uint32_t *out)
{
    uint32_t acc = 0;

    if (!n || s[0] == '_' || s[n - 1] == '_') {
        return false;
    }
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '_') {
            continue;
        }
        if (s[i] < '0' || s[i] > '9' || __builtin_mul_overflow(acc, 10u, &acc) ||
            __builtin_add_overflow(acc, (uint32_t)(s[i] - '0'), &acc)) {
            return false;
        }
    }
    *out = acc;
    return true;
}

static bool
GraphicsKittyParse(str bytes, kitty_command *out)
{
    const char *s = bytes.ptr;
    size_t n = bytes.len, keys_len;
    const char *semi;
    kitty_command cmd = GraphicsKittyCommandDefault();

    if (StrStartsWith(bytes, STR("\x1b_G"))) {
        s += 3;
        n -= 3;
        if (n >= 2 && s[n - 2] == 0x1b && s[n - 1] == '\\') {
            n -= 2;
        }
    } else if (n >= 1 && s[0] == 'G') {
        s++;
        n--;
    }
    semi = n ? memchr(s, ';', n) : NULL;
    keys_len = semi ? (size_t)(semi - s) : n;
    cmd.payload = semi ? (str){ semi + 1, n - keys_len - 1 } : (str){ s + n, 0 };
    for (size_t at = 0; at <= keys_len;) {
        const char *pair = s + at;
        const char *comma = memchr(pair, ',', keys_len - at);
        size_t len = comma ? (size_t)(comma - pair) : keys_len - at;
        uint32_t num = 0;
        uint8_t c;

        at += len + 1;
        if (len < 3 || pair[1] != '=') {
            continue;
        }
        GraphicsKittyNumber(pair + 2, len - 2, &num);
        c = len == 3 ? (uint8_t)pair[2] : 0;
        switch (pair[0]) {
        case 'a': cmd.action = c ? c : cmd.action; break;
        case 't': cmd.transmission = c ? c : cmd.transmission; break;
        case 'o': cmd.compression = c ? c : cmd.compression; break;
        case 'd': cmd.delete_what = c ? c : cmd.delete_what; break;
        case 'm': cmd.more = c == '1'; break;
        case 'C': cmd.cursor_move = c != '1'; break;
        case 'U': cmd.is_virtual = c == '1'; break;
        case 'q': cmd.quiet = num; break;
        case 'f': GraphicsKittyNumber(pair + 2, len - 2, &cmd.format); break;
        case 'S': cmd.data_size = num; break;
        case 's': cmd.width = num; break;
        case 'v': cmd.height = num; break;
        case 'i': cmd.place.image_id = num; break;
        case 'p': cmd.place.place_id = num; break;
        case 'c': cmd.place.size.cols = num; break;
        case 'r': cmd.place.size.rows = num; break;
        case 'x': cmd.place.src.x = num; break;
        case 'y': cmd.place.src.y = num; break;
        case 'w': cmd.place.src.w = num; break;
        case 'h': cmd.place.src.h = num; break;
        default: break;
        }
    }
    *out = cmd;
    return true;
}

static bool
GraphicsKittyCompressionSize(const kitty_command *cmd, size_t *out)
{
    size_t size;

    if (cmd->compression != 'z') {
        return false;
    }
    if (cmd->format == 24 || cmd->format == 32) {
        if (!cmd->width || !cmd->height || cmd->width > GRAPHICS_KITTY_MAX_DIM || cmd->height > GRAPHICS_KITTY_MAX_DIM) {
            return false;
        }
        size = (size_t)cmd->width * cmd->height * (cmd->format / 8);
    } else {
        size = cmd->data_size;
    }
    if (!size || size > GRAPHICS_KITTY_MAX_BYTES) {
        return false;
    }
    *out = size;
    return true;
}

/* Replace raw, which is in memory, by what it was compressed from, if it was. */
static bool
GraphicsKittyInflate(arena *memory, str *raw, const kitty_command *cmd)
{
    size_t size, produced, consumed;
    arena next = { 0 };
    uint8_t *dst;

    if (!cmd->compression) {
        return true;
    }
    if (!GraphicsKittyCompressionSize(cmd, &size) || raw->len < 6 || raw->len > GRAPHICS_KITTY_MAX_BYTES ||
        !GraphicsZlibHeader((const uint8_t *)raw->ptr)) {
        return false;
    }
    dst = ArenaTryPush(&next, size);
    if (!dst || GraphicsInflate(*raw, true, memory, dst, size, &produced, &consumed) != GRAPHICS_INFLATE_DONE ||
        produced != size || consumed != raw->len) {
        ArenaRelease(&next);
        return false;
    }
    ArenaRelease(memory);
    *memory = next;
    *raw = (str){ (const char *)dst, size };
    return true;
}

/* Decode raw, which is in memory. That is left with what is not needed for out. */
static bool
GraphicsKittyDecodeLoaded(arena *memory, str raw, const kitty_command *cmd, bitmap *out)
{
    uint32_t w = cmd->width, h = cmd->height;
    const uint8_t *rgb;

    if (!GraphicsKittyInflate(memory, &raw, cmd) || !raw.len || raw.len > GRAPHICS_KITTY_MAX_BYTES) {
        return false;
    }
    if (GraphicsImageIsEncoded(raw) || cmd->format == 100) {
        return GraphicsImageDecode(raw, memory, out);
    }
    if ((cmd->format != 24 && cmd->format != 32) || !w || !h || w > GRAPHICS_KITTY_MAX_DIM ||
        h > GRAPHICS_KITTY_MAX_DIM || raw.len < (size_t)w * h * (cmd->format / 8)) {
        return false;
    }
    if (cmd->format == 32) {
        *out = (bitmap){ w, h, (uint8_t *)raw.ptr, *memory };
        *memory = (arena){ 0 };
        return true;
    }
    *out = (bitmap){ .width = w, .height = h };
    out->rgba = ArenaTryPush(&out->memory, (size_t)w * h * 4);
    if (!out->rgba) {
        return false;
    }
    rgb = (const uint8_t *)raw.ptr;
    for (size_t i = 0; i < (size_t)w * h; i++) {
        out->rgba[i * 4 + 0] = rgb[i * 3 + 0];
        out->rgba[i * 4 + 1] = rgb[i * 3 + 1];
        out->rgba[i * 4 + 2] = rgb[i * 3 + 2];
        out->rgba[i * 4 + 3] = 255;
    }
    return true;
}

static bool
GraphicsKittyPath(str payload, char path[GRAPHICS_PATH_MAX])
{
    uint8_t raw[2 * GRAPHICS_PATH_MAX];
    size_t n;
    str p;

    if (payload.len > sizeof raw || (n = SimdBase64DecodeText(payload, raw)) == SIZE_MAX) {
        return false;
    }
    p = StrTrim((str){ (const char *)raw, n });
    return p.len && StrToCstr(p, path, GRAPHICS_PATH_MAX);
}

static uint8_t *
GraphicsKittyReadFile(const kitty_command *cmd, arena *memory, size_t *len)
{
    char path[GRAPHICS_PATH_MAX];

    if (!GraphicsKittyPath(cmd->payload, path)) {
        return NULL;
    }
    return cmd->transmission == 't'
               ? PlatformFileTakeTemp(memory, path, GRAPHICS_KITTY_TEMP_MARK, GRAPHICS_KITTY_MAX_BYTES, len)
               : PlatformFileRead(memory, path, GRAPHICS_KITTY_MAX_BYTES, len);
}

static bool
GraphicsKittyPathExists(str payload)
{
    char path[GRAPHICS_PATH_MAX];

    return GraphicsKittyPath(payload, path) && PlatformFileExists(path);
}

/* Take the bytes out of p, decoded from base64. */
/* The payload of p, decoded in place if it is base64. Empty if it is not valid. */
static str
GraphicsKittyPendingBytes(kitty_pending *p)
{
    size_t n;

    if (p->cmd.transmission != 'd') {
        return p->cmd.payload;
    }
    n = SimdBase64DecodeText(p->cmd.payload, p->memory.base);
    return (str){ (const char *)p->memory.base, n == SIZE_MAX ? 0 : n };
}

/* Takes the memory of pend. */
static bool
GraphicsKittyDecodePending(kitty_pending pend, bitmap *out)
{
    bool ok;

    *out = (bitmap){ 0 };
    if (pend.is_sixel) {
        ok = GraphicsSixelDecode(pend.cmd.payload, pend.sixel, out);
    } else {
        str raw = GraphicsKittyPendingBytes(&pend);

        ok = raw.len && GraphicsKittyDecodeLoaded(&pend.memory, raw, &pend.cmd, out);
    }
    ArenaRelease(&pend.memory);
    if (!ok) {
        ArenaRelease(&out->memory);
    }
    return ok;
}

static void
GraphicsKittyJobRun(void *arg)
{
    kitty_job *job = arg;

    job->ok = GraphicsKittyDecodePending(job->pend, &job->result);
    __atomic_store_n(&job->done, true, __ATOMIC_RELEASE);
}

static bool
GraphicsKittySixelImage(str body, sixel_params params, kitty_image *out)
{
    bitmap b = { 0 };
    kitty_pending pend = { .is_sixel = true, .sixel = params };

    if (params.palette) {
        if (!GraphicsSixelDecode(body, params, &b)) {
            ArenaRelease(&b.memory);
            return false;
        }
    } else {
        char *data = ArenaTryPush(&pend.memory, body.len);

        if (!data) {
            ArenaRelease(&pend.memory);
            return false;
        }
        memcpy(data, body.ptr, body.len);
        pend.cmd.payload = (str){ data, body.len };
        b = GraphicsSixelMeasure(body, params);
    }
    *out = (kitty_image){ .width = b.width, .height = b.height, .rgba = b.rgba, .pixels = b.memory, .pending = pend };
    return true;
}

static uint32_t
GraphicsKittyCellsFor(uint64_t pixels, uint32_t cell)
{
    uint64_t n = (pixels ? pixels - 1 : 0) / cell + 1;

    return n > UINT32_MAX ? UINT32_MAX : (uint32_t)n;
}

static kitty_placement
GraphicsKittyPlacementAt(const kitty_command *cmd, kitty_cursor cursor, uint8_t which)
{
    kitty_placement p = cmd->place;

    p.row = cursor.base + cursor.row;
    p.col = cursor.col;
    p.screen = which;
    return p;
}

static kitty_rect
GraphicsKittyPlacementCrop(const kitty_placement *p, const kitty_image *img)
{
    uint32_t x = MIN(p->src.x, img->width);
    uint32_t y = MIN(p->src.y, img->height);
    uint32_t mw = img->width - x, mh = img->height - y;

    return (kitty_rect){
        x,
        y,
        !p->src.w ? mw : MIN(p->src.w, mw),
        !p->src.h ? mh : MIN(p->src.h, mh),
    };
}

static void
GraphicsKittyPlacementPixelSize(const kitty_placement *p, const kitty_image *img, uint32_t cell_w, uint32_t cell_h,
                                uint64_t *width, uint64_t *height)
{
    kitty_rect src = GraphicsKittyPlacementCrop(p, img);
    uint64_t pw, ph;

    if (!src.w || !src.h) {
        *width = 0;
        *height = 0;
        return;
    }
    pw = p->size.cols ? (uint64_t)p->size.cols * cell_w : src.w;
    ph = p->size.rows ? (uint64_t)p->size.rows * cell_h : src.h;
    if (p->size.cols && !p->size.rows) {
        unsigned __int128 v = (unsigned __int128)pw * src.h / src.w;

        ph = v > UINT64_MAX ? UINT64_MAX : (uint64_t)v;
        ph = ph ? ph : 1;
    }
    if (p->size.rows && !p->size.cols) {
        unsigned __int128 v = (unsigned __int128)ph * src.w / src.h;

        pw = v > UINT64_MAX ? UINT64_MAX : (uint64_t)v;
        pw = pw ? pw : 1;
    }
    *width = pw;
    *height = ph;
}

static kitty_span
GraphicsKittyPlacementSpan(const kitty_placement *p, const kitty_image *img, uint32_t cell_w, uint32_t cell_h)
{
    uint64_t w, h;

    GraphicsKittyPlacementPixelSize(p, img, cell_w, cell_h, &w, &h);
    return (kitty_span){ GraphicsKittyCellsFor(w, cell_w), GraphicsKittyCellsFor(h, cell_h) };
}

static int64_t
GraphicsKittyPlacementEnd(const kitty_placement *p)
{
    return p->row + MAX(p->size.rows, p->span.rows);
}

static bool
GraphicsKittyPlacementVisible(const kitty_placement *p, int64_t base, uint16_t rows)
{
    return p->row < base + rows && GraphicsKittyPlacementEnd(p) > base;
}

/* Forget the image being received. With discard, skip the rest of it too. */
static void
GraphicsKittyStoreAbort(kitty_store *s, bool discard)
{
    s->assembling = false;
    s->discarding = discard;
    s->chunks_len = 0;
    ArenaRelease(&s->chunks);
}

static void
GraphicsKittyImageRelease(kitty_image *img)
{
    ArenaRelease(&img->pixels);
    ArenaRelease(&img->pending.memory);
}

static void
GraphicsKittyStoreClear(kitty_store *s)
{
    for (size_t i = 0; i < s->images_len; i++) {
        GraphicsKittyImageRelease(&s->images[i]);
    }
    s->images_len = 0;
    s->placements_len = 0;
    s->virtuals_len = 0;
    GraphicsKittyStoreAbort(s, false);
}

static void
GraphicsKittyStoreRelease(kitty_store *s)
{
    for (size_t i = 0; i < KITTY_MAX_JOBS; i++) {
        PlatformThreadJoin(&s->jobs[i].thread);
        ArenaRelease(&s->jobs[i].result.memory);
    }
    GraphicsKittyStoreClear(s);
    ArenaRelease(&s->scratch);
    memset(s, 0, sizeof *s);
}

static kitty_image *
GraphicsKittyStoreFindMut(kitty_store *s, uint32_t id)
{
    for (size_t i = 0; i < s->images_len; i++) {
        if (s->images[i].id == id) {
            return &s->images[i];
        }
    }
    return NULL;
}

static const kitty_image *
GraphicsKittyStoreFind(const kitty_store *s, uint32_t id)
{
    return GraphicsKittyStoreFindMut((kitty_store *)s, id);
}

static bool
GraphicsKittyStoreHasPlacement(const kitty_store *s, uint32_t id)
{
    for (size_t i = 0; i < s->placements_len; i++) {
        if (s->placements[i].image_id == id) {
            return true;
        }
    }
    for (size_t i = 0; i < s->virtuals_len; i++) {
        if (s->virtuals[i].image_id == id) {
            return true;
        }
    }
    return false;
}

static void
GraphicsKittyPlacementsRemoveAt(kitty_placement *list, size_t *len, size_t i)
{
    memmove(list + i, list + i + 1, (*len - i - 1) * sizeof *list);
    --*len;
}

static void
GraphicsKittyPlacementsRemove(kitty_placement *list, size_t *len, uint32_t id, uint32_t place_id)
{
    for (size_t i = *len; i-- > 0;) {
        if (list[i].image_id == id && (!place_id || list[i].place_id == place_id)) {
            GraphicsKittyPlacementsRemoveAt(list, len, i);
        }
    }
}

/* Remove the placements of an image, or with a place_id only that one. */
static void
GraphicsKittyStoreRemovePlacements(kitty_store *s, uint32_t id, uint32_t place_id)
{
    GraphicsKittyPlacementsRemove(s->placements, &s->placements_len, id, place_id);
    GraphicsKittyPlacementsRemove(s->virtuals, &s->virtuals_len, id, place_id);
}

static void
GraphicsKittyStoreRemoveImageAt(kitty_store *s, size_t i)
{
    GraphicsKittyImageRelease(&s->images[i]);
    memmove(s->images + i, s->images + i + 1, (s->images_len - i - 1) * sizeof *s->images);
    s->images_len--;
}

static void
GraphicsKittyStoreRemoveImage(kitty_store *s, uint32_t id)
{
    const kitty_image *img = GraphicsKittyStoreFind(s, id);

    if (img) {
        GraphicsKittyStoreRemoveImageAt(s, (size_t)(img - s->images));
    }
    GraphicsKittyStoreRemovePlacements(s, id, 0);
}

static void
GraphicsKittyStoreGcUnplaced(kitty_store *s)
{
    for (size_t i = s->images_len; i-- > 0;) {
        kitty_image *img = &s->images[i];

        if (!img->assigned || !img->placed || GraphicsKittyStoreHasPlacement(s, img->id)) {
            continue;
        }
        GraphicsKittyStoreRemoveImageAt(s, i);
    }
}

static void
GraphicsKittyStoreFreeIfOrphan(kitty_store *s, uint32_t id)
{
    const kitty_image *img = GraphicsKittyStoreFind(s, id);

    if (img && img->assigned && img->placed && !GraphicsKittyStoreHasPlacement(s, id)) {
        GraphicsKittyStoreRemoveImage(s, id);
    }
}

static void
GraphicsKittyStoreDropScreen(kitty_store *s, uint8_t which)
{
    for (size_t i = s->placements_len; i-- > 0;) {
        if (s->placements[i].screen == which) {
            GraphicsKittyPlacementsRemoveAt(s->placements, &s->placements_len, i);
        }
    }
    GraphicsKittyStoreGcUnplaced(s);
}

static const kitty_placement *
GraphicsKittyStoreVirtual(const kitty_store *s, uint32_t id)
{
    for (size_t i = 0; i < s->virtuals_len; i++) {
        if (s->virtuals[i].image_id == id) {
            return &s->virtuals[i];
        }
    }
    return NULL;
}

static void
GraphicsKittyStoreExpire(kitty_store *s, uint8_t which, int64_t oldest)
{
    int64_t low = INT64_MAX;

    if (oldest < s->min_end[which]) {
        return;
    }
    for (size_t i = s->placements_len; i-- > 0;) {
        kitty_placement p = s->placements[i];
        int64_t end = GraphicsKittyPlacementEnd(&p);

        if (p.screen != which) {
            continue;
        }
        if (end <= oldest) {
            GraphicsKittyPlacementsRemoveAt(s->placements, &s->placements_len, i);
            GraphicsKittyStoreFreeIfOrphan(s, p.image_id);
        } else {
            low = MIN(low, end);
        }
    }
    s->min_end[which] = low;
}

static void
GraphicsKittyStoreScrollRegion(kitty_store *s, uint8_t which, int64_t base, uint16_t top, uint16_t bottom, uint16_t n)
{
    int64_t lo = base + top, hi = base + bottom;

    for (size_t i = s->placements_len; i-- > 0;) {
        kitty_placement *p = &s->placements[i];

        if (p->screen != which || GraphicsKittyPlacementEnd(p) <= lo || p->row > hi) {
            continue;
        }
        p->row -= n;
        if (GraphicsKittyPlacementEnd(p) <= lo) {
            uint32_t id = p->image_id;

            GraphicsKittyPlacementsRemoveAt(s->placements, &s->placements_len, i);
            GraphicsKittyStoreFreeIfOrphan(s, id);
        } else {
            int64_t end = GraphicsKittyPlacementEnd(p);

            s->min_end[which] = MIN(s->min_end[which], end);
        }
    }
}

static void
GraphicsKittyStorePlacementsChanged(kitty_store *s)
{
    s->min_end[0] = INT64_MAX;
    s->min_end[1] = INT64_MAX;
    for (size_t i = 0; i < s->placements_len; i++) {
        kitty_placement *p = &s->placements[i];
        const kitty_image *img = GraphicsKittyStoreFind(s, p->image_id);
        int64_t end;

        if (!img) {
            continue;
        }
        p->span = GraphicsKittyPlacementSpan(p, img, s->cell_w, s->cell_h);
        end = GraphicsKittyPlacementEnd(p);
        s->min_end[p->screen] = MIN(s->min_end[p->screen], end);
    }
    s->dirty = true;
}

static size_t
GraphicsKittyStoreAnchors(const kitty_store *s, uint8_t which, grid_anchor out[KITTY_MAX_PLACEMENTS])
{
    size_t n = 0;

    for (size_t i = 0; i < s->placements_len; i++) {
        if (s->placements[i].screen != which) {
            continue;
        }
        out[n++] = (grid_anchor){ .row = s->placements[i].row, .col = s->placements[i].col, .offset = GRID_NO_OFFSET };
    }
    return n;
}

static void
GraphicsKittyStoreMoveTo(kitty_store *s, uint8_t which, const grid_anchor *moved, size_t len)
{
    size_t k = 0;

    for (size_t i = 0; i < s->placements_len && k < len; i++) {
        if (s->placements[i].screen != which) {
            continue;
        }
        s->placements[i].row = moved[k].row;
        s->placements[i].col = moved[k].col;
        k++;
    }
    GraphicsKittyStorePlacementsChanged(s);
}

static void
GraphicsKittyStoreSetCellSize(kitty_store *s, uint32_t cell_w, uint32_t cell_h)
{
    assert(cell_w && cell_h);
    if (s->cell_w == cell_w && s->cell_h == cell_h) {
        return;
    }
    s->cell_w = cell_w;
    s->cell_h = cell_h;
    GraphicsKittyStorePlacementsChanged(s);
}

static size_t
GraphicsKittyImageBytes(const kitty_image *img)
{
    unsigned __int128 px = (unsigned __int128)img->width * img->height * 4;
    size_t rgba = px > SIZE_MAX ? SIZE_MAX : (size_t)px;
    size_t encoded = img->pending.memory.base ? img->pending.cmd.payload.len : img->rgba ? rgba : 0;
    size_t most = MAX(rgba, encoded);

    return MAX(img->cache_cost, most);
}

static size_t
GraphicsKittyStoreCacheBytes(const kitty_store *s)
{
    size_t total = 0;

    for (size_t i = 0; i < s->images_len; i++) {
        size_t b = GraphicsKittyImageBytes(&s->images[i]);

        total = total + b < total ? SIZE_MAX : total + b;
    }
    return total;
}

static bool
GraphicsKittyStoreMakeRoom(kitty_store *s, size_t bytes, uint32_t protect, bool inserting)
{
    size_t max = s->max_cache_bytes ? s->max_cache_bytes : GRAPHICS_KITTY_MAX_BYTES;

    if (bytes > max) {
        return false;
    }
    for (;;) {
        const kitty_image *kept = GraphicsKittyStoreFind(s, protect);
        size_t old = kept ? GraphicsKittyImageBytes(kept) : 0;
        bool found = false;
        uint32_t victim = 0;

        if (GraphicsKittyStoreCacheBytes(s) - old <= max - bytes &&
            (!inserting || s->images_len < KITTY_MAX_IMAGES)) {
            return true;
        }
        for (size_t i = 0; i < s->images_len; i++) {
            const kitty_image *img = &s->images[i];

            if (img->id == protect) {
                continue;
            }
            if (!found) {
                victim = img->id;
                found = true;
            }
            /* Both are oldest first, so that is mostly where its placement is. */
            if (i < s->placements_len && s->placements[i].image_id == img->id) {
                continue;
            }
            if (!GraphicsKittyStoreHasPlacement(s, img->id)) {
                victim = img->id;
                break;
            }
        }
        if (!found) {
            return false;
        }
        GraphicsKittyStoreRemoveImage(s, victim);
    }
}

static bool
GraphicsKittyStoreUpsertImage(kitty_store *s, kitty_image img)
{
    kitty_image *slot;

    img.cache_cost = GraphicsKittyImageBytes(&img);
    img.serial = s->next_serial++;
    if (!GraphicsKittyStoreMakeRoom(s, img.cache_cost, img.id, !GraphicsKittyStoreFind(s, img.id))) {
        return false;
    }
    slot = GraphicsKittyStoreFindMut(s, img.id);
    if (slot) {
        GraphicsKittyImageRelease(slot);
        GraphicsKittyStoreRemovePlacements(s, img.id, 0);
    } else {
        slot = &s->images[s->images_len++];
    }
    *slot = img;
    return true;
}

/* False if there is no such image. */
static bool
GraphicsKittyStorePlace(kitty_store *s, const kitty_command *cmd, kitty_cursor cursor, uint8_t which)
{
    kitty_placement p = GraphicsKittyPlacementAt(cmd, cursor, which);
    kitty_placement *list = cmd->is_virtual ? s->virtuals : s->placements;
    size_t *len = cmd->is_virtual ? &s->virtuals_len : &s->placements_len, at = *len;
    kitty_image *img = GraphicsKittyStoreFindMut(s, p.image_id);
    bool full;

    if (!img) {
        return false;
    }
    for (size_t i = 0; i < *len && (p.place_id || cmd->is_virtual); i++) {
        if (list[i].image_id == p.image_id && list[i].place_id == p.place_id) {
            at = i;
            break;
        }
    }
    full = at == KITTY_MAX_PLACEMENTS;
    if (full) {
        GraphicsKittyPlacementsRemoveAt(list, len, 0);
        at--;
    }
    p.span = GraphicsKittyPlacementSpan(&p, img, s->cell_w, s->cell_h);
    list[at] = p;
    *len += at == *len;
    img->placed = true;
    if (!cmd->is_virtual) {
        int64_t end = GraphicsKittyPlacementEnd(&p);

        s->min_end[which] = MIN(s->min_end[which], end);
    }
    if (full) {
        GraphicsKittyStoreGcUnplaced(s);
    }
    s->dirty = true;
    return true;
}

static void
GraphicsKittyStoreReply(kitty_store *s, const kitty_command *cmd, const char *msg, bool is_error)
{
    int n;

    if (cmd->quiet >= 2 || (cmd->quiet == 1 && !is_error)) {
        return;
    }
    if (cmd->place.image_id && cmd->place.place_id) {
        n = stbsp_snprintf(s->reply, sizeof s->reply, "\x1b_Gi=%u,p=%u;%s\x1b\\", cmd->place.image_id, cmd->place.place_id, msg);
    } else if (cmd->place.image_id) {
        n = stbsp_snprintf(s->reply, sizeof s->reply, "\x1b_Gi=%u;%s\x1b\\", cmd->place.image_id, msg);
    } else {
        n = stbsp_snprintf(s->reply, sizeof s->reply, "\x1b_G;%s\x1b\\", msg);
    }
    s->reply_len = n > 0 && (size_t)n < sizeof s->reply ? (size_t)n : 0;
}

static void
GraphicsKittyStoreOk(kitty_store *s, const kitty_command *cmd)
{
    GraphicsKittyStoreReply(s, cmd, "OK", false);
}

static void
GraphicsKittyStoreFail(kitty_store *s, const kitty_command *cmd, const char *msg)
{
    GraphicsKittyStoreReply(s, cmd, msg, true);
}

static void
GraphicsKittyStoreQuery(kitty_store *s, const kitty_command *cmd)
{
    if (cmd->compression && cmd->compression != 'z') {
        GraphicsKittyStoreFail(s, cmd, "EINVAL:unsupported compression");
        return;
    }
    switch (cmd->transmission) {
    case 'd':
        GraphicsKittyStoreOk(s, cmd);
        break;
    case 'f':
    case 't':
        if (GraphicsKittyPathExists(cmd->payload)) {
            GraphicsKittyStoreOk(s, cmd);
        } else {
            GraphicsKittyStoreFail(s, cmd, "ENOENT");
        }
        break;
    default:
        GraphicsKittyStoreFail(s, cmd, "EINVAL:unsupported transmission");
        break;
    }
}

/* Read the file of p, if its payload is in one, and set the size of the image. */
static bool
GraphicsKittyPendingOpen(kitty_pending *p, arena *scratch, size_t *cost)
{
    kitty_command *cmd = &p->cmd;
    str *data = &cmd->payload;
    uint32_t *w = &cmd->width, *h = &cmd->height;
    bool pixels = cmd->format == 24 || cmd->format == 32, b64 = cmd->transmission == 'd';
    size_t n;

    if (!data->len || (cmd->compression && cmd->compression != 'z')) {
        return false;
    }
    if (!b64) {
        arena file = { 0 };
        uint8_t *bytes = GraphicsKittyReadFile(cmd, &file, &n);

        ArenaRelease(&p->memory);
        p->memory = file;
        if (!bytes) {
            return false;
        }
        *data = (str){ (const char *)bytes, n };
    }
    *cost = data->len;
    if (cmd->compression) {
        str raw;

        if (!GraphicsKittyCompressionSize(cmd, &n)) {
            return false;
        }
        if (pixels || GraphicsProbeSize(*data, b64, GraphicsInflatedPngProbe, scratch, w, h)) {
            return true;
        }
        raw = GraphicsKittyPendingBytes(p);
        if (!raw.len || !GraphicsKittyInflate(&p->memory, &raw, cmd)) {
            return false;
        }
        *data = raw;
        *cost = MAX(*cost, raw.len);
        cmd->transmission = 'f';
        cmd->compression = 0;
        b64 = false;
    }
    if (GraphicsPngSize(*data, b64, w, h)) {
        return true;
    }
    if (pixels) {
        return *w && *h && *w <= GRAPHICS_KITTY_MAX_DIM && *h <= GRAPHICS_KITTY_MAX_DIM;
    }
    return GraphicsProbeSize(*data, b64, GraphicsImageInfo, scratch, w, h);
}

/* Make an image of cmd, to be decoded once visible. Takes memory, which holds the payload. */
static bool
GraphicsKittyStoreLoad(kitty_store *s, const kitty_command *cmd, arena memory, kitty_image *out)
{
    kitty_pending pend = { .memory = memory, .cmd = *cmd };
    size_t cost;
    bool ok = GraphicsKittyPendingOpen(&pend, &s->scratch, &cost);

    ArenaRewind(&s->scratch, 0);
    if (!ok) {
        ArenaRelease(&pend.memory);
        return false;
    }
    *out = (kitty_image){ .width = pend.cmd.width, .height = pend.cmd.height, .pending = pend, .cache_cost = cost };
    return true;
}

static uint32_t
GraphicsKittyStoreTakeId(kitty_store *s)
{
    for (;;) {
        uint32_t id = s->next_id++;

        if (!s->next_id) {
            s->next_id = 1;
        }
        if (id && !GraphicsKittyStoreFind(s, id)) {
            return id;
        }
    }
}

static bool
GraphicsKittyStoreMovedCursor(const kitty_store *s, const kitty_command *cmd, kitty_cursor cursor, uint16_t cols,
                              uint16_t rows, kitty_cursor *out)
{
    const kitty_image *img;
    kitty_span span;
    uint64_t w, h, r, c;

    if (cmd->is_virtual || !cmd->cursor_move || !cols || !rows ||
        !(img = GraphicsKittyStoreFind(s, cmd->place.image_id))) {
        return false;
    }
    GraphicsKittyPlacementPixelSize(&cmd->place, img, s->cell_w, s->cell_h, &w, &h);
    if (!w || !h) {
        return false;
    }
    span = GraphicsKittyPlacementSpan(&cmd->place, img, s->cell_w, s->cell_h);
    r = (uint64_t)cursor.row + span.rows;
    c = (uint64_t)cursor.col + span.cols;
    *out = cursor;
    out->row = (uint16_t)MIN(r, rows - 1u);
    out->col = (uint16_t)MIN(c, cols - 1u);
    return true;
}

static bool
GraphicsKittyStoreFinish(kitty_store *s, kitty_command cmd, arena memory, kitty_cursor cursor, uint16_t cols,
                         uint16_t rows, uint8_t which, kitty_cursor *moved)
{
    kitty_image img;

    if (!GraphicsKittyStoreLoad(s, &cmd, memory, &img)) {
        GraphicsKittyStoreFail(s, &cmd, "EINVAL:could not load image");
        return false;
    }
    img.assigned = !cmd.place.image_id;
    img.id = img.assigned ? GraphicsKittyStoreTakeId(s) : cmd.place.image_id;
    if (!GraphicsKittyStoreUpsertImage(s, img)) {
        GraphicsKittyImageRelease(&img);
        GraphicsKittyStoreFail(s, &cmd, "EINVAL:could not load image");
        return false;
    }
    cmd.place.image_id = img.id;
    s->dirty = true;
    if (cmd.action == 'T') {
        GraphicsKittyStorePlace(s, &cmd, cursor, which);
    }
    GraphicsKittyStoreOk(s, &cmd);
    return cmd.action == 'T' && GraphicsKittyStoreMovedCursor(s, &cmd, cursor, cols, rows, moved);
}

static void
GraphicsKittyStoreRemoveAtCursor(kitty_store *s, kitty_cursor cursor, uint8_t which)
{
    int64_t row = cursor.base + cursor.row;

    for (size_t i = s->placements_len; i-- > 0;) {
        const kitty_placement *p = &s->placements[i];
        uint32_t span = MAX(p->size.cols, p->span.cols);

        if (p->screen == which && p->row <= row && row < GraphicsKittyPlacementEnd(p) && p->col <= cursor.col &&
            (int64_t)cursor.col < (int64_t)p->col + span) {
            GraphicsKittyPlacementsRemoveAt(s->placements, &s->placements_len, i);
        }
    }
}

static void
GraphicsKittyStoreDropVisible(kitty_store *s, uint8_t which, int64_t base, uint16_t rows)
{
    bool any = false;

    for (size_t i = s->placements_len; i-- > 0;) {
        if (s->placements[i].screen != which || !GraphicsKittyPlacementVisible(&s->placements[i], base, rows)) {
            continue;
        }
        GraphicsKittyPlacementsRemoveAt(s->placements, &s->placements_len, i);
        any = true;
    }
    if (any) {
        GraphicsKittyStoreGcUnplaced(s);
        s->dirty = true;
    }
}

static void
GraphicsKittyStoreDelete(kitty_store *s, const kitty_command *cmd, kitty_cursor cursor, uint8_t which, uint16_t cols,
                         uint16_t rows)
{
    size_t placements_before = s->placements_len, virtuals_before = s->virtuals_len, images_before = s->images_len;
    uint32_t affected[KITTY_MAX_PLACEMENTS + 1];
    size_t n = 0;
    bool free_data = cmd->delete_what >= 'A' && cmd->delete_what <= 'Z';
    uint8_t kind = free_data ? (uint8_t)(cmd->delete_what + ('a' - 'A')) : cmd->delete_what;
    kitty_rect at = cmd->place.src;

    GraphicsKittyStoreAbort(s, false);
    while (n < s->placements_len) {
        affected[n] = s->placements[n].image_id;
        n++;
    }
    switch (kind) {
    case 'a':
        GraphicsKittyStoreDropVisible(s, which, cursor.base, rows);
        break;
    case 'i':
        GraphicsKittyStoreRemovePlacements(s, cmd->place.image_id, cmd->place.place_id);
        affected[n++] = cmd->place.image_id;
        break;
    case 'p':
        if (!at.x || !at.y || at.x > cols || at.y > rows) {
            return;
        }
        cursor.col = (uint16_t)(at.x - 1);
        cursor.row = (uint16_t)(at.y - 1);
        GraphicsKittyStoreRemoveAtCursor(s, cursor, which);
        break;
    case 'c':
        GraphicsKittyStoreRemoveAtCursor(s, cursor, which);
        break;
    default:
        return;
    }
    for (size_t k = 0; free_data && k < n; k++) {
        if (!GraphicsKittyStoreHasPlacement(s, affected[k])) {
            GraphicsKittyStoreRemoveImage(s, affected[k]);
        }
    }
    GraphicsKittyStoreGcUnplaced(s);
    if (s->placements_len != placements_before || s->virtuals_len != virtuals_before ||
        s->images_len != images_before) {
        GraphicsKittyStorePlacementsChanged(s);
    }
}

static bool
GraphicsKittyStoreApply(kitty_store *s, str bytes, kitty_cursor cursor, uint16_t cols, uint16_t rows, uint8_t which,
                        const kitty_donor *donor, kitty_cursor *moved)
{
    kitty_command cmd, done;
    size_t max = s->max_transfer ? s->max_transfer : GRAPHICS_KITTY_MAX_BYTES;
    arena memory;

    if (!GraphicsKittyParse(bytes, &cmd)) {
        return false;
    }
    switch (cmd.action) {
    case 'q':
        GraphicsKittyStoreQuery(s, &cmd);
        return false;
    case 'd':
        GraphicsKittyStoreDelete(s, &cmd, cursor, which, cols, rows);
        return false;
    case 'p':
        if (!GraphicsKittyStorePlace(s, &cmd, cursor, which)) {
            GraphicsKittyStoreFail(s, &cmd, "ENOENT:image not found");
            return false;
        }
        GraphicsKittyStoreOk(s, &cmd);
        return GraphicsKittyStoreMovedCursor(s, &cmd, cursor, cols, rows, moved);
    case 't':
    case 'T':
        break;
    default:
        return false;
    }
    if (cmd.transmission != 'd' && cmd.transmission != 'f' && cmd.transmission != 't') {
        return false;
    }
    if (s->discarding) {
        s->discarding = cmd.more;
        return false;
    }
    if (!s->assembling) {
        s->pending = cmd;
        s->chunks_len = 0;
    }
    assert(s->chunks_len <= max);
    if (cmd.payload.len > max - s->chunks_len) {
        GraphicsKittyStoreFail(s, &s->pending, "EINVAL:transfer too large");
        GraphicsKittyStoreAbort(s, cmd.more);
        return false;
    }
    if (donor && !s->assembling && !cmd.more && cmd.transmission == 'd' && cmd.payload.len) {
        size_t at = (size_t)(cmd.payload.ptr - bytes.ptr);

        memory = donor->take(donor->ctx);
        if (memory.base) {
            cmd.payload.ptr = (const char *)memory.base + donor->off + at;
            return GraphicsKittyStoreFinish(s, cmd, memory, cursor, cols, rows, which, moved);
        }
    }
    if (cmd.payload.len) {
        if (!ArenaTryGrow(&s->chunks, s->chunks_len + cmd.payload.len)) {
            GraphicsKittyStoreAbort(s, cmd.more);
            return false;
        }
        memcpy(s->chunks.base + s->chunks_len, cmd.payload.ptr, cmd.payload.len);
        s->chunks_len += cmd.payload.len;
    }
    s->assembling = cmd.more;
    if (cmd.more) {
        return false;
    }
    done = s->pending;
    done.more = false;
    done.payload = (str){ (const char *)s->chunks.base, s->chunks_len };
    memory = s->chunks;
    s->chunks = (arena){ 0 };
    s->chunks_len = 0;
    if (cmd.place.image_id) {
        done.place.image_id = cmd.place.image_id;
    }
    if (cmd.action != 't') {
        done.action = cmd.action;
    }
    return GraphicsKittyStoreFinish(s, done, memory, cursor, cols, rows, which, moved);
}

static kitty_fed
GraphicsKittyStoreFeed(kitty_store *s, str bytes, kitty_cursor cursor, uint16_t cols, uint16_t rows, uint8_t which,
                       const kitty_donor *donor)
{
    kitty_fed fed = { 0 };

    s->reply_len = 0;
    s->dirty = false;
    fed.moved = GraphicsKittyStoreApply(s, bytes, cursor, cols, rows, which, donor, &fed.cursor);
    fed.reply = (str){ s->reply, s->reply_len };
    fed.changed = s->dirty;
    return fed;
}

/* Show what an image was decoded to. Takes the memory of bmp. */
static bool
GraphicsKittyStoreInstall(kitty_store *s, uint32_t id, uint64_t serial, bool ok, bitmap bmp)
{
    kitty_image *img = GraphicsKittyStoreFindMut(s, id);
    size_t cost;

    if (!img || img->serial != serial) {
        ArenaRelease(&bmp.memory);
        return false;
    }
    cost = MAX(img->cache_cost, (size_t)bmp.width * bmp.height * 4);
    if (!ok || !GraphicsKittyStoreMakeRoom(s, cost, id, false)) {
        ArenaRelease(&bmp.memory);
        GraphicsKittyStoreRemoveImage(s, id);
        return true;
    }
    img = GraphicsKittyStoreFindMut(s, id);
    assert(img && !img->pixels.base);
    img->rgba = bmp.rgba;
    img->pixels = bmp.memory;
    img->cache_cost = cost;
    img->width = bmp.width;
    img->height = bmp.height;
    img->serial = s->next_serial++;
    s->dirty = true;
    return true;
}

/* Decode img in the background, now or later. False if there is no thread for it. */
static bool
GraphicsKittyJobStart(kitty_store *s, kitty_image *img)
{
    for (size_t i = 0; i < KITTY_MAX_JOBS; i++) {
        kitty_job *job = &s->jobs[i];

        if (job->thread.fn) {
            continue;
        }
        *job = (kitty_job){ .id = img->id, .serial = img->serial, .pend = img->pending };
        if (!PlatformThreadStart(&job->thread, GraphicsKittyJobRun, job)) {
            return false;
        }
        img->pending.memory = (arena){ 0 };
        return true;
    }
    return true;
}

static void
GraphicsKittyStoreDecodeVisible(kitty_store *s, uint8_t which, int64_t base, uint16_t rows)
{
    uint32_t ids[2 * KITTY_MAX_PLACEMENTS];
    size_t n = 0;
    bool installed = false;

    /* Installing an image can drop others and their placements: list them first. */
    for (size_t i = 0; i < s->virtuals_len; i++) {
        ids[n++] = s->virtuals[i].image_id;
    }
    for (size_t i = 0; i < s->placements_len; i++) {
        const kitty_placement *p = &s->placements[i];

        if (p->screen == which && GraphicsKittyPlacementVisible(p, base, rows)) {
            ids[n++] = p->image_id;
        }
    }
    for (size_t k = 0; k < n; k++) {
        kitty_image *img = GraphicsKittyStoreFindMut(s, ids[k]);
        kitty_pending pend;
        bitmap bmp;
        bool ok;

        if (!img || !img->pending.memory.base || (s->async_decode && GraphicsKittyJobStart(s, img))) {
            continue;
        }
        pend = img->pending;
        img->pending.memory = (arena){ 0 };
        ok = GraphicsKittyDecodePending(pend, &bmp);
        installed = GraphicsKittyStoreInstall(s, ids[k], img->serial, ok, bmp) || installed;
    }
    if (installed) {
        GraphicsKittyStorePlacementsChanged(s);
    }
}

static bool
GraphicsKittyStoreCollectDecoded(kitty_store *s)
{
    bool installed = false, collected = false;

    for (size_t i = 0; i < KITTY_MAX_JOBS; i++) {
        kitty_job *job = &s->jobs[i];

        if (!job->thread.fn || !__atomic_load_n(&job->done, __ATOMIC_ACQUIRE)) {
            continue;
        }
        PlatformThreadJoin(&job->thread);
        collected = true;
        installed = GraphicsKittyStoreInstall(s, job->id, job->serial, job->ok, job->result) || installed;
        job->result = (bitmap){ 0 };
    }
    if (installed) {
        GraphicsKittyStorePlacementsChanged(s);
    }
    return collected;
}

static bool
GraphicsKittyStorePlaceImage(kitty_store *s, kitty_image img, kitty_cursor cursor, uint8_t which)
{
    kitty_command cmd = GraphicsKittyCommandDefault();

    img.id = GraphicsKittyStoreTakeId(s);
    img.assigned = true;
    if (!GraphicsKittyStoreUpsertImage(s, img)) {
        GraphicsKittyImageRelease(&img);
        return false;
    }
    cmd.place.image_id = img.id;
    return GraphicsKittyStorePlace(s, &cmd, cursor, which);
}
