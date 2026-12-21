#include "graphics.h"
#include "simd.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wuffs.h>

#define GRAPHICS_KITTY_MAX_DIM    10000u
#define GRAPHICS_KITTY_MAX_IMAGES 64
#define GRAPHICS_KITTY_MAX_JOBS   4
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

typedef int (*graphics_probe)(const uint8_t *data, size_t len, bool whole, uint32_t *w, uint32_t *h);

struct kitty_job {
    uint32_t         id;
    uint64_t         serial;
    kitty_pending    pend;
    uint32_t         width;
    uint32_t         height;
    bool             ok;
    bitmap           result;
    bool             done;
    platform_thread *thread;
};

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

static uint32_t
GraphicsBe32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void
GraphicsPutBe32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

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
GraphicsImageDecoder(const uint8_t *d, size_t n, bool *gif)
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
    if (!size || !(mem = calloc(1, size))) {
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
        free(mem);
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
GraphicsImageCgbiToPng(const uint8_t *d, size_t n, size_t *out_n, bool *alpha)
{
    uint8_t *out = malloc(n + 64);
    size_t o = 8, pos = 8, idat_len_at = 0;
    bool in_idat = false, done_idat = false;

    if (!out) {
        return NULL;
    }
    memcpy(out, d, 8);
    *alpha = false;
    while (pos + 12 <= n) {
        uint32_t len = GraphicsBe32(d + pos);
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
        free(out);
        return NULL;
    }
    memset(out + o, 0, 8);
    o += 8;
    GraphicsPutBe32(out + idat_len_at, (uint32_t)(o - idat_len_at - 12));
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

            p[c] = (uint8_t)(v > 255 ? 255 : v);
        }
    }
}

static int
GraphicsImageInfo(str data, bool whole, uint32_t *w, uint32_t *h)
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
        iw = GraphicsBe32(d + 32);
        ih = GraphicsBe32(d + 36);
        if (!iw || !ih || iw > IMAGE_MAX_DIMENSION || ih > IMAGE_MAX_DIMENSION) {
            return 0;
        }
        *w = iw;
        *h = ih;
        return 1;
    }
    dec = GraphicsImageDecoder(d, n, &gif);
    if (!dec) {
        return !whole && n < 8 ? -1 : 0;
    }
    src = wuffs_base__ptr_u8__reader((uint8_t *)d, n, whole);
    st = wuffs_base__image_decoder__decode_image_config(dec, &ic, &src);
    free(dec);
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
GraphicsImageDecodeWuffs(const uint8_t *data, size_t n, bitmap *out)
{
    wuffs_base__image_decoder *dec;
    wuffs_base__io_buffer src;
    wuffs_base__image_config ic;
    wuffs_base__pixel_buffer pb;
    uint8_t *pixels = NULL, *work = NULL;
    uint32_t iw, ih;
    uint64_t wl;
    size_t size;
    bool gif, ok = false;

    dec = GraphicsImageDecoder(data, n, &gif);
    if (!dec) {
        return false;
    }
    src = wuffs_base__ptr_u8__reader((uint8_t *)data, n, true);
    if (wuffs_base__image_decoder__decode_image_config(dec, &ic, &src).repr) {
        goto done;
    }
    iw = wuffs_base__pixel_config__width(&ic.pixcfg);
    ih = wuffs_base__pixel_config__height(&ic.pixcfg);
    if (!iw || !ih || iw > IMAGE_MAX_DIMENSION || ih > IMAGE_MAX_DIMENSION) {
        goto done;
    }
    wuffs_base__pixel_config__set(&ic.pixcfg, WUFFS_BASE__PIXEL_FORMAT__RGBA_NONPREMUL,
                                  WUFFS_BASE__PIXEL_SUBSAMPLING__NONE, iw, ih);
    size = (size_t)iw * ih * 4;
    pixels = calloc(size, 1);
    if (!pixels) {
        goto done;
    }
    wl = wuffs_base__image_decoder__workbuf_len(dec).max_incl;
    if (wl > SIZE_MAX) {
        goto done;
    }
    if (wl) {
        work = malloc((size_t)wl);
        if (!work) {
            goto done;
        }
    }
    if (gif) {
        wuffs_base__frame_config fc;

        if (wuffs_base__image_decoder__decode_frame_config(dec, &fc, &src).repr) {
            goto done;
        }
        GraphicsImageFill(pixels, (size_t)iw * ih, wuffs_base__frame_config__background_color(&fc));
    }
    if (wuffs_base__pixel_buffer__set_from_slice(&pb, &ic.pixcfg, wuffs_base__make_slice_u8(pixels, size)).repr ||
        wuffs_base__image_decoder__decode_frame(dec, &pb, &src, WUFFS_BASE__PIXEL_BLEND__SRC,
                                                wuffs_base__make_slice_u8(work, (size_t)wl), NULL).repr) {
        goto done;
    }
    out->width = iw;
    out->height = ih;
    out->rgba = pixels;
    pixels = NULL;
    ok = true;
done:
    free(work);
    free(pixels);
    free(dec);
    return ok;
}

static bool
GraphicsImageDecode(str data, bitmap *out)
{
    const uint8_t *d = (const uint8_t *)data.ptr;
    size_t n = data.len;
    bool ok;

    if (!n) {
        return false;
    }
    if (GraphicsImageIsCgbi(d, n)) {
        bool alpha;
        size_t pn;
        uint8_t *png = GraphicsImageCgbiToPng(d, n, &pn, &alpha);

        if (!png) {
            return false;
        }
        ok = GraphicsImageDecodeWuffs(png, pn, out);
        free(png);
        if (ok) {
            GraphicsImageCgbiFix(out->rgba, (size_t)out->width * out->height, alpha);
        }
        return ok;
    }
    ok = GraphicsImageDecodeWuffs(d, n, out);
    if (!ok && n >= 4 && d[0] == 0xFF && d[1] == 0xD8 && !(d[n - 2] == 0xFF && d[n - 1] == 0xD9)) {
        uint8_t *fixed = malloc(n + 2);

        if (!fixed) {
            return false;
        }
        memcpy(fixed, d, n);
        fixed[n] = 0xFF;
        fixed[n + 1] = 0xD9;
        ok = GraphicsImageDecodeWuffs(fixed, n + 2, out);
        free(fixed);
    }
    return ok;
}

static void
GraphicsBitmapFree(bitmap *b)
{
    free(b->rgba);
    b->rgba = NULL;
}

static bool
GraphicsZlibHeader(const uint8_t *p)
{
    return ((uint32_t)p[0] << 8 | p[1]) % 31 == 0 && !(p[1] & 0x20);
}

static graphics_inflate
GraphicsInflate(const uint8_t *src, size_t len, bool closed, uint8_t *dst, size_t cap, size_t *produced,
                size_t *consumed)
{
    size_t size = sizeof__wuffs_zlib__decoder();
    wuffs_zlib__decoder *dec = calloc(1, size);
    wuffs_base__io_buffer in = wuffs_base__ptr_u8__reader((uint8_t *)src, len, closed);
    wuffs_base__io_buffer out = wuffs_base__ptr_u8__writer(dst, cap);
    uint8_t work[WUFFS_ZLIB__DECODER_WORKBUF_LEN_MAX_INCL_WORST_CASE + 1];
    graphics_inflate result = GRAPHICS_INFLATE_ERROR;
    wuffs_base__status st;

    if (!dec) {
        return GRAPHICS_INFLATE_ERROR;
    }
    if (!wuffs_zlib__decoder__initialize(dec, size, WUFFS_VERSION, WUFFS_INITIALIZE__ALREADY_ZEROED).repr) {
        st = wuffs_zlib__decoder__transform_io(dec, &out, &in, wuffs_base__make_slice_u8(work, sizeof work));
        result = !st.repr                                              ? GRAPHICS_INFLATE_DONE
                 : st.repr == wuffs_base__suspension__short_read  ? GRAPHICS_INFLATE_SHORT_READ
                 : st.repr == wuffs_base__suspension__short_write ? GRAPHICS_INFLATE_FULL
                                                                       : GRAPHICS_INFLATE_ERROR;
    }
    *produced = out.meta.wi;
    *consumed = in.meta.ri;
    free(dec);
    return result;
}

static bool
GraphicsPngSize(const uint8_t *data, size_t len, bool b64, uint32_t *w, uint32_t *h)
{
    uint8_t head[GRAPHICS_PNG_HEAD];
    const uint8_t *bytes = data;
    uint32_t pw, ph;

    if (b64) {
        if (len < 44 || SimdBase64Decode((const char *)data, 44, head) == SIZE_MAX) {
            return false;
        }
        bytes = head;
        len = sizeof head;
    }
    if (len < 24 || memcmp(bytes, "\x89PNG\r\n\x1a\n", 8) || memcmp(bytes + 12, "IHDR", 4)) {
        return false;
    }
    pw = GraphicsBe32(bytes + 16);
    ph = GraphicsBe32(bytes + 20);
    if (!pw || !ph || pw > IMAGE_MAX_DIMENSION || ph > IMAGE_MAX_DIMENSION) {
        return false;
    }
    *w = pw;
    *h = ph;
    return true;
}

static int
GraphicsInflatedPngProbe(const uint8_t *bytes, size_t len, bool whole, uint32_t *w, uint32_t *h)
{
    uint8_t head[GRAPHICS_PNG_HEAD];
    size_t produced, consumed;
    graphics_inflate r;

    if (len < 2) {
        return whole ? 0 : -1;
    }
    if (!GraphicsZlibHeader(bytes)) {
        return 0;
    }
    r = GraphicsInflate(bytes, len, whole, head, sizeof head, &produced, &consumed);
    if (produced < sizeof head || (r != GRAPHICS_INFLATE_FULL && r != GRAPHICS_INFLATE_DONE)) {
        return whole ? 0 : -1;
    }
    return GraphicsPngSize(head, sizeof head, false, w, h) ? 1 : 0;
}

static int
GraphicsImageProbe(const uint8_t *bytes, size_t len, bool whole, uint32_t *w, uint32_t *h)
{
    return GraphicsImageInfo((str){ (const char *)bytes, len }, whole, w, h);
}

static bool
GraphicsProbeB64Prefix(const uint8_t *data, size_t len, uint32_t *w, uint32_t *h, graphics_probe probe)
{
    size_t limit = 4096;

    for (;;) {
        bool whole = len <= limit;
        uint8_t *bytes;
        size_t n;
        int r;

        for (size_t i = 0; !whole && i < limit; i++) {
            whole = data[i] == ' ' || data[i] == '\n' || data[i] == '\r' || data[i] == '\t';
        }
        bytes = SimdBase64DecodeAlloc((str){ (const char *)data, whole ? len : limit }, &n);
        if (!bytes) {
            return false;
        }
        r = probe(bytes, n, whole, w, h);
        free(bytes);
        if (r != -1 || whole) {
            return r == 1;
        }
        limit = limit > SIZE_MAX / 16 ? SIZE_MAX : limit * 16;
    }
}

static bool
GraphicsEncodedSize(const uint8_t *data, size_t len, bool b64, uint32_t *w, uint32_t *h)
{
    if (!b64) {
        return GraphicsImageInfo((str){ (const char *)data, len }, true, w, h) == 1;
    }
    return GraphicsProbeB64Prefix(data, len, w, h, GraphicsImageProbe);
}

static bool
GraphicsInflatedPngSize(const uint8_t *data, size_t len, bool b64, uint32_t *w, uint32_t *h)
{
    if (!b64) {
        return GraphicsInflatedPngProbe(data, len, true, w, h) == 1;
    }
    return GraphicsProbeB64Prefix(data, len, w, h, GraphicsInflatedPngProbe);
}

static bool
GraphicsSixelHeader(str dcs, sixel_header *out)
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
                out->transparent = p2 == 1;
                out->body = i + 1;
                return true;
            }
        } else {
            return false;
        }
    }
    return false;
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

static inline uint32_t
GraphicsSixelPack(color c)
{
    return 255u << 24 | (uint32_t)c.r << 16 | (uint32_t)c.g << 8 | c.b;
}

static uint8_t
GraphicsSixelScale100(uint32_t v)
{
    return (uint8_t)((v < 100 ? v : 100) * 255 / 100);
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
    return (uint8_t)((v < 0 ? 0 : v > 1 ? 1 : v) * 255);
}

static color
GraphicsSixelHls(uint32_t h, uint32_t l, uint32_t s)
{
    float hf = (float)(h < 360 ? h : 360) / 360.0f;
    float lf = (float)(l < 100 ? l : 100) / 100.0f;
    float sf = (float)(s < 100 ? s : 100) / 100.0f;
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

static inline uint32_t
GraphicsSixelFill(sixel_params params, const color *pal)
{
    return params.transparent ? 0 : GraphicsSixelPack(pal[0]);
}

static bool
GraphicsSixelGrow(uint32_t **pix, uint32_t ow, uint32_t oh, uint32_t nw, uint32_t nh, uint32_t fill)
{
    uint32_t cw = ow < nw ? ow : nw;
    uint32_t ch = oh < nh ? oh : nh;
    uint32_t *next;

    if (nw == ow && nh == oh) {
        return true;
    }
    if (!nw || !nh) {
        return false;
    }
    next = malloc((size_t)nw * nh * sizeof *next);
    if (!next) {
        return false;
    }
    for (size_t i = 0; i < (size_t)nw * nh; i++) {
        next[i] = fill;
    }
    for (uint32_t r = 0; r < ch; r++) {
        memcpy(next + (size_t)r * nw, *pix + (size_t)r * ow, (size_t)cw * sizeof *next);
    }
    free(*pix);
    *pix = next;
    return true;
}

static inline __attribute__((always_inline)) int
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
        pix = malloc((size_t)w * h * sizeof *pix);
        if (!pix) {
            return -1;
        }
        for (size_t k = 0; k < (size_t)w * h; k++) {
            pix[k] = GraphicsSixelFill(params, pal);
        }
    }
    while (i < body.len) {
        uint8_t c = (uint8_t)body.ptr[i++];

        if (c >= 0x3F && c <= 0x7E) {
            uint8_t bits = c - 0x3F;
            uint32_t n = have_repeat ? repeat : 1;

            have_repeat = false;
            repeat = 1;
            if (bits || !params.transparent) {
                uint32_t packed, rows;

                if (y + 6 > h && h < params.max_h) {
                    uint32_t nh = h * 2 > y + 6 ? h * 2 : y + 6;

                    nh = nh < params.max_h ? nh : params.max_h;
                    if (paint && !GraphicsSixelGrow(&pix, w, h, w, nh, GraphicsSixelFill(params, pal))) {
                        goto fail;
                    }
                    h = nh;
                }
                if (!paint) {
                    uint32_t target = x + n < x ? UINT32_MAX : x + n;

                    target = target < params.max_w ? target : params.max_w;
                    while (w < target) {
                        w = w * 2 < params.max_w ? w * 2 : params.max_w;
                    }
                    x = x > target ? x : target;
                    max_x = max_x > x ? max_x : x;
                    max_y = max_y > y + 6 ? max_y : y + 6;
                    continue;
                }
                packed = GraphicsSixelPack(pal[color_i < 255 ? color_i : 255]);
                rows = h > y ? (h - y < 6 ? h - y : 6) : 0;
                for (uint32_t k = 0; k < n; k++) {
                    if (x >= params.max_w) {
                        break;
                    }
                    if (x >= w) {
                        uint32_t nw = w * 2 > x + 1 ? w * 2 : x + 1;

                        nw = nw < params.max_w ? nw : params.max_w;
                        if (!GraphicsSixelGrow(&pix, w, h, nw, h, GraphicsSixelFill(params, pal))) {
                            goto fail;
                        }
                        w = nw;
                    }
                    if (bits) {
                        size_t idx = (size_t)y * w + x;

                        for (uint32_t b = 0; b < rows; b++) {
                            if ((bits >> b) & 1) {
                                pix[idx] = packed;
                            }
                            idx += w;
                        }
                    }
                    x++;
                }
            } else {
                x = x + n < x ? UINT32_MAX : x + n;
            }
            max_x = max_x > x ? max_x : x;
            max_y = max_y > y + 6 ? max_y : y + 6;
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
                uint32_t nw = ph ? (ph < params.max_w ? ph : params.max_w) : w;
                uint32_t nh = pv ? (pv < params.max_h ? pv : params.max_h) : h;

                if (paint && !GraphicsSixelGrow(&pix, w, h, nw, nh, GraphicsSixelFill(params, pal))) {
                    goto fail;
                }
                w = nw;
                h = nh;
            }
            break;
        }
        case '#': {
            uint32_t pc = GraphicsSixelNum(body, &i);
            uint32_t top = params.registers ? params.registers - 1u : 0;

            color_i = (uint16_t)(pc < top ? pc : top);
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
                uint32_t nh = y + 6 < params.max_h ? y + 6 : params.max_h;

                if (paint && !GraphicsSixelGrow(&pix, w, h, w, nh, GraphicsSixelFill(params, pal))) {
                    goto fail;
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
    out->rgba = NULL;
    if (!paint) {
        return 0;
    }
    if (params.palette) {
        memcpy(params.palette, pal, sizeof pal);
    }
    out->rgba = malloc((size_t)out_w * out_h * 4);
    if (!out->rgba) {
        goto fail;
    }
    for (uint32_t row = 0; row < out_h; row++) {
        for (uint32_t col = 0; col < out_w; col++) {
            uint32_t src = row < h && col < w ? pix[(size_t)row * w + col] : 0;
            uint8_t *d = out->rgba + ((size_t)row * out_w + col) * 4;

            d[0] = (uint8_t)(src >> 16);
            d[1] = (uint8_t)(src >> 8);
            d[2] = (uint8_t)src;
            d[3] = (uint8_t)(src >> 24);
        }
    }
    free(pix);
    return 0;
fail:
    free(pix);
    return -1;
}

static int
GraphicsSixelDecode(str body, sixel_params params, bitmap *out)
{
    return GraphicsSixelWalk(true, body, params, out);
}

static bitmap
GraphicsSixelMeasure(str body, sixel_params params)
{
    bitmap b;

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

static bool
GraphicsKittyIsPrefix(str s)
{
    return s.len >= 3 && s.ptr[0] == 0x1b && s.ptr[1] == '_' && s.ptr[2] == 'G';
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

static uint32_t
GraphicsKittyNumberOr(const char *s, size_t n, uint32_t fallback)
{
    uint32_t v;

    return GraphicsKittyNumber(s, n, &v) ? v : fallback;
}

static bool
GraphicsKittyParse(str bytes, kitty_command *out)
{
    const char *s = bytes.ptr;
    size_t n = bytes.len, keys_len;
    const char *semi;
    kitty_command cmd = GraphicsKittyCommandDefault();

    if (n >= 3 && s[0] == 0x1b && s[1] == '_' && s[2] == 'G') {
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
        const char *v = pair + 2;
        size_t vn = len - 2;

        at += len + 1;
        if (len < 3 || pair[1] != '=') {
            continue;
        }
        switch (pair[0]) {
        case 'a':
            cmd.action = vn == 1 ? (uint8_t)v[0] : cmd.action;
            break;
        case 'f':
            cmd.format = GraphicsKittyNumberOr(v, vn, cmd.format);
            break;
        case 't':
            cmd.transmission = vn == 1 ? (uint8_t)v[0] : cmd.transmission;
            break;
        case 'o':
            cmd.compression = vn == 1 ? (uint8_t)v[0] : cmd.compression;
            break;
        case 'S':
            cmd.data_size = GraphicsKittyNumberOr(v, vn, 0);
            break;
        case 'i':
            cmd.id = GraphicsKittyNumberOr(v, vn, 0);
            break;
        case 'p':
            cmd.place_id = GraphicsKittyNumberOr(v, vn, 0);
            break;
        case 'm':
            cmd.more = vn == 1 && v[0] == '1';
            break;
        case 's':
            cmd.width = GraphicsKittyNumberOr(v, vn, 0);
            break;
        case 'v':
            cmd.height = GraphicsKittyNumberOr(v, vn, 0);
            break;
        case 'c':
            cmd.columns = GraphicsKittyNumberOr(v, vn, 0);
            break;
        case 'r':
            cmd.rows = GraphicsKittyNumberOr(v, vn, 0);
            break;
        case 'x':
            cmd.src_x = GraphicsKittyNumberOr(v, vn, 0);
            break;
        case 'y':
            cmd.src_y = GraphicsKittyNumberOr(v, vn, 0);
            break;
        case 'w':
            cmd.src_w = GraphicsKittyNumberOr(v, vn, 0);
            break;
        case 'h':
            cmd.src_h = GraphicsKittyNumberOr(v, vn, 0);
            break;
        case 'C':
            cmd.cursor_move = !(vn == 1 && v[0] == '1');
            break;
        case 'U':
            cmd.is_virtual = vn == 1 && v[0] == '1';
            break;
        case 'q':
            cmd.quiet = GraphicsKittyNumberOr(v, vn, 0);
            break;
        case 'd':
            cmd.delete_what = vn == 1 ? (uint8_t)v[0] : cmd.delete_what;
            break;
        default:
            break;
        }
    }
    *out = cmd;
    return true;
}

static void
GraphicsKittyPendingFree(kitty_pending *p)
{
    free(p->owned ? p->owned : p->data);
    p->data = NULL;
    p->owned = NULL;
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
    if (!size || size > KITTY_MAX_BYTES) {
        return false;
    }
    *out = size;
    return true;
}

static bool
GraphicsKittyInflate(uint8_t *raw, size_t len, const kitty_command *cmd, uint8_t **out, size_t *out_len)
{
    size_t size, produced, consumed;
    uint8_t *dst;

    if (!cmd->compression) {
        *out = raw;
        *out_len = len;
        return true;
    }
    if (!GraphicsKittyCompressionSize(cmd, &size) || len < 6 || len > KITTY_MAX_BYTES || !GraphicsZlibHeader(raw)) {
        free(raw);
        return false;
    }
    dst = malloc(size);
    if (!dst) {
        free(raw);
        return false;
    }
    if (GraphicsInflate(raw, len, true, dst, size, &produced, &consumed) != GRAPHICS_INFLATE_DONE ||
        produced != size || consumed != len) {
        free(raw);
        free(dst);
        return false;
    }
    free(raw);
    *out = dst;
    *out_len = size;
    return true;
}

static bool
GraphicsKittyDecodeLoaded(uint8_t *payload, size_t len, const kitty_command *cmd, bitmap *out)
{
    uint8_t *raw;
    size_t n, need;
    uint32_t w = cmd->width, h = cmd->height;

    if (!GraphicsKittyInflate(payload, len, cmd, &raw, &n)) {
        return false;
    }
    if (!n || n > KITTY_MAX_BYTES) {
        free(raw);
        return false;
    }
    if (GraphicsImageIsEncoded((str){ (const char *)raw, n }) || cmd->format == 100) {
        bool ok = GraphicsImageDecode((str){ (const char *)raw, n }, out);

        free(raw);
        return ok;
    }
    if ((cmd->format != 24 && cmd->format != 32) || !w || !h || w > GRAPHICS_KITTY_MAX_DIM ||
        h > GRAPHICS_KITTY_MAX_DIM || n < (size_t)w * h * (cmd->format / 8)) {
        free(raw);
        return false;
    }
    need = (size_t)w * h * 4;
    if (cmd->format == 24) {
        uint8_t *rgba = malloc(need);

        if (!rgba) {
            free(raw);
            return false;
        }
        for (size_t i = 0; i < (size_t)w * h; i++) {
            rgba[i * 4 + 0] = raw[i * 3 + 0];
            rgba[i * 4 + 1] = raw[i * 3 + 1];
            rgba[i * 4 + 2] = raw[i * 3 + 2];
            rgba[i * 4 + 3] = 255;
        }
        free(raw);
        raw = rgba;
    } else if (n != need) {
        uint8_t *rgba = malloc(need);

        if (!rgba) {
            free(raw);
            return false;
        }
        memcpy(rgba, raw, need);
        free(raw);
        raw = rgba;
    }
    *out = (bitmap){ w, h, raw };
    return true;
}

static bool
GraphicsKittyPath(str payload, char path[GRAPHICS_PATH_MAX])
{
    size_t n;
    uint8_t *raw = SimdBase64DecodeAlloc(payload, &n);
    str p;
    bool ok;

    if (!raw) {
        return false;
    }
    p = StrTrim((str){ (const char *)raw, n });
    ok = p.len && StrToCstr(p, path, GRAPHICS_PATH_MAX);
    free(raw);
    return ok;
}

static uint8_t *
GraphicsKittyLoadPayload(const kitty_command *cmd, size_t *len)
{
    char path[GRAPHICS_PATH_MAX];

    if (cmd->transmission == 'd') {
        return SimdBase64DecodeAlloc(cmd->payload, len);
    }
    if ((cmd->transmission != 'f' && cmd->transmission != 't') || !GraphicsKittyPath(cmd->payload, path)) {
        return NULL;
    }
    return cmd->transmission == 't' ? PlatformFileTakeTemp(path, GRAPHICS_KITTY_TEMP_MARK, KITTY_MAX_BYTES, len)
                                    : PlatformFileRead(path, KITTY_MAX_BYTES, len);
}

static bool
GraphicsKittyPathExists(str payload)
{
    char path[GRAPHICS_PATH_MAX];

    return GraphicsKittyPath(payload, path) && PlatformFileExists(path);
}


static int
GraphicsKittyDecode(kitty_command cmd, bitmap *out)
{
    uint8_t *raw;
    size_t n;

    if (!cmd.payload.len || !(raw = GraphicsKittyLoadPayload(&cmd, &n))) {
        return -1;
    }
    return GraphicsKittyDecodeLoaded(raw, n, &cmd, out) ? 0 : -1;
}

static bool
GraphicsKittyDecodePending(kitty_pending pend, uint32_t width, uint32_t height, bitmap *out)
{
    kitty_command cmd = GraphicsKittyCommandDefault();
    uint8_t *raw;
    size_t n;
    bool ok;

    if (pend.is_sixel) {
        ok = !GraphicsSixelDecode((str){ (const char *)pend.data, pend.data_len }, pend.sixel, out);
        GraphicsKittyPendingFree(&pend);
        return ok;
    }
    n = pend.data_len;
    if (pend.b64) {
        raw = SimdBase64DecodeAlloc((str){ (const char *)pend.data, pend.data_len }, &n);
        GraphicsKittyPendingFree(&pend);
    } else if (!pend.owned) {
        raw = pend.data;
    } else {
        raw = malloc(n ? n : 1);
        if (raw) {
            memcpy(raw, pend.data, n);
        }
        GraphicsKittyPendingFree(&pend);
    }
    if (!raw) {
        return false;
    }
    cmd.format = pend.format;
    cmd.width = width;
    cmd.height = height;
    cmd.compression = pend.compression;
    cmd.data_size = pend.data_size;
    return GraphicsKittyDecodeLoaded(raw, n, &cmd, out);
}

static void
GraphicsKittyJobRun(void *arg)
{
    kitty_job *job = arg;

    job->ok = GraphicsKittyDecodePending(job->pend, job->width, job->height, &job->result);
    __atomic_store_n(&job->done, true, __ATOMIC_RELEASE);
}

static bool
GraphicsKittySixelImage(str body, sixel_params params, kitty_image *out)
{
    memset(out, 0, sizeof *out);
    if (!params.palette) {
        bitmap size = GraphicsSixelMeasure(body, params);
        uint8_t *data = malloc(body.len ? body.len : 1);

        if (!data) {
            return false;
        }
        memcpy(data, body.ptr, body.len);
        out->width = size.width;
        out->height = size.height;
        out->has_pending = true;
        out->pending = (kitty_pending){ .data = data, .data_len = body.len, .is_sixel = true, .sixel = params };
        return true;
    }
    {
        bitmap b;

        if (GraphicsSixelDecode(body, params, &b)) {
            return false;
        }
        out->width = b.width;
        out->height = b.height;
        out->rgba = b.rgba;
    }
    return true;
}

static uint32_t
GraphicsKittyCellsFor(uint64_t pixels, uint32_t cell)
{
    uint64_t n = (pixels ? pixels - 1 : 0) / (cell ? cell : 1) + 1;

    return n > UINT32_MAX ? UINT32_MAX : (uint32_t)n;
}

static kitty_placement
GraphicsKittyPlacementOf(const kitty_command *cmd, kitty_cursor cursor, uint8_t which)
{
    return (kitty_placement){
        .image_id = cmd->id,
        .place_id = cmd->place_id,
        .col = cursor.col,
        .row = cursor.base + cursor.row,
        .columns = cmd->columns,
        .rows = cmd->rows,
        .src_x = cmd->src_x,
        .src_y = cmd->src_y,
        .src_w = cmd->src_w,
        .src_h = cmd->src_h,
        .screen = which,
        .span_rows = 1,
        .span_cols = 1,
    };
}

static kitty_rect
GraphicsKittyPlacementCrop(const kitty_placement *p, const kitty_image *img)
{
    uint32_t x = p->src_x < img->width ? p->src_x : img->width;
    uint32_t y = p->src_y < img->height ? p->src_y : img->height;
    uint32_t mw = img->width - x, mh = img->height - y;

    return (kitty_rect){
        x,
        y,
        !p->src_w ? mw : p->src_w < mw ? p->src_w : mw,
        !p->src_h ? mh : p->src_h < mh ? p->src_h : mh,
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
    pw = p->columns ? (uint64_t)p->columns * cell_w : src.w;
    ph = p->rows ? (uint64_t)p->rows * cell_h : src.h;
    if (p->columns && !p->rows) {
        unsigned __int128 v = (unsigned __int128)pw * src.h / src.w;

        ph = v > UINT64_MAX ? UINT64_MAX : (uint64_t)v;
        ph = ph ? ph : 1;
    }
    if (p->rows && !p->columns) {
        unsigned __int128 v = (unsigned __int128)ph * src.w / src.h;

        pw = v > UINT64_MAX ? UINT64_MAX : (uint64_t)v;
        pw = pw ? pw : 1;
    }
    *width = pw;
    *height = ph;
}

static void
GraphicsKittyPlacementSetSpan(kitty_placement *p, const kitty_image *img, uint32_t cell_w, uint32_t cell_h)
{
    uint64_t w, h;

    GraphicsKittyPlacementPixelSize(p, img, cell_w ? cell_w : 1, cell_h ? cell_h : 1, &w, &h);
    p->span_rows = GraphicsKittyCellsFor(h, cell_h);
    p->span_cols = GraphicsKittyCellsFor(w, cell_w);
}

static int64_t
GraphicsKittyPlacementEnd(const kitty_placement *p)
{
    return p->row + (p->rows > p->span_rows ? p->rows : p->span_rows);
}

static bool
GraphicsKittyPlacementVisible(const kitty_placement *p, int64_t base, uint16_t rows)
{
    return p->row < base + rows && GraphicsKittyPlacementEnd(p) > base;
}

static kitty_span
GraphicsKittyVirtualCells(const kitty_virtual *v, const kitty_image *img, uint32_t cell_w, uint32_t cell_h)
{
    uint32_t cw = cell_w ? cell_w : 1, ch = cell_h ? cell_h : 1;
    kitty_placement p = { .image_id = v->image_id, .place_id = v->place_id, .columns = v->columns, .rows = v->rows };
    uint64_t w, h;

    GraphicsKittyPlacementPixelSize(&p, img, cw, ch, &w, &h);
    return (kitty_span){ GraphicsKittyCellsFor(w, cw), GraphicsKittyCellsFor(h, ch) };
}

static bool
GraphicsKittyReserve(void **items, size_t *cap, size_t need, size_t size)
{
    size_t next = *cap;
    void *grown;

    if (need <= *cap) {
        return true;
    }
    while (next < need) {
        next = next + next / 2 + 8;
    }
    grown = realloc(*items, next * size);
    if (!grown) {
        return false;
    }
    *items = grown;
    *cap = next;
    return true;
}

static void
GraphicsKittyStoreInit(kitty_store *s)
{
    memset(s, 0, sizeof *s);
    s->pending = GraphicsKittyCommandDefault();
    s->next_id = 1;
    s->max_transfer = KITTY_MAX_BYTES;
    s->max_cache_bytes = KITTY_MAX_BYTES;
    s->next_serial = 1;
    s->min_end[0] = INT64_MAX;
    s->min_end[1] = INT64_MAX;
    s->cell_w = 1;
    s->cell_h = 1;
}

static void
GraphicsKittyStoreRelease(kitty_store *s, kitty_image *img)
{
    (void)s;
    free(img->rgba);
    img->rgba = NULL;
    if (img->has_pending) {
        GraphicsKittyPendingFree(&img->pending);
        img->has_pending = false;
    }
}

static void
GraphicsKittyStoreChunksFree(kitty_store *s)
{
    free(s->chunks);
    s->chunks = NULL;
    s->chunks_len = 0;
    s->chunks_cap = 0;
}

static void
GraphicsKittyStoreClear(kitty_store *s)
{
    for (size_t i = 0; i < s->images_len; i++) {
        GraphicsKittyStoreRelease(s, &s->images[i]);
    }
    s->images_len = 0;
    s->placements_len = 0;
    s->virtuals_len = 0;
    s->min_end[0] = INT64_MAX;
    s->min_end[1] = INT64_MAX;
    s->assembling = false;
    s->discarding = false;
    s->pending = GraphicsKittyCommandDefault();
    GraphicsKittyStoreChunksFree(s);
}

static void
GraphicsKittyStoreFree(kitty_store *s)
{
    for (size_t i = 0; i < s->jobs_len; i++) {
        kitty_job *job = s->jobs[i];

        PlatformThreadJoin(job->thread);
        if (job->ok) {
            GraphicsBitmapFree(&job->result);
        }
        free(job);
    }
    free(s->jobs);
    GraphicsKittyStoreClear(s);
    free(s->placements);
    free(s->virtuals);
    free(s->images);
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
GraphicsKittyStoreRemovePlacementAt(kitty_store *s, size_t i)
{
    memmove(s->placements + i, s->placements + i + 1, (s->placements_len - i - 1) * sizeof *s->placements);
    s->placements_len--;
}

static void
GraphicsKittyStoreRemoveVirtualAt(kitty_store *s, size_t i)
{
    memmove(s->virtuals + i, s->virtuals + i + 1, (s->virtuals_len - i - 1) * sizeof *s->virtuals);
    s->virtuals_len--;
}

static void
GraphicsKittyStoreRemoveImageAt(kitty_store *s, size_t i)
{
    GraphicsKittyStoreRelease(s, &s->images[i]);
    memmove(s->images + i, s->images + i + 1, (s->images_len - i - 1) * sizeof *s->images);
    s->images_len--;
}

static void
GraphicsKittyStoreRemoveVirtual(kitty_store *s, uint32_t id, uint32_t place_id)
{
    for (size_t i = s->virtuals_len; i-- > 0;) {
        if (s->virtuals[i].image_id == id && (!place_id || s->virtuals[i].place_id == place_id)) {
            GraphicsKittyStoreRemoveVirtualAt(s, i);
        }
    }
}

static void
GraphicsKittyStoreDropImagePlacements(kitty_store *s, uint32_t id)
{
    for (size_t i = s->placements_len; i-- > 0;) {
        if (s->placements[i].image_id == id) {
            GraphicsKittyStoreRemovePlacementAt(s, i);
        }
    }
    GraphicsKittyStoreRemoveVirtual(s, id, 0);
}

static void
GraphicsKittyStoreRemoveImage(kitty_store *s, uint32_t id)
{
    for (size_t i = s->images_len; i-- > 0;) {
        if (s->images[i].id == id) {
            GraphicsKittyStoreRemoveImageAt(s, i);
        }
    }
    GraphicsKittyStoreDropImagePlacements(s, id);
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
            GraphicsKittyStoreRemovePlacementAt(s, i);
        }
    }
    GraphicsKittyStoreGcUnplaced(s);
}

static bool
GraphicsKittyStoreVirtualFor(const kitty_store *s, uint32_t id, uint32_t place_id, kitty_virtual *out)
{
    for (size_t i = 0; i < s->virtuals_len; i++) {
        if (s->virtuals[i].image_id == id && (!place_id || s->virtuals[i].place_id == place_id)) {
            *out = s->virtuals[i];
            return true;
        }
    }
    return false;
}

static bool
GraphicsKittyStorePlaceVirtual(kitty_store *s, const kitty_command *cmd)
{
    kitty_virtual v = { cmd->id, cmd->place_id, cmd->columns, cmd->rows };
    kitty_image *img;

    for (size_t i = 0; i < s->virtuals_len; i++) {
        if (s->virtuals[i].image_id == cmd->id && s->virtuals[i].place_id == cmd->place_id) {
            s->virtuals[i] = v;
            s->dirty = true;
            return true;
        }
    }
    if (s->virtuals_len >= KITTY_MAX_PLACEMENTS) {
        GraphicsKittyStoreRemoveVirtualAt(s, 0);
    }
    if (!GraphicsKittyReserve((void **)&s->virtuals, &s->virtuals_cap, s->virtuals_len + 1, sizeof *s->virtuals)) {
        return false;
    }
    s->virtuals[s->virtuals_len++] = v;
    img = GraphicsKittyStoreFindMut(s, cmd->id);
    if (img) {
        img->placed = true;
    }
    GraphicsKittyStoreGcUnplaced(s);
    s->dirty = true;
    return true;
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
            GraphicsKittyStoreRemovePlacementAt(s, i);
            GraphicsKittyStoreFreeIfOrphan(s, p.image_id);
        } else {
            low = low < end ? low : end;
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

            GraphicsKittyStoreRemovePlacementAt(s, i);
            GraphicsKittyStoreFreeIfOrphan(s, id);
        } else {
            int64_t end = GraphicsKittyPlacementEnd(p);

            s->min_end[which] = s->min_end[which] < end ? s->min_end[which] : end;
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
        GraphicsKittyPlacementSetSpan(p, img, s->cell_w, s->cell_h);
        end = GraphicsKittyPlacementEnd(p);
        s->min_end[p->screen] = s->min_end[p->screen] < end ? s->min_end[p->screen] : end;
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

static bool
GraphicsKittyStoreHasPlacements(const kitty_store *s)
{
    return s->placements_len != 0;
}

static void
GraphicsKittyStoreSetCellSize(kitty_store *s, uint32_t cell_w, uint32_t cell_h)
{
    cell_w = cell_w ? cell_w : 1;
    cell_h = cell_h ? cell_h : 1;
    if (s->cell_w == cell_w && s->cell_h == cell_h) {
        return;
    }
    s->cell_w = cell_w;
    s->cell_h = cell_h;
    GraphicsKittyStorePlacementsChanged(s);
}

static kitty_span
GraphicsKittyStoreSpanOf(const kitty_store *s, uint64_t width, uint64_t height)
{
    return (kitty_span){ GraphicsKittyCellsFor(width, s->cell_w), GraphicsKittyCellsFor(height, s->cell_h) };
}

static size_t
GraphicsKittyImageBytes(const kitty_image *img)
{
    unsigned __int128 px = (unsigned __int128)img->width * img->height * 4;
    size_t rgba = px > SIZE_MAX ? SIZE_MAX : (size_t)px;
    size_t encoded = img->has_pending ? img->pending.data_len : img->rgba ? rgba : 0;
    size_t most = rgba > encoded ? rgba : encoded;

    return img->cache_cost > most ? img->cache_cost : most;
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
    if (bytes > s->max_cache_bytes) {
        return false;
    }
    for (;;) {
        const kitty_image *kept = GraphicsKittyStoreFind(s, protect);
        size_t old = kept ? GraphicsKittyImageBytes(kept) : 0;
        bool found = false;
        uint32_t victim = 0;

        if (GraphicsKittyStoreCacheBytes(s) - old <= s->max_cache_bytes - bytes &&
            (!inserting || s->images_len < GRAPHICS_KITTY_MAX_IMAGES)) {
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

static uint64_t
GraphicsKittyStoreNewSerial(kitty_store *s)
{
    return s->next_serial++;
}

static bool
GraphicsKittyStoreUpsertImage(kitty_store *s, kitty_image img)
{
    kitty_image cached = img;
    bool inserting;

    cached.cache_cost = GraphicsKittyImageBytes(&img);
    cached.serial = GraphicsKittyStoreNewSerial(s);
    inserting = !GraphicsKittyStoreFind(s, img.id);
    if (inserting && s->images_len < GRAPHICS_KITTY_MAX_IMAGES &&
        !GraphicsKittyReserve((void **)&s->images, &s->images_cap, s->images_len + 1, sizeof *s->images)) {
        return false;
    }
    if (!GraphicsKittyStoreMakeRoom(s, GraphicsKittyImageBytes(&img), img.id, inserting)) {
        return false;
    }
    for (size_t i = 0; i < s->images_len; i++) {
        if (s->images[i].id == img.id) {
            GraphicsKittyStoreRelease(s, &s->images[i]);
            s->images[i] = cached;
            GraphicsKittyStoreDropImagePlacements(s, img.id);
            return true;
        }
    }
    s->images[s->images_len++] = cached;
    return true;
}

static bool
GraphicsKittyStorePlace(kitty_store *s, const kitty_command *cmd, kitty_cursor cursor, uint8_t which)
{
    kitty_image *img = GraphicsKittyStoreFindMut(s, cmd->id);
    kitty_placement p;
    int64_t end;

    if (!img) {
        return false;
    }
    p = GraphicsKittyPlacementOf(cmd, cursor, which);
    GraphicsKittyPlacementSetSpan(&p, img, s->cell_w, s->cell_h);
    end = GraphicsKittyPlacementEnd(&p);
    if (cmd->place_id) {
        for (size_t i = 0; i < s->placements_len; i++) {
            if (s->placements[i].image_id == cmd->id && s->placements[i].place_id == cmd->place_id) {
                s->placements[i] = p;
                img->placed = true;
                s->min_end[which] = s->min_end[which] < end ? s->min_end[which] : end;
                return true;
            }
        }
    }
    if (s->placements_len >= KITTY_MAX_PLACEMENTS) {
        GraphicsKittyStoreRemovePlacementAt(s, 0);
        GraphicsKittyStoreGcUnplaced(s);
    }
    if (!GraphicsKittyReserve((void **)&s->placements, &s->placements_cap, s->placements_len + 1,
                              sizeof *s->placements)) {
        return false;
    }
    s->placements[s->placements_len++] = p;
    img = GraphicsKittyStoreFindMut(s, cmd->id);
    if (img) {
        img->placed = true;
    }
    s->min_end[which] = s->min_end[which] < end ? s->min_end[which] : end;
    return true;
}

static void
GraphicsKittyStoreReply(kitty_store *s, const kitty_command *cmd, const char *msg, bool is_error)
{
    int n;

    if (cmd->quiet >= 2 || (cmd->quiet == 1 && !is_error)) {
        return;
    }
    if (cmd->id && cmd->place_id) {
        n = snprintf(s->reply, sizeof s->reply, "\x1b_Gi=%u,p=%u;%s\x1b\\", cmd->id, cmd->place_id, msg);
    } else if (cmd->id) {
        n = snprintf(s->reply, sizeof s->reply, "\x1b_Gi=%u;%s\x1b\\", cmd->id, msg);
    } else {
        n = snprintf(s->reply, sizeof s->reply, "\x1b_G;%s\x1b\\", msg);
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

static bool
GraphicsKittyStoreLoad(kitty_store *s, const kitty_command *cmd, uint8_t *owned, size_t owned_len, kitty_image *out)
{
    kitty_pending pend = { 0 };
    bool b64 = cmd->transmission == 'd', sized = false;
    uint32_t w = cmd->width, h = cmd->height;
    size_t encoded_size, size;

    if (!cmd->payload.len || (cmd->compression && cmd->compression != 'z')) {
        free(owned);
        return false;
    }
    if (owned) {
        pend.data = (uint8_t *)cmd->payload.ptr;
        pend.data_len = cmd->payload.len;
        pend.owned = owned;
        pend.owned_len = owned_len;
    } else if (b64) {
        pend.data = s->chunks_len < s->chunks_cap ? realloc(s->chunks, s->chunks_len) : s->chunks;
        pend.data = pend.data ? pend.data : s->chunks;
        pend.data_len = s->chunks_len;
        s->chunks = NULL;
        s->chunks_len = 0;
        s->chunks_cap = 0;
    } else {
        pend.data = GraphicsKittyLoadPayload(cmd, &pend.data_len);
        if (!pend.data) {
            return false;
        }
    }
    pend.b64 = b64;
    pend.format = cmd->format;
    pend.compression = cmd->compression;
    encoded_size = pend.data_len;
    if (!b64) {
        GraphicsKittyStoreChunksFree(s);
    }
    if (cmd->compression) {
        if (!GraphicsKittyCompressionSize(cmd, &size)) {
            goto fail;
        }
        if (cmd->format != 24 && cmd->format != 32) {
            if (GraphicsInflatedPngSize(pend.data, pend.data_len, pend.b64, &w, &h)) {
                sized = true;
                pend.data_size = cmd->data_size;
            } else {
                uint8_t *compressed, *raw;
                size_t n, raw_len;

                if (b64) {
                    compressed = SimdBase64DecodeAlloc((str){ (const char *)pend.data, pend.data_len }, &n);
                } else if (!pend.owned) {
                    n = pend.data_len;
                    compressed = pend.data;
                    pend.data = NULL;
                } else {
                    n = pend.data_len;
                    compressed = malloc(n);
                    if (compressed) {
                        memcpy(compressed, pend.data, n);
                    }
                }
                if (!compressed || !GraphicsKittyInflate(compressed, n, cmd, &raw, &raw_len)) {
                    goto fail;
                }
                GraphicsKittyPendingFree(&pend);
                pend = (kitty_pending){ .data = raw, .data_len = raw_len, .format = cmd->format };
            }
        }
    }
    if (cmd->format == 24 || cmd->format == 32) {
        if (!pend.compression && !GraphicsPngSize(pend.data, pend.data_len, pend.b64, &w, &h) &&
            (!w || !h || w > GRAPHICS_KITTY_MAX_DIM || h > GRAPHICS_KITTY_MAX_DIM)) {
            goto fail;
        }
    } else if (!sized && !GraphicsPngSize(pend.data, pend.data_len, pend.b64, &w, &h) &&
               !GraphicsEncodedSize(pend.data, pend.data_len, pend.b64, &w, &h)) {
        goto fail;
    }
    *out = (kitty_image){
        .width = w,
        .height = h,
        .has_pending = true,
        .pending = pend,
        .cache_cost = encoded_size > pend.data_len ? encoded_size : pend.data_len,
    };
    return true;
fail:
    GraphicsKittyPendingFree(&pend);
    return false;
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
    kitty_placement p;
    kitty_span span;
    uint64_t w, h;
    uint32_t r, c;

    if (!cmd->cursor_move || !cols || !rows || !(img = GraphicsKittyStoreFind(s, cmd->id))) {
        return false;
    }
    p = GraphicsKittyPlacementOf(cmd, cursor, 0);
    GraphicsKittyPlacementPixelSize(&p, img, s->cell_w, s->cell_h, &w, &h);
    if (!w || !h) {
        return false;
    }
    span = GraphicsKittyStoreSpanOf(s, w, h);
    r = (uint32_t)cursor.row + (span.rows < UINT16_MAX ? span.rows : UINT16_MAX);
    c = (uint32_t)cursor.col + (span.cols < UINT16_MAX ? span.cols : UINT16_MAX);
    r = r < UINT16_MAX ? r : UINT16_MAX;
    c = c < UINT16_MAX ? c : UINT16_MAX;
    *out = cursor;
    out->row = (uint16_t)(r < rows - 1u ? r : rows - 1u);
    out->col = (uint16_t)(c < cols - 1u ? c : cols - 1u);
    return true;
}

static bool
GraphicsKittyStoreFinish(kitty_store *s, kitty_command cmd, uint8_t *owned, size_t owned_len, kitty_cursor cursor,
                         uint16_t cols, uint16_t rows, uint8_t which, kitty_cursor *moved)
{
    kitty_image img;
    kitty_command placed;
    uint32_t id;
    bool shown;

    if (!GraphicsKittyStoreLoad(s, &cmd, owned, owned_len, &img)) {
        GraphicsKittyStoreChunksFree(s);
        GraphicsKittyStoreFail(s, &cmd, "EINVAL:could not load image");
        return false;
    }
    id = cmd.id ? cmd.id : GraphicsKittyStoreTakeId(s);
    img.id = id;
    img.assigned = !cmd.id;
    if (!GraphicsKittyStoreUpsertImage(s, img)) {
        GraphicsKittyStoreRelease(s, &img);
        GraphicsKittyStoreFail(s, &cmd, "EINVAL:could not load image");
        return false;
    }
    placed = cmd;
    placed.id = id;
    s->dirty = true;
    shown = cmd.action != 'T'   ? true
            : cmd.is_virtual ? GraphicsKittyStorePlaceVirtual(s, &placed)
                             : GraphicsKittyStorePlace(s, &placed, cursor, which);
    if (!shown) {
        GraphicsKittyStoreFail(s, &placed, "ENOMEM:out of memory");
        return false;
    }
    GraphicsKittyStoreOk(s, &placed);
    if (cmd.action == 'T' && !cmd.is_virtual) {
        return GraphicsKittyStoreMovedCursor(s, &placed, cursor, cols, rows, moved);
    }
    return false;
}

static void
GraphicsKittyStoreRemovePlacement(kitty_store *s, uint32_t id, uint32_t place_id)
{
    for (size_t i = s->placements_len; i-- > 0;) {
        if (s->placements[i].image_id == id && (!place_id || s->placements[i].place_id == place_id)) {
            GraphicsKittyStoreRemovePlacementAt(s, i);
        }
    }
    GraphicsKittyStoreRemoveVirtual(s, id, place_id);
}

static void
GraphicsKittyStoreRemoveAtCursor(kitty_store *s, kitty_cursor cursor, uint8_t which)
{
    int64_t row = cursor.base + cursor.row;

    for (size_t i = s->placements_len; i-- > 0;) {
        const kitty_placement *p = &s->placements[i];
        uint32_t span = p->columns > p->span_cols ? p->columns : p->span_cols;

        if (p->screen == which && p->row <= row && row < GraphicsKittyPlacementEnd(p) && p->col <= cursor.col &&
            (int64_t)cursor.col < (int64_t)p->col + span) {
            GraphicsKittyStoreRemovePlacementAt(s, i);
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
        GraphicsKittyStoreRemovePlacementAt(s, i);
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
    uint32_t affected[KITTY_MAX_PLACEMENTS];
    size_t n = 0;
    bool free_data = cmd->delete_what >= 'A' && cmd->delete_what <= 'Z';
    uint8_t kind = free_data ? (uint8_t)(cmd->delete_what + ('a' - 'A')) : cmd->delete_what;

    s->assembling = false;
    s->discarding = false;
    s->pending = GraphicsKittyCommandDefault();
    GraphicsKittyStoreChunksFree(s);
    for (size_t i = 0; i < s->placements_len; i++) {
        bool seen = false;

        for (size_t k = 0; k < n && !seen; k++) {
            seen = affected[k] == s->placements[i].image_id;
        }
        if (!seen) {
            affected[n++] = s->placements[i].image_id;
        }
    }
    switch (kind) {
    case 'a':
        GraphicsKittyStoreDropVisible(s, which, cursor.base, rows);
        break;
    case 'i':
        GraphicsKittyStoreRemovePlacement(s, cmd->id, cmd->place_id);
        break;
    case 'p': {
        kitty_cursor point = cursor;

        if (!cmd->src_x || !cmd->src_y || cmd->src_x > cols || cmd->src_y > rows) {
            return;
        }
        point.col = (uint16_t)(cmd->src_x - 1);
        point.row = (uint16_t)(cmd->src_y - 1);
        GraphicsKittyStoreRemoveAtCursor(s, point, which);
        break;
    }
    case 'c':
        GraphicsKittyStoreRemoveAtCursor(s, cursor, which);
        break;
    default:
        return;
    }
    if (free_data) {
        for (size_t k = 0; k < n; k++) {
            if (!GraphicsKittyStoreHasPlacement(s, affected[k])) {
                GraphicsKittyStoreRemoveImage(s, affected[k]);
            }
        }
        if (kind == 'i' && !GraphicsKittyStoreHasPlacement(s, cmd->id)) {
            GraphicsKittyStoreRemoveImage(s, cmd->id);
        }
    }
    GraphicsKittyStoreGcUnplaced(s);
    if (s->placements_len == placements_before && s->virtuals_len == virtuals_before &&
        s->images_len == images_before) {
        return;
    }
    GraphicsKittyStorePlacementsChanged(s);
}

static bool
GraphicsKittyStoreApply(kitty_store *s, str bytes, kitty_cursor cursor, uint16_t cols, uint16_t rows, uint8_t which,
                        const kitty_donor *donor, kitty_cursor *moved)
{
    kitty_command cmd, done;

    if (!GraphicsKittyParse(bytes, &cmd)) {
        return false;
    }
    if (cmd.action == 'q') {
        GraphicsKittyStoreQuery(s, &cmd);
        return false;
    }
    if (cmd.action == 'd') {
        GraphicsKittyStoreDelete(s, &cmd, cursor, which, cols, rows);
        return false;
    }
    if (cmd.action == 'p') {
        if (!GraphicsKittyStoreFind(s, cmd.id)) {
            GraphicsKittyStoreFail(s, &cmd, "ENOENT:image not found");
            return false;
        }
        if (cmd.is_virtual) {
            if (GraphicsKittyStorePlaceVirtual(s, &cmd)) {
                GraphicsKittyStoreOk(s, &cmd);
            } else {
                GraphicsKittyStoreFail(s, &cmd, "ENOMEM:out of memory");
            }
            return false;
        }
        if (!GraphicsKittyStorePlace(s, &cmd, cursor, which)) {
            GraphicsKittyStoreFail(s, &cmd, "ENOMEM:out of memory");
            return false;
        }
        GraphicsKittyStoreOk(s, &cmd);
        s->dirty = true;
        return GraphicsKittyStoreMovedCursor(s, &cmd, cursor, cols, rows, moved);
    }
    if (cmd.action == 'f' || cmd.action == 'a' || cmd.action == 'c') {
        return false;
    }
    if (cmd.action != 't' && cmd.action != 'T' && cmd.action != 0) {
        return false;
    }
    if (cmd.transmission != 'd' && cmd.transmission != 'f' && cmd.transmission != 't') {
        return false;
    }
    if (s->discarding) {
        if (!cmd.more) {
            s->discarding = false;
        }
        return false;
    }
    if (!s->assembling) {
        s->pending = cmd;
        s->chunks_len = 0;
    }
    if (cmd.payload.len > (s->max_transfer > s->chunks_len ? s->max_transfer - s->chunks_len : 0)) {
        GraphicsKittyStoreFail(s, &s->pending, "EINVAL:transfer too large");
        s->assembling = false;
        s->discarding = cmd.more;
        GraphicsKittyStoreChunksFree(s);
        s->pending = GraphicsKittyCommandDefault();
        return false;
    }
    if (donor && !s->assembling && !cmd.more && cmd.transmission == 'd' && cmd.payload.len) {
        size_t at = (size_t)((uintptr_t)cmd.payload.ptr - (uintptr_t)bytes.ptr);

        if (at <= bytes.len && cmd.payload.len <= bytes.len - at) {
            size_t buf_len;
            uint8_t *buf = donor->take(donor->ctx, &buf_len);

            if (buf) {
                done = cmd;
                done.payload = (str){ (const char *)buf + donor->off + at, cmd.payload.len };
                return GraphicsKittyStoreFinish(s, done, buf, buf_len, cursor, cols, rows, which, moved);
            }
        }
    }
    if (!GraphicsKittyReserve((void **)&s->chunks, &s->chunks_cap, s->chunks_len + cmd.payload.len, 1)) {
        s->assembling = false;
        s->discarding = cmd.more;
        s->chunks_len = 0;
        s->pending = GraphicsKittyCommandDefault();
        return false;
    }
    memcpy(s->chunks + s->chunks_len, cmd.payload.ptr, cmd.payload.len);
    s->chunks_len += cmd.payload.len;
    if (cmd.more) {
        s->assembling = true;
        return false;
    }
    s->assembling = false;
    done = s->pending;
    done.more = false;
    done.payload = (str){ (const char *)s->chunks, s->chunks_len };
    if (cmd.id) {
        done.id = cmd.id;
    }
    if (cmd.action != 0 && cmd.action != 't') {
        done.action = cmd.action;
    }
    return GraphicsKittyStoreFinish(s, done, NULL, 0, cursor, cols, rows, which, moved);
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

static bool
GraphicsKittyStoreInstall(kitty_store *s, uint32_t id, uint64_t serial, bool ok, bitmap bmp)
{
    const kitty_image *img = GraphicsKittyStoreFind(s, id);
    bool current = img && img->serial == serial;
    kitty_image *now;
    size_t cost;

    if (!ok) {
        if (!current) {
            return false;
        }
        GraphicsKittyStoreRemoveImage(s, id);
        return true;
    }
    if (!current) {
        GraphicsBitmapFree(&bmp);
        return false;
    }
    cost = (size_t)bmp.width * bmp.height * 4;
    cost = img->cache_cost > cost ? img->cache_cost : cost;
    if (!GraphicsKittyStoreMakeRoom(s, cost, id, false)) {
        GraphicsBitmapFree(&bmp);
        GraphicsKittyStoreRemoveImage(s, id);
        return true;
    }
    now = GraphicsKittyStoreFindMut(s, id);
    if (!now) {
        GraphicsBitmapFree(&bmp);
        return true;
    }
    now->rgba = bmp.rgba;
    now->cache_cost = cost;
    now->width = bmp.width;
    now->height = bmp.height;
    now->serial = GraphicsKittyStoreNewSerial(s);
    s->dirty = true;
    return true;
}

static kitty_job *
GraphicsKittyJobStart(uint32_t id, uint64_t serial, kitty_pending pend, uint32_t width, uint32_t height)
{
    kitty_job *job = calloc(1, sizeof *job);

    if (!job) {
        return NULL;
    }
    job->id = id;
    job->serial = serial;
    job->pend = pend;
    job->width = width;
    job->height = height;
    job->thread = PlatformThreadStart(GraphicsKittyJobRun, job);
    if (!job->thread) {
        free(job);
        return NULL;
    }
    return job;
}

static void
GraphicsKittyStoreDecodeVisible(kitty_store *s, uint8_t which, int64_t base, uint16_t rows)
{
    uint32_t ids[2 * KITTY_MAX_PLACEMENTS];
    size_t n = 0;
    bool installed = false;

    for (size_t i = 0; i < s->virtuals_len + s->placements_len; i++) {
        bool virt = i < s->virtuals_len;
        const kitty_placement *p = virt ? NULL : &s->placements[i - s->virtuals_len];
        uint32_t id = virt ? s->virtuals[i].image_id : p->image_id;
        const kitty_image *img;
        bool seen = false;

        if (!virt && p->screen != which) {
            continue;
        }
        img = GraphicsKittyStoreFind(s, id);
        if (!img || !img->has_pending || (!virt && !GraphicsKittyPlacementVisible(p, base, rows))) {
            continue;
        }
        for (size_t k = 0; k < n && !seen; k++) {
            seen = ids[k] == id;
        }
        if (!seen) {
            ids[n++] = id;
        }
    }
    for (size_t k = 0; k < n; k++) {
        kitty_image *img = GraphicsKittyStoreFindMut(s, ids[k]);
        kitty_pending pend;
        bitmap bmp = { 0 };
        bool ok;

        if (!img || !img->has_pending) {
            continue;
        }
        pend = img->pending;
        if (s->async_decode && s->jobs_len < GRAPHICS_KITTY_MAX_JOBS) {
            kitty_job *job = GraphicsKittyJobStart(ids[k], img->serial, pend, img->width, img->height);

            if (job) {
                img->has_pending = false;
                if (!GraphicsKittyReserve((void **)&s->jobs, &s->jobs_cap, s->jobs_len + 1, sizeof *s->jobs)) {
                    PlatformThreadJoin(job->thread);
                    installed = GraphicsKittyStoreInstall(s, job->id, job->serial, job->ok, job->result) || installed;
                    free(job);
                    continue;
                }
                s->jobs[s->jobs_len++] = job;
                continue;
            }
        } else if (s->async_decode) {
            continue;
        }
        img->has_pending = false;
        ok = GraphicsKittyDecodePending(pend, img->width, img->height, &bmp);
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

    for (size_t i = 0; i < s->jobs_len;) {
        kitty_job *job = s->jobs[i];

        if (!__atomic_load_n(&job->done, __ATOMIC_ACQUIRE)) {
            i++;
            continue;
        }
        PlatformThreadJoin(job->thread);
        s->jobs[i] = s->jobs[--s->jobs_len];
        collected = true;
        installed = GraphicsKittyStoreInstall(s, job->id, job->serial, job->ok, job->result) || installed;
        free(job);
    }
    if (installed) {
        GraphicsKittyStorePlacementsChanged(s);
    }
    return collected;
}

static bool
GraphicsKittyStoreFinishDecodes(kitty_store *s)
{
    for (size_t i = 0; i < s->jobs_len; i++) {
        while (!__atomic_load_n(&s->jobs[i]->done, __ATOMIC_ACQUIRE)) {
            PlatformThreadYield();
        }
    }
    return GraphicsKittyStoreCollectDecoded(s);
}

static bool
GraphicsKittyStorePlaceImage(kitty_store *s, kitty_image img, kitty_cursor cursor, uint8_t which)
{
    kitty_command cmd = GraphicsKittyCommandDefault();

    img.id = GraphicsKittyStoreTakeId(s);
    img.assigned = true;
    if (!GraphicsKittyStoreUpsertImage(s, img)) {
        GraphicsKittyStoreRelease(s, &img);
        return false;
    }
    s->dirty = true;
    cmd.id = img.id;
    cmd.cursor_move = false;
    return GraphicsKittyStorePlace(s, &cmd, cursor, which);
}
