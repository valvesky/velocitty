#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>

#define CHECK(cond) TestCheck((cond) != 0, #cond, __LINE__)

static void TestCheck(int ok, const char *what, int line);

static int test_passed;
static int test_failed;

/* How much an arena can hold: tests lower it to have them run out. */
static size_t test_arena_reserve = (size_t)64 << 30;

#define main             VelocittyMain
#include "../src/allocators.h"
static const size_t test_default_reserve = ARENA_RESERVE;
#undef ARENA_RESERVE
#define ARENA_RESERVE test_arena_reserve
#include "../src/main.c"
#undef main

#include "unicode_breaks.c"

static void
TestCheck(int ok, const char *what, int line)
{
    if (ok) {
        test_passed++;
        return;
    }
    test_failed++;
    fprintf(stderr, "FAIL tests/run.c:%d: %s\n", line, what);
}

/* Let arenas hold no more than size, and forget the spare ones. */
static void
TestArenaReserve(size_t size)
{
    arena spare;

    while (ArenaTakeSpare(&spare)) {
        PlatformMemoryRelease(spare.base, spare.size);
    }
    test_arena_reserve = size;
}

#if defined(_WIN32)
static bool
TestArenaSized(size_t size)
{
    return size == test_arena_reserve || size == TAB_RESERVE || size == TYPE_RESERVE || size == WINDOW_RESERVE;
}
#endif

/* The arenas there are, or on Linux a number that grows with them. */
static size_t
TestArenasOpen(void)
{
#if defined(_WIN32)
    MEMORY_BASIC_INFORMATION m;
    const void *base = NULL;
    size_t n = 0, size = 0;

    TestArenaReserve(test_arena_reserve);
    for (uint8_t *at = NULL; VirtualQuery(at, &m, sizeof m); at = (uint8_t *)m.BaseAddress + m.RegionSize) {
        if (m.State == MEM_FREE || m.AllocationBase != base) {
            n += TestArenaSized(size);
            size = 0;
        }
        if (m.State != MEM_FREE) {
            base = m.AllocationBase;
            size += m.RegionSize;
        }
    }
    return n + TestArenaSized(size);
#else
    static size_t first;
    size_t pages = 0, grown;
    FILE *file;

    TestArenaReserve(test_arena_reserve);
    file = fopen("/proc/self/statm", "r");
    if (!file || fscanf(file, "%zu", &pages) != 1) {
        pages = 0;
    }
    if (file) {
        fclose(file);
    }
    first = first ? first : pages;
    grown = pages > first ? (pages - first) * (size_t)sysconf(_SC_PAGESIZE) : 0;
    return (grown + ((size_t)4 << 30)) / ((size_t)8 << 30);
#endif
}

static arena
TestArenaOf(const void *data, size_t n)
{
    arena a = { 0 };

    memcpy(ArenaPush(&a, n), data, n);
    return a;
}

static uint8_t *
TestUnb64Str(str s, size_t *n)
{
    uint8_t *out = malloc(s.len / 4 * 3 + 3);

    *n = SimdBase64DecodeText(s, out);
    if (*n == SIZE_MAX) {
        free(out);
        return NULL;
    }
    return out;
}

static void
TestUnicodeWidths(void)
{
    CHECK(UnicodeEastAsianCellWidth('A') == 1);
    CHECK(UnicodeEastAsianCellWidth(0x5B57) == 2);
    CHECK(UnicodeEastAsianIsEmoji(0x1F600));
    CHECK(UnicodeEastAsianCellWidth(0x1F600) == 2);
    CHECK(UnicodeEastAsianCellWidth(0x20000) == 2);
    CHECK(!UnicodeEastAsianIsEmoji(0x5B57));
    CHECK(UnicodeEastAsianCellWidth(0x00A1) == 1);
    CHECK(UnicodeEastAsianCellWidth(0x1F000) == 1);
    CHECK(!UnicodeEastAsianIsEmoji(0x1F000));
    CHECK(UnicodeEastAsianCellWidth(0x1B150) == 2);
    CHECK(!UnicodeEastAsianIsEmoji(0x1B150));
}

static void
TestUnicodeTableWidths(void)
{
    uint32_t bad = 0;

    for (uint32_t cp = 0; cp < 0x110000; cp++) {
        grapheme_props p = UnicodeGraphemeProps(cp);

        if (p.width != 0 && p.width != UnicodeEastAsianCellWidth(cp)) {
            if (!bad) {
                fprintf(stderr, "U+%04X: table %d cellWidth %d\n", cp, p.width, UnicodeEastAsianCellWidth(cp));
            }
            bad++;
        }
    }
    CHECK(bad == 0);
}

static void
TestUnicodeGraphemeClasses(void)
{
    CHECK(UnicodeGraphemeProps('a').klass == GRAPHEME_OTHER);
    CHECK(UnicodeGraphemeProps('a').width == 1);
    CHECK(UnicodeGraphemeProps(0x0301).width == 0);
    CHECK(UnicodeGraphemeProps(0x200D).width == 0);
    CHECK(UnicodeGraphemeProps(0x200D).klass == GRAPHEME_ZWJ);
    CHECK(UnicodeGraphemeProps(0xFE0F).width == 0);
    CHECK(UnicodeGraphemeProps(0x1F3FB).width == 2);
    CHECK(UnicodeGraphemeProps(0x1F1FA).klass == GRAPHEME_REGIONAL_INDICATOR);
    CHECK(UnicodeGraphemeProps(0x1F600).klass == GRAPHEME_EXT_PICT);
    CHECK(UnicodeGraphemeProps(0x1F600).width == 2);
    CHECK(UnicodeGraphemeProps(0x1100).klass == GRAPHEME_L);
    CHECK(UnicodeGraphemeProps(0x1161).width == 0);
    CHECK(UnicodeGraphemeProps(0xAC00).klass == GRAPHEME_LV);
    CHECK(UnicodeGraphemeProps(0x2764).vs_base);
    CHECK(!UnicodeGraphemeProps('a').vs_base);
    CHECK(UnicodeGraphemeProps(0x00AD).width == 1);
    CHECK(UnicodeGraphemeProps(0x1FFFFF).klass == GRAPHEME_OTHER);
    CHECK(UnicodeGraphemeAlwaysBreaks(GRAPHEME_OTHER, GRAPHEME_OTHER));
    CHECK(!UnicodeGraphemeAlwaysBreaks(GRAPHEME_PREPEND, GRAPHEME_OTHER));
    CHECK(!UnicodeGraphemeAlwaysBreaks(GRAPHEME_REGIONAL_INDICATOR, GRAPHEME_REGIONAL_INDICATOR));
    CHECK(!UnicodeGraphemeAlwaysBreaks(GRAPHEME_ZWJ, GRAPHEME_EXT_PICT));
}

static void
TestUnicodeGraphemeBreakTest(void)
{
    size_t n = sizeof unicode_break_tests / sizeof *unicode_break_tests;
    size_t cases = 0;
    size_t wrong = 0;
    size_t i = 0;

    while (i < n) {
        grapheme_state s = { 0 };
        grapheme_class prev = GRAPHEME_CONTROL;
        size_t at = 0;

        for (; unicode_break_tests[i]; i++, at++) {
            uint32_t v = unicode_break_tests[i];
            grapheme_class c = (grapheme_class)UnicodeGraphemeProps(v & 0x1FFFFF).klass;

            if (at) {
                bool got = UnicodeGraphemeBreaks(s, prev, c);

                if (got != ((v & 0x80000000u) != 0)) {
                    if (!wrong) {
                        fprintf(stderr, "case %zu index %zu U+%04X: want break=%d\n", cases, at, v & 0x1FFFFF, !got);
                    }
                    wrong++;
                }
                if (UnicodeGraphemeAlwaysBreaks(prev, c) && !got) {
                    wrong++;
                }
                if (got) {
                    s = (grapheme_state){ 0 };
                }
            }
            s = UnicodeGraphemeAdvance(s, c);
            prev = c;
        }
        i++;
        cases++;
    }
    CHECK(cases == 853);
    CHECK(wrong == 0);
}

static void
TestUnicodeUtf8(void)
{
    static const struct {
        const char *bytes;
        bool        ok;
        uint32_t    cp;
    } cases[] = {
        { "\xc3\xa9", true, 0xE9 },          { "\xe6\x97\xa6", true, 0x65E6 },
        { "\xf0\x9f\x98\x80", true, 0x1F600 }, { "\xc0\x80", false, 0 },
        { "\xed\xa0\x80", false, 0 },        { "\xf4\x90\x80\x80", false, 0 },
        { "\xe6\x97\x41", false, 0 },
    };
    uint32_t out[16];
    utf8_run r;
    str s;

    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        uint32_t cp = 0;
        bool ok = SimdUtf8DecodeSeq((str){ cases[i].bytes, strlen(cases[i].bytes) }, &cp);

        CHECK(ok == cases[i].ok);
        CHECK(!ok || cp == cases[i].cp);
    }

    s = STR("a\xc3\xa9\xf0\x9f\x98\x80\xc0z\n");
    r = SimdUtf8DecodeRun(UTF8_PRINTABLE, s, out, 16);
    CHECK(r.done && r.read == 9 && r.written == 3);
    CHECK(out[0] == 'a' && out[1] == 0xE9 && out[2] == 0x1F600);
    r = SimdUtf8DecodeRun(UTF8_NON_ASCII, (str){ s.ptr + 1, s.len - 1 }, out, 16);
    CHECK(r.done && r.read == 8 && r.written == 2);
    r = SimdUtf8DecodeRun(UTF8_PRINTABLE, s, out, 2);
    CHECK(!r.done && r.read == 3 && r.written == 2);
}

static void
TestUnicodeScans(void)
{
    text_scan t = SimdScanText(STR("ab\tc\x1b[m"), STR("\x1b\n"));

    CHECK(t.stop == 4 && t.plain == 2);
    t = SimdScanText(STR("plain"), STR("\x1b"));
    CHECK(t.stop == 5 && t.plain == 5);
    CHECK(SimdSkipToLowerThan(STR("abc\x01"), 0x20) == 3);
    CHECK(SimdSkipToGreaterThan(STR("abc\xff"), 0x7E) == 3);
    CHECK(SimdSkipEqualEither(STR("abc;d"), ';', ':') == 3);
    CHECK(SimdSkipOutRange(STR("123x"), '0', '9') == 3);
    CHECK(UnicodeUriIsByte('%') && UnicodeUriIsByte('z') && !UnicodeUriIsByte(' ') && !UnicodeUriIsByte(0));
}


static uint64_t test_rng = 0x5eed07f8;

static uint32_t
TestRandom(uint32_t below)
{
    test_rng ^= test_rng << 13;
    test_rng ^= test_rng >> 7;
    test_rng ^= test_rng << 17;
    return (uint32_t)(test_rng % below);
}

static void
TestUnicodeTables(void)
{
    uint32_t bad = 0;

    for (uint32_t cp = 0; cp < 0x40000; cp++) {
        bool wide = UnicodeInRanges(cp, unicode_wide, sizeof unicode_wide / sizeof *unicode_wide);
        bool emoji = UnicodeInRanges(cp, unicode_emoji, sizeof unicode_emoji / sizeof *unicode_emoji);

        bad += UnicodeEastAsianIsEmoji(cp) != emoji;
        bad += UnicodeEastAsianCellWidth(cp) != (wide || emoji ? 2 : 1);
    }
    CHECK(bad == 0);
    for (int a = 0; a < 32; a++) {
        for (int b = 0; b < 32; b++) {
            bool all = true;

            for (int bits = 0; bits < 16; bits++) {
                grapheme_state s = { bits & 1, (bits >> 1) & 1, (bits >> 2) & 1, (bits >> 3) & 1 };

                all = all && UnicodeGraphemeBreaks(s, (grapheme_class)a, (grapheme_class)b);
            }
            bad += UnicodeGraphemeAlwaysBreaks((grapheme_class)a, (grapheme_class)b) != all;
        }
    }
    CHECK(bad == 0);
}

static utf8_run
TestUtf8DecodeRunScalar(utf8_mode mode, str src, uint32_t *dst, size_t dst_len)
{
    size_t i = 0;
    size_t n = 0;
    uint32_t cp;

    for (;;) {
        if (i >= src.len || SimdUtf8EndsRun(mode, (uint8_t)src.ptr[i])) {
            return (utf8_run){ i, n, true };
        }
        if (n == dst_len) {
            return (utf8_run){ i, n, false };
        }
        if (mode == UTF8_PRINTABLE && (uint8_t)src.ptr[i] < 0x80) {
            dst[n++] = (uint8_t)src.ptr[i++];
        } else if (SimdUtf8DecodeStep(src, &i, &cp)) {
            dst[n++] = cp;
        }
    }
}

static size_t
TestWalkRuns(utf8_mode mode, bool simd, str src, size_t cap, uint32_t *out)
{
    uint32_t buf[512];
    size_t off = 0;
    size_t n = 0;

    while (off < src.len) {
        str rest = { src.ptr + off, src.len - off };
        utf8_run r = simd ? SimdUtf8DecodeRun(mode, rest, buf, cap) : TestUtf8DecodeRunScalar(mode, rest, buf, cap);
        uint8_t b;

        memcpy(out + n, buf, r.written * sizeof *buf);
        n += r.written;
        off += r.read;
        if (!r.done || off >= src.len) {
            continue;
        }
        b = (uint8_t)src.ptr[off];
        if (SimdUtf8EndsRun(mode, b)) {
            out[n++] = 0xFFFF0000u | b;
            off++;
            continue;
        }
        CHECK(mode == UTF8_PRINTABLE && simd);
        while (off < src.len && (uint8_t)src.ptr[off] >= 0x20 && (uint8_t)src.ptr[off] < 0x7F) {
            out[n++] = (uint8_t)src.ptr[off++];
        }
    }
    return n;
}

static bool
TestSameRuns(str src, size_t cap)
{
    static uint32_t a[1024];
    static uint32_t b[1024];

    for (int mode = UTF8_NON_ASCII; mode <= UTF8_PRINTABLE; mode++) {
        size_t na = TestWalkRuns((utf8_mode)mode, true, src, cap, a);
        size_t nb = TestWalkRuns((utf8_mode)mode, false, src, cap, b);

        if (na != nb || memcmp(a, b, na * sizeof *a)) {
            return false;
        }
    }
    return true;
}

static void
TestSimdUtf8Random(void)
{
    static const char *const pieces[] = {
        "\xe6\x97\xa6", "\xe6\xb5\xb7", "\xef\xbc\x9a", "\xc3\xa9", "\xc2\x80", "\xdf\xbf",
        "\xf0\x9f\x98\x80", "\xf4\x8f\xbf\xbf", "\xe0\xa0\x80", "\xef\xbf\xbf", "\xed\x9f\xbf", "\xee\x80\x80",
        "a", " ", "~", "Zq",
        "\xc0\x80", "\xc1\xbf", "\xe0\x80\x80", "\xe0\x9f\xbf", "\xed\xa0\x80", "\xed\xbf\xbf",
        "\xf0\x80\x80\x80", "\xf4\x90\x80\x80", "\xf8", "\xff", "\x80", "\xbf", "\xe6\x97", "\xe6\x41\x42",
        "\xc3", "\xe6", "\xf0\x9f", "\n", "\x7f", "\x1b",
    };
    const uint32_t count = sizeof pieces / sizeof *pieces;
    const uint32_t first_bad = 16;
    char src[400];
    int wrong = 0;

    for (int iter = 0; iter < 20000; iter++) {
        uint32_t mode = TestRandom(8);
        uint32_t target = TestRandom(sizeof src - 8);
        size_t len = 0;
        size_t start;
        size_t cap;

        while (len < target) {
            const char *piece;
            char raw[4];
            size_t plen = 0;

            switch (mode) {
            case 0: piece = pieces[0]; break;
            case 1: piece = pieces[TestRandom(3)]; break;
            case 2: piece = pieces[3 + TestRandom(3)]; break;
            case 3: piece = pieces[TestRandom(12)]; break;
            case 4: piece = pieces[TestRandom(first_bad)]; break;
            case 5: piece = TestRandom(3) == 0 ? pieces[12 + TestRandom(4)] : pieces[3 + TestRandom(3)]; break;
            case 6: piece = pieces[TestRandom(count)]; break;
            default:
                plen = TestRandom(4) + 1;
                for (size_t j = 0; j < plen; j++) {
                    raw[j] = (char)(TestRandom(256) | (TestRandom(2) ? 0x80 : 0));
                }
                piece = NULL;
                break;
            }
            if (piece) {
                plen = strlen(piece);
            }
            if (len + plen > sizeof src) {
                break;
            }
            memcpy(src + len, piece ? piece : raw, plen);
            len += plen;
            if (mode < 6 && TestRandom(64) == 0 && len < sizeof src) {
                src[len++] = pieces[first_bad + TestRandom(count - first_bad)][0];
            }
        }
        start = TestRandom((uint32_t)(len + 1 < 70 ? len + 1 : 70));
        cap = TestRandom(4) == 0 ? 1 + TestRandom(80) : 512;
        wrong += !TestSameRuns((str){ src + start, len - start }, cap);
    }
    CHECK(wrong == 0);
}

static void
TestSimdUtf8Flips(void)
{
    static const char text[] =
        "旦海司有幼雞讀松鼻種比門真目怪少：扒裝虎怕您跑綠蝶黃，位香法士錯乙音造活羽詞坡村目園尺"
        "ÀÁÂÃÄÅÆÇÈÉÊË ÌÍÎÏÐÑÒÓÔÕÖØ ŒŠÙÚÛÜÝŸÞßàá ‘’“”😀😛😇 —–§¶ ū̀n̂o᷵H̨a̠b̡͓̐ plain ASCII text, long enough for a block!";
    char buf[sizeof text];
    const size_t len = sizeof text - 1;
    int wrong = 0;

    for (size_t cut = 0; cut <= len; cut++) {
        for (size_t flip = 0; flip < len; flip++) {
            if (flip % 7 != cut % 7) {
                continue;
            }
            memcpy(buf, text, len);
            buf[flip] ^= 0x40;
            wrong += !TestSameRuns((str){ buf, cut }, 512);
        }
    }
    CHECK(wrong == 0);
}

static void
TestSimdScanRandom(void)
{
    char buf[200];
    int wrong = 0;

    for (int iter = 0; iter < 2000; iter++) {
        uint32_t n = TestRandom(sizeof buf);
        uint32_t stop = 0;
        uint32_t plain;
        text_scan got;
        str s = { buf, n };

        for (uint32_t i = 0; i < n; i++) {
            switch (TestRandom(10)) {
            case 0: buf[i] = 0x0A; break;
            case 1: buf[i] = 0x1B; break;
            case 2: buf[i] = 0x09; break;
            case 3: buf[i] = (char)0xC3; break;
            case 4: buf[i] = 0x7F; break;
            default: buf[i] = (char)(0x20 + TestRandom(0x5F)); break;
            }
        }
        while (stop < n && buf[stop] != 0x0A && buf[stop] != 0x1B) {
            stop++;
        }
        plain = 0;
        while (plain < n && (uint8_t)buf[plain] >= 0x20 && (uint8_t)buf[plain] <= 0x7E) {
            plain++;
        }
        got = SimdScanText(s, STR("\n\x1b"));
        wrong += got.stop != stop || got.plain != (plain < stop ? plain : stop);
        wrong += SimdSkipOutRange(s, 0x20, 0x7E) != plain;
        wrong += SimdSkipEqualEither(s, 0x0A, 0x1B) != stop;
        for (uint32_t i = 0; i <= n; i++) {
            if (i == n || (uint8_t)buf[i] < 0x20) {
                wrong += SimdSkipToLowerThan(s, 0x20) != i;
                break;
            }
        }
        for (uint32_t i = 0; i <= n; i++) {
            if (i == n || (uint8_t)buf[i] > 0x7E) {
                wrong += SimdSkipToGreaterThan(s, 0x7E) != i;
                break;
            }
        }
    }
    CHECK(wrong == 0);
}


static str
TestCsiBuild(char *out, const char *head, const char *rep, int n, const char *tail)
{
    size_t len = 0;

    len += (size_t)sprintf(out + len, "%s", head);
    for (int i = 0; i < n; i++) {
        len += (size_t)sprintf(out + len, "%s", rep);
    }
    len += (size_t)sprintf(out + len, "%s", tail);
    return (str){ out, len };
}

static bool
TestCsiSubsAre(const csi_seq *s, csi_param p, const uint32_t *want, size_t n)
{
    size_t len;
    const uint32_t *got = CsiSeqSubs(s, p, &len);

    return len == n && (!n || !memcmp(got, want, n * sizeof *want));
}

static void
TestCsiLimits(void)
{
    static const uint32_t eight[] = { 2, 3, 4, 5, 6, 7, 8, 9 };
    static const uint32_t three[] = { 3 };
    char buf[1024];
    csi_bufs b;
    csi_seq s;
    csi_scanned r;
    str long_head;
    size_t long_len;
    bool all = true;

    s = CsiParse(TestCsiBuild(buf, "\x1b[", "1;", CSI_MAX_PARAMS + 4, "2m"), &b);
    CHECK(s.params_len == CSI_MAX_PARAMS);
    s = CsiParse(TestCsiBuild(buf, "\x1b[", "1:2:3:4:5:6:7:8:9;", 15, "1:2:3:4:5:6:7:8:9m"), &b);
    CHECK(s.subs_len == 128);
    for (size_t i = 0; i < s.params_len; i++) {
        all = all && TestCsiSubsAre(&s, s.params[i], eight, 8);
    }
    CHECK(all);

    s = CsiParse(TestCsiBuild(buf, "\x1b[", "1;", CSI_MAX_PARAMS - 1, "4;7;9:5:6;31m"), &b);
    CHECK(s.params_len == CSI_MAX_PARAMS);
    CHECK(s.params[CSI_MAX_PARAMS - 1].value == 4);
    CHECK(s.params[CSI_MAX_PARAMS - 1].sub_len == 0);
    CHECK(s.subs_len == 0);
    s = CsiParse(TestCsiBuild(buf, "\x1b[", "1;", CSI_MAX_PARAMS - 1, "4:3;58:2::1:2:3m"), &b);
    CHECK(s.params[CSI_MAX_PARAMS - 1].value == 4);
    CHECK(TestCsiSubsAre(&s, s.params[CSI_MAX_PARAMS - 1], three, 1));

    long_head = TestCsiBuild(buf, "\x1b[", "1;", CSI_MAX_PARAMS + 3, "");
    long_len = long_head.len;
    strcpy(buf + long_len, "$xtext");
    r = CsiScan((str){ buf, long_len + 6 }, &b);
    CHECK(r.len == long_len + 2);
    CHECK(r.seq.final == 'x');
    CHECK(r.seq.private_bytes == '$');
    CHECK(r.seq.params_len == CSI_MAX_PARAMS);
    strcpy(buf + long_len, "\x01m");
    r = CsiScan((str){ buf, long_len + 2 }, &b);
    CHECK(r.len == long_len + 2);
    CHECK(r.seq.final == 0);
    strcpy(buf + long_len, "7:8");
    CHECK(CsiScan((str){ buf, long_len + 3 }, &b).len == 0);
}

static void
TestCsiParse(void)
{
    static const uint32_t kitty[] = { 38, 2, 1, 2, 3, 48, 2, 4, 5, 6, 1, 3, 4, 58, 2, 7, 8, 9 };
    static const uint32_t rgb[] = { 2, 30, 60, 90 };
    static const uint32_t three[] = { 3 };
    csi_bufs b;
    csi_seq s;
    csi_scanned r;
    bool same = true;

    s = CsiParse(STR("\x1b[38;2;1;2;3;48;2;4;5;6;1;3;4:3;58;2;7;8;9m"), &b);
    CHECK(s.params_len == 18);
    for (size_t i = 0; i < 18 && i < s.params_len; i++) {
        same = same && s.params[i].value == kitty[i];
    }
    CHECK(same);
    CHECK(TestCsiSubsAre(&s, s.params[12], three, 1));

    s = CsiParse(STR("\x1b[1;3H"), &b);
    CHECK(s.final == 'H' && s.private_bytes == 0 && s.params_len == 2);
    CHECK(CsiSeqValue(&s, 0) == 1 && CsiSeqValue(&s, 1) == 3 && CsiSeqValue(&s, 2) == 0);

    s = CsiParse(STR("\x1b[?1049h"), &b);
    CHECK(s.final == 'h' && s.private_bytes == '?' && s.params_len == 1 && CsiSeqValue(&s, 0) == 1049);
    CHECK(CsiParse(STR("\x1b[?25$p"), &b).private_bytes == 0x243F);
    CHECK(CsiParse(STR("\x1b[?25$p"), &b).private_bytes == CSI_PRIVATES2('?', '$'));
    CHECK(CsiPrivates("?$") == CSI_PRIVATES2('?', '$'));
    CHECK(CsiParse(STR("\x1b[4 q"), &b).private_bytes == ' ');

    s = CsiParse(STR("\x1b[1;38:2:30:60:90;4:3m"), &b);
    CHECK(s.params_len == 3 && CsiSeqValue(&s, 1) == 38);
    CHECK(TestCsiSubsAre(&s, s.params[1], rgb, 4));
    CHECK(TestCsiSubsAre(&s, s.params[2], three, 1));
    CHECK(TestCsiSubsAre(&s, s.params[0], NULL, 0));
    CHECK(CsiParse(STR("\x1b[4:1:2:3:4:5:6:7:8:9:10m"), &b).params[0].sub_len == 8);

    CHECK(CsiParse(STR("\x1b[2\x01J"), &b).final == 0);
    CHECK(CsiParse(STR("\x1b["), &b).final == 0);
    CHECK(CsiParse(STR("\x1b[m"), &b).params_len == 0);
    CHECK(CsiParse(STR("\x1b[;m"), &b).params_len == 2);

    r = CsiScan(STR("\x1b[1;31mtext"), &b);
    CHECK(r.len == 7 && r.seq.final == 'm' && CsiSeqValue(&r.seq, 1) == 31);
    CHECK(CsiScan(STR("\x1b[1;3"), &b).len == 0);
    r = CsiScan(STR("\x1b[2\x01Jx"), &b);
    CHECK(r.len == 5 && r.seq.final == 0);
}

static void
TestCsiHelpers(void)
{
    csi_region r;
    csi_param p[2] = { { 0, 0, 0 }, { 7, 0, 0 } };

    CHECK(CsiRegionOf(0, 0, 24, &r) && r.top == 1 && r.bottom == 24 && CsiRegionFull(r, 24));
    CHECK(CsiRegionOf(5, 10, 24, &r) && r.top == 5 && r.bottom == 10 && !CsiRegionFull(r, 24));
    CHECK(!CsiRegionOf(10, 5, 24, &r));
    CHECK(!CsiRegionOf(1, 25, 24, &r));
    CHECK(CsiParam(p, 2, 0, 9) == 9 && CsiParam(p, 2, 1, 9) == 7 && CsiParam(p, 2, 2, 9) == 9);
    CHECK(NumSat16(70000) == 65535 && NumSat16(12) == 12);
}


static void
TestGridWrite(grid *g, uint16_t row, uint16_t col, uint32_t cp)
{
    style st = { .fg = g->pen.fg, .bg = g->pen.bg, .attrs = g->pen.attrs };
    style_id id = GridStylesIntern(g->styles, st);

    GridNoteWrite(g, row, (uint16_t)(col + 1));
    *GridCellPtr(g, row, col) = (cell){ cp, id };
}

/* The arena its lines are in is kept right before them. */
static void
TestGridNew(grid *g, uint16_t cols, uint16_t rows, uint32_t scrollback, styles *s, uint8_t slot)
{
    arena memory = { 0 };
    arena *kept = ArenaPush(&memory, sizeof *kept);

    memset(g, 0, sizeof *g);
    GridPlaceInMemory((grid_params){ .cols = cols, .rows = rows, .scrollback = scrollback, .styles = s, .slot = slot }, g, &memory);
    *kept = memory;
    CHECK((uint8_t *)kept == g->lines[0].base - ARENA_COMMIT);
}

static void
TestGridDel(grid *g)
{
    arena memory = *(arena *)(g->lines[0].base - ARENA_COMMIT);

    ArenaRelease(&memory);
}

static bool
TestCursorIs(cursor c, uint16_t row, uint16_t col)
{
    return c.row == row && c.col == col;
}

/* GridWrapLogical a cell at a time, into rows of cols cells. */
static uint32_t
TestWrapCells(cell *out, uint8_t *wraps, uint16_t cols, cell blank, const cell *in, size_t len, grid_anchor *as, size_t na)
{
    uint32_t row = 0;
    uint16_t col = 0;

    for (size_t i = 0; i < (size_t)cols * (len + 1); i++) {
        out[i] = blank;
    }
    for (size_t i = 0; i < len; i++) {
        bool wide = i + 1 < len && !in[i + 1].codepoint;
        uint16_t width = wide && cols >= 2 ? 2 : 1;

        if (in[i].codepoint && col + width > cols) {
            wraps[row++] = true;
            col = 0;
        }
        for (size_t k = 0; k < na; k++) {
            size_t d = (size_t)as[k].offset - i;

            if (!as[k].mapped && d < (in[i].codepoint && wide ? 2 : 1)) {
                as[k].mapped = true;
                as[k].mapped_row = row;
                as[k].mapped_col = (uint16_t)(in[i].codepoint ? col + MIN(d, width - 1u) : MIN(col, cols - 1u));
            }
        }
        if (in[i].codepoint) {
            out[(size_t)row * cols + col++] = in[i];
            if (width == 2) {
                out[(size_t)row * cols + col++] = in[++i];
            }
        }
    }
    for (size_t k = 0; k < na; k++) {
        if (!as[k].mapped) {
            as[k].mapped_row = row;
            as[k].mapped_col = (uint16_t)MIN(col, cols - 1u);
        }
    }
    wraps[row++] = false;
    return row;
}

static void
TestGridWrap(void)
{
    static cell in[64], want[64 * 65];
    uint8_t wraps[65];

    for (int step = 0; step < 3000; step++) {
        arena memory = { 0 };
        grid_reflow o = { .cells = &memory, .cols = (uint16_t)(1 + TestRandom(20)), .blank = { ' ', 7 } };
        size_t len = TestRandom(64), na = TestRandom(4);
        grid_anchor got[4], as[4];
        uint32_t rows;
        bool ok;

        for (size_t i = 0; i < len; i++) {
            in[i] = (cell){ TestRandom(5) ? 'a' + TestRandom(26) : 0, TestRandom(3) };
        }
        for (size_t k = 0; k < na; k++) {
            as[k] = got[k] = (grid_anchor){ .offset = TestRandom((uint32_t)len + 1) };
        }
        rows = TestWrapCells(want, wraps, o.cols, o.blank, in, len, as, na);
        GridWrapLogical(&o, in, len, got, na);
        ok = o.rows == rows && !memcmp(memory.base, want, (size_t)rows * o.cols * sizeof *want) && !memcmp(o.wraps.base, wraps, rows);
        for (size_t k = 0; k < na; k++) {
            ok = ok && got[k].mapped && got[k].mapped_row == as[k].mapped_row && got[k].mapped_col == as[k].mapped_col;
        }
        CHECK(ok);
        ArenaRelease(&memory);
        ArenaRelease(&o.wraps);
    }
}

static void
TestGridReflow(void)
{
    arena memory = { 0 };
    styles *s = GridStylesPlaceInMemory(&memory);
    grid g;
    int64_t old_view;
    uint32_t oldest;

    TestGridNew(&g, 4, 2, 8, s, 0);
    TestGridWrite(&g, 0, 0, 'A');
    TestGridWrite(&g, 0, 1, 'B');
    CHECK(GridCellAt(&g, 0, 0).codepoint == 'A');
    GridResize(&g, 6, 3, true, NULL, 0);
    CHECK(GridCellAt(&g, 0, 0).codepoint == 'A' && GridCellAt(&g, 0, 1).codepoint == 'B');
    TestGridDel(&g);

    TestGridNew(&g, 4, 4, 8, s, 0);
    for (uint16_t r = 0; r < 4; r++) {
        TestGridWrite(&g, r, 0, 'A' + r);
    }
    g.cursor = (cursor){ 3, 2 };
    GridSaveCursor(&g);
    GridHistoryScrollUp(&g, 1);
    g.cursor.row = 3;
    g.saved.cursor.row = 2;
    g.scroll = 1;
    old_view = (int64_t)g.base - g.scroll;
    GridResize(&g, 4, 2, true, NULL, 0);
    CHECK(g.used - 2 == 3);
    CHECK(g.cursor.row == 1 && g.saved.cursor.row == 0);
    CHECK((int64_t)g.base - g.scroll == old_view);
    oldest = (g.head + g.cap - (g.used - 2)) % g.cap;
    CHECK(g.cells[g.starts[oldest]].codepoint == 'A');
    TestGridDel(&g);

    TestGridNew(&g, 4, 4, 8, s, 0);
    TestGridWrite(&g, 0, 0, 'a');
    TestGridWrite(&g, 0, 1, 'b');
    TestGridWrite(&g, 0, 2, 0x754C);
    TestGridWrite(&g, 0, 3, 0);
    g.cursor = (cursor){ 0, 3 };
    g.wrap_pending = true;
    GridSaveCursor(&g);
    GridResize(&g, 3, 4, true, NULL, 0);
    CHECK(TestCursorIs(g.cursor, 1, 2) && TestCursorIs(g.saved.cursor, 1, 2));
    CHECK(!g.wrap_pending && !g.saved.wrap_pending);
    TestGridDel(&g);

    TestGridNew(&g, 4, 1, 4, s, 0);
    TestGridWrite(&g, 0, 0, 'a');
    TestGridWrite(&g, 0, 1, 'b');
    TestGridWrite(&g, 0, 2, 'c');
    g.cursor.col = 3;
    GridResize(&g, 3, 1, true, NULL, 0);
    CHECK(TestCursorIs(g.cursor, 0, 2) && g.wrap_pending);
    TestGridDel(&g);

    TestGridNew(&g, 4, 2, 4, s, 0);
    g.saved.cursor = (cursor){ 0, 2 };
    g.cursor.row = 1;
    TestGridWrite(&g, 1, 0, 'Y');
    GridResize(&g, 5, 2, true, NULL, 0);
    CHECK(TestCursorIs(g.saved.cursor, 0, 2) && GridCellAt(&g, 1, 0).codepoint == 'Y');
    TestGridDel(&g);
    ArenaRelease(&memory);
}

static void
TestGridKeepTopOnGrow(void)
{
    arena memory = { 0 };
    styles *s = GridStylesPlaceInMemory(&memory);
    grid g;

    for (int keep = 0; keep < 2; keep++) {
        TestGridNew(&g, 4, 3, 16, s, 0);
        g.keep_top_on_grow = keep;
        for (uint32_t line = 0; line < 6; line++) {
            if (line >= 3) {
                GridHistoryScrollUp(&g, 1);
            }
            TestGridWrite(&g, (uint16_t)(line < 3 ? line : 2), 0, 'a' + line);
        }
        g.cursor = (cursor){ 2, 1 };
        CHECK(GridCellAt(&g, 0, 0).codepoint == 'd');
        GridResize(&g, 5, 5, true, NULL, 0);
        if (keep) {
            CHECK(GridCellAt(&g, 0, 0).codepoint == 'd' && GridCellAt(&g, 2, 0).codepoint == 'f');
            CHECK(GridCellAt(&g, 3, 0).codepoint == ' ' && g.cursor.row == 2);
        } else {
            CHECK(GridCellAt(&g, 0, 0).codepoint == 'b' && GridCellAt(&g, 4, 0).codepoint == 'f');
            CHECK(g.cursor.row == 4);
        }
        TestGridDel(&g);
    }
    ArenaRelease(&memory);
}

static bool
TestGridRegionScrolls(uint32_t cap)
{
    enum { COLS = 5, ROWS = 7 };
    arena memory = { 0 };
    styles *s = GridStylesPlaceInMemory(&memory);
    grid g;
    uint32_t model[ROWS], before[ROWS];
    bool wrapped[ROWS], before_wrap[ROWS];
    uint32_t next = 'A';
    bool ok = true;

    TestGridNew(&g, COLS, ROWS, cap, s, 0);
    if (cap > ROWS) {
        GridHistoryScrollUp(&g, 9);
    } else {
        g.head = 3;
    }
    for (int r = 0; r < ROWS; r++) {
        model[r] = next++;
        wrapped[r] = r % 2 == 0;
    }
    for (int step = 0; step < 500 && ok; step++) {
        uint16_t top, bottom, n, count;

        for (int r = 0; r < ROWS; r++) {
            if (model[r] != ' ' && step != 0) {
                continue;
            }
            if (model[r] == ' ') {
                model[r] = next;
                wrapped[r] = TestRandom(2);
                next = next == 'z' ? 'A' : next + 1;
            }
            for (int c = 0; c < COLS; c++) {
                TestGridWrite(&g, (uint16_t)r, (uint16_t)c, model[r]);
            }
            GridSetRowWrap(&g, (uint16_t)r, wrapped[r]);
        }
        top = (uint16_t)TestRandom(ROWS);
        bottom = (uint16_t)(top + TestRandom(ROWS - top));
        n = (uint16_t)(1 + TestRandom(bottom - top + 2));
        count = n < bottom - top + 1 ? n : (uint16_t)(bottom - top + 1);
        memcpy(before, model, sizeof model);
        memcpy(before_wrap, wrapped, sizeof wrapped);
        if (TestRandom(2)) {
            GridScrollUp(&g, top, bottom, n);
            for (int r = top; r <= bottom; r++) {
                int src = r + count;

                model[r] = src <= bottom ? before[src] : ' ';
                wrapped[r] = src <= bottom ? before_wrap[src] : false;
            }
        } else {
            GridScrollDown(&g, top, bottom, n);
            for (int r = top; r <= bottom; r++) {
                model[r] = r >= top + count ? before[r - count] : ' ';
                wrapped[r] = r >= top + count ? before_wrap[r - count] : false;
            }
        }
        for (int r = 0; r < ROWS; r++) {
            const cell *row = GridRowConst(&g, (uint16_t)r);

            for (int c = 0; c < COLS; c++) {
                ok = ok && row[c].codepoint == model[r];
            }
            ok = ok && (g.wraps[GridLineIndex(&g, (uint32_t)r)] != 0) == wrapped[r];
        }
    }
    TestGridDel(&g);
    ArenaRelease(&memory);
    return ok;
}

static void
TestGridCells(void)
{
    cell a[19], b[19];
    cell v = { 'q', 0xDEADBEEF };
    bool same = true;

    CHECK(TestGridRegionScrolls(12));
    CHECK(TestGridRegionScrolls(7));
    for (size_t n = 0; n < 19; n++) {
        for (size_t i = 0; i < 19; i++) {
            a[i] = b[i] = (cell){ ' ', 0 };
        }
        for (size_t i = 0; i < n; i++) {
            a[i] = v;
        }
        GridFillCells(b, n, v);
        same = same && !memcmp(a, b, sizeof a);
    }
    CHECK(same);
    CHECK(sizeof(cell) == 8 && sizeof(style) == 16);
}

static void
TestGridStyles(void)
{
    static uint32_t want[2][8 * 6];
    arena memory = { 0 };
    styles *s = GridStylesPlaceInMemory(&memory);
    grid g, alt;
    grid *grids[2] = { &g, &alt };
    uint32_t serial = 1;
    uint32_t compactions = 0;
    bool ok = true;
    style def = GridStyleDefault();

    s->limit = 64;
    TestGridNew(&g, 8, 4, 6, s, 0);
    TestGridNew(&alt, 8, 4, 4, s, 1);
    memset(want, 0, sizeof want);
    for (int iter = 0; iter < 5000 && ok; iter++) {
        uint32_t which = TestRandom(2);
        grid *gr = grids[which];
        size_t ncells = (size_t)gr->width * gr->cap;
        size_t k = TestRandom((uint32_t)ncells);
        uint32_t c = TestRandom(4) == 0 ? 1 + TestRandom(serial) : serial;
        style st = { .bg = vga_palette[0] };
        uint32_t gen = s->gen;

        serial++;
        memcpy(&st.fg, &c, 4);
        gr->cells[k] = (cell){ 'x', GridStylesIntern(s, st) };
        if (s->gen != gen) {
            compactions++;
        }
        want[which][k] = c;
        ok = ok && s->list_len <= s->limit;
        for (int w = 0; w < 2; w++) {
            for (size_t i = 0; i < (size_t)grids[w]->width * grids[w]->cap; i++) {
                style got = GridStylesOf(s, grids[w]->cells[i]);
                uint32_t fg;

                memcpy(&fg, &got.fg, 4);
                ok = ok && (want[w][i] ? fg == want[w][i] : GridStyleEqual(got, def));
            }
        }
    }
    CHECK(ok);
    CHECK(compactions > 10);
    CHECK(s->limit <= 256);
    TestGridDel(&g);
    TestGridDel(&alt);
    ArenaRelease(&memory);

    s = GridStylesPlaceInMemory(&memory);
    s->limit = 16;
    TestGridNew(&g, 10, 10, 10, s, 0);
    for (uint32_t i = 0; i < 100; i++) {
        style st = { 0 };
        uint32_t c = i + 1;

        memcpy(&st.fg, &c, 4);
        g.cells[i] = (cell){ 'x', GridStylesIntern(s, st) };
    }
    ok = true;
    for (uint32_t i = 0; i < 100; i++) {
        style got = GridStylesOf(s, g.cells[i]);
        uint32_t fg;

        memcpy(&fg, &got.fg, 4);
        ok = ok && fg == i + 1;
    }
    CHECK(ok);
    CHECK(s->limit >= 101);
    TestGridDel(&g);
    ArenaRelease(&memory);
}

static void
TestGridClusters(void)
{
    static const uint32_t ab[] = { 'a', 0x301 };
    static const uint32_t bc[] = { 'b', 0x302 };
    static const uint32_t cd[] = { 'c', 0x303 };
    static const uint32_t q[] = { 'q' };
    arena memory = { 0 };
    styles *s = GridStylesPlaceInMemory(&memory);
    grid g;
    uint32_t x, y, z, gen, one;
    const uint32_t *text;
    size_t len;

    TestGridNew(&g, 4, 2, 3, s, 0);
    x = GridStylesInternCluster(s, ab, 2);
    y = GridStylesInternCluster(s, bc, 2);
    z = GridStylesInternCluster(s, cd, 2);
    CHECK(x == GridStylesInternCluster(s, ab, 2));
    CHECK(x >= CLUSTER_BASE && y != x && z != y);
    g.cells[1].codepoint = y;
    g.cells[6].codepoint = z;
    gen = s->gen;
    GridStylesCompactClusters(s);
    CHECK(s->gen != gen);
    CHECK(s->clusters.spans_len == 2);
    text = GridStylesText(s, g.cells[1], &one, &len);
    CHECK(len == 2 && !memcmp(text, bc, sizeof bc));
    text = GridStylesText(s, g.cells[6], &one, &len);
    CHECK(len == 2 && !memcmp(text, cd, sizeof cd));
    CHECK(GridStylesBase(s, g.cells[6]) == 'c');
    CHECK(g.cells[6].codepoint == GridStylesInternCluster(s, cd, 2));
    CHECK(GridStylesInternCluster(s, ab, 2) == CLUSTER_BASE + 2);
    CHECK(GridStylesInternCluster(s, q, 1) == 'q');
    TestGridDel(&g);
    ArenaRelease(&memory);
}

static void
TestGridSchemes(void)
{
    color_scheme cs;
    color c;

    GridColorSchemeDefault(&cs);
    CHECK(GridColorSchemeDark(&cs));
    c = GridColorSchemeColor(&cs, 196);
    CHECK(c.r == 255 && c.g == 0 && c.b == 0);
    c = GridColorSchemeColor(&cs, 244);
    CHECK(c.r == 128 && c.g == 128 && c.b == 128);
    CHECK(GridGrownLimit(16, 8, 1000) == 16 && GridGrownLimit(16, 9, 1000) == 32 && GridGrownLimit(16, 9, 20) == 20);
    {
        style st = { .fg = { 1, 2, 3, 4 }, .bg = { 5, 6, 7, 8 }, .ul = { 9, 10, 11 } };
        uint64_t lo, hi;

        st.attrs = GridAttrsWithUnderline(ATTR_BOLD | ATTR_LINK | ATTR_BG_EXPLICIT, UNDERLINE_CURLY);
        GridStyleSetImage(&st, 0xABCDEF);
        GridStyleKey(st, &lo, &hi);
        CHECK(GridStyleEqual(GridStyleFromKey(lo, hi), st));
        CHECK(GridAttrsUnderline(st.attrs) == UNDERLINE_CURLY && (st.attrs & ATTR_BOLD));
        CHECK(GridStyleLinkId(st) == 0xABCDEF && GridStylePlaceholderImage(st) == 0);
        CHECK(hi != UINT64_MAX);
    }
}


#define TEST_RING  (64 * 1024)
#define TEST_SCALE (TEST_RING / 4096)

typedef struct {
    run_view view;
    char    *bytes;
    size_t   len;
    size_t   cap;
    run     *runs;
    bool    *ghosts;
    size_t   nruns;
    size_t   runs_cap;
} test_sink;

static void
TestSinkAppend(test_sink *ts, str s)
{
    if (ts->len + s.len > ts->cap) {
        ts->cap = (ts->len + s.len) * 2;
        ts->bytes = realloc(ts->bytes, ts->cap);
    }
    memcpy(ts->bytes + ts->len, s.ptr, s.len);
    ts->len += s.len;
}

static size_t
TestSinkFeed(void *ctx, ring_batch *batch)
{
    test_sink *ts = ctx;

    for (size_t i = 0; i < batch->runs_len; i++) {
        run r = batch->runs[i];
        bool ghost;

        if (!RingBatchStep(batch, i, &ghost)) {
            return i;
        }
        if (!(ghost && r.kind == RUN_TEXT)) {
            TestSinkAppend(ts, RingBatchBytes(batch, r));
        }
        if (ts->nruns == ts->runs_cap) {
            ts->runs_cap = ts->runs_cap ? ts->runs_cap * 2 : 64;
            ts->runs = realloc(ts->runs, ts->runs_cap * sizeof *ts->runs);
            ts->ghosts = realloc(ts->ghosts, ts->runs_cap * sizeof *ts->ghosts);
        }
        ts->runs[ts->nruns] = r;
        ts->ghosts[ts->nruns++] = ghost;
    }
    return batch->runs_len;
}

static run_view
TestSinkView(void *ctx)
{
    return ((test_sink *)ctx)->view;
}

static ring_sink
TestSinkOf(test_sink *ts)
{
    return (ring_sink){ ts, TestSinkFeed, TestSinkView };
}

static test_sink
TestSinkMake(uint16_t rows)
{
    return (test_sink){ .view = { .rows = rows, .full_region = { true, true } } };
}

static void
TestSinkClear(test_sink *ts)
{
    ts->len = 0;
    ts->nruns = 0;
}

static void
TestSinkFree(test_sink *ts)
{
    free(ts->bytes);
    free(ts->runs);
    free(ts->ghosts);
}

static bool
TestSinkIs(const test_sink *ts, const char *s, size_t n)
{
    return ts->len == n && (!n || !memcmp(ts->bytes, s, n));
}

#define TEST_SINK_IS(ts, lit) TestSinkIs((ts), (lit), sizeof(lit) - 1)

static size_t
TestCount(const char *hay, size_t hlen, const char *needle)
{
    size_t n = strlen(needle), count = 0;

    for (size_t i = 0; i + n <= hlen; i++) {
        if (!memcmp(hay + i, needle, n)) {
            count++;
        }
    }
    return count;
}

static bool
TestEndsWith(const char *hay, size_t hlen, const char *needle)
{
    size_t n = strlen(needle);

    return hlen >= n && !memcmp(hay + hlen - n, needle, n);
}

static run_view
TestView(uint16_t rows)
{
    return (run_view){ .rows = rows, .full_region = { true, true } };
}

static char *
TestRepeat(const char *piece, size_t times, size_t *len)
{
    size_t n = strlen(piece);
    char *out = malloc(n * times + 1);

    for (size_t i = 0; i < times; i++) {
        memcpy(out + i * n, piece, n);
    }
    *len = n * times;
    return out;
}

static bool
TestNoneObsolete(preparser *p)
{
    bool ok = true;

    for (size_t i = 0; i < p->runs_len; i++) {
        ok = ok && !RingPreparserIsSpanObsolete(p, i, NULL);
    }
    return ok;
}

static void
TestPreparser(void)
{
    static const char a[] =
        "a-long-ASCII-run\x1b[31mb\x1b[32mc\x1b[33md\x1b[34me\x1b[35mf\x1b[36mg\x1b[37mh\x1b[0mi\x1b[2JX";
    static preparser p;
    preparse_result res;
    size_t text = 0;
    bool ok = true;
    uint32_t cut[2];
    csi_seq q;

    RingPreparserPrepare(&p, STR(a), 0, TestView(4), true, NULL);
    CHECK(!p.visibility_ready);
    CHECK(!RingPreparserIsSpanObsolete(&p, 1, NULL));
    CHECK(!p.visibility_ready);
    CHECK(p.csis_len == 9);
    for (size_t i = 0; i < p.runs_len; i++) {
        bool obs = RingPreparserIsSpanObsolete(&p, i, NULL);

        if (p.runs[i].kind == RUN_TEXT) {
            ok = ok && obs == (text < 9);
            text++;
        } else {
            ok = ok && !obs;
        }
    }
    CHECK(ok);
    CHECK(p.visibility_ready);
    memcpy(cut, p.cut, sizeof cut);
    ok = true;
    for (int k = 0; k < 100; k++) {
        ok = ok && RingPreparserIsSpanObsolete(&p, 0, NULL);
    }
    CHECK(ok && !memcmp(cut, p.cut, sizeof cut));
    CHECK(RingPreparserCsiAt(&p, 8).final == 'J');

    RingPreparserPrepare(&p, STR("old\x1b[2Jnew"), 0, TestView(4), false, NULL);
    CHECK(TestNoneObsolete(&p) && !p.visibility_ready);
    RingPreparserPrepare(&p, STR("old\x1b[2Jnew"), 0, TestView(4), true, NULL);
    CHECK(RingPreparserIsSpanObsolete(&p, 0, NULL) && p.visibility_ready);
    RingPreparserPrepare(&p, STR("fresh"), 0, TestView(4), true, NULL);
    CHECK(!p.visibility_ready && p.cut[0] == 0 && p.cut[1] == 0);
    CHECK(!RingPreparserIsSpanObsolete(&p, 0, NULL));

    RingPreparserPrepare(&p, STR("A\x1b[31mB\x1b[32mC"), 0, TestView(4), true, NULL);
    CHECK(TestNoneObsolete(&p));

    RingPreparserPrepare(&p, STR("A\n\x1b[1;1;1;1;1;2;1;1$v\n\x1b[1;1;1;1;1;2;1;1$v\n"), 0, TestView(2), true, NULL);
    CHECK(TestNoneObsolete(&p));
    RingPreparserPrepare(&p, STR("A\n\x1b[1;1;1;1;1;2;1;1$v\n\x1b[1;1;1;1;1;2;1;1$v\n\x1b[2J"), 0, TestView(2), true,
                         NULL);
    CHECK(RingPreparserIsSpanObsolete(&p, 0, NULL));

    RingPreparserPrepare(&p, STR("A\x1b[?1049hB"), 0, TestView(4), true, NULL);
    CHECK(!RingPreparserIsSpanObsolete(&p, 0, NULL));
    CHECK(p.cut[0] == 0 && p.cut[1] == 1);
    RingPreparserPrepare(&p, STR("A\x1b[?1049hB\x1b" "cC"), 0, TestView(4), true, NULL);
    CHECK(RingPreparserIsSpanObsolete(&p, 0, NULL) && RingPreparserIsSpanObsolete(&p, 2, NULL));
    CHECK(!RingPreparserIsSpanObsolete(&p, 4, NULL));
    RingPreparserPrepare(&p, STR("A\x1b[2JB\x1b[?1r"), 0, TestView(4), true, NULL);
    CHECK(p.blind && !RingPreparserIsSpanObsolete(&p, 0, NULL) && p.cut[0] == 0 && p.cut[1] == 0);

    res = RingPreparserPrepare(&p, STR("abc\x1b[31mX\xc3"), 100, TestView(4), false, NULL);
    CHECK(res.held == 1 && !res.has_stream && p.runs_len == 3);
    CHECK(p.runs[0].off == 100 && RunPlain(p.runs[0]) == 3 && p.runs[1].off == 103);
    q = RingPreparserCsiAt(&p, 0);
    CHECK(CsiSeqValue(&q, 0) == 31 && p.runs[2].off == 108);
    res = RingPreparserPrepare(&p, STR("\x1b[2;"), 7, TestView(4), true, NULL);
    CHECK(res.held == 4 && p.runs_len == 0 && p.csis_len == 0);

    res = RingPreparserPrepare(&p, STR("text\x1b]0;unfinished"), 50, TestView(4), true, NULL);
    CHECK(res.held == 0 && res.has_stream && res.stream.kind == RUN_OSC);
    CHECK(res.stream.off == 54 && res.stream.len == sizeof("text\x1b]0;unfinished") - 1 - 4 && p.runs_len == 1);

    {
        static const char bytes[] = "\x1b_Ga=q,i=1;AAAA\x1b\\";
        preparse_initial init = { { RUN_STR, ROLE_OTHER, RUN_STREAM, 9, sizeof bytes - 1 }, STR(bytes) };

        RingPreparserPrepare(&p, STR("\x1b[32mX"), 20, TestView(4), false, &init);
        q = RingPreparserCsiAt(&p, 0);
        CHECK(p.runs_len == 3 && (p.runs[0].flags & RUN_STREAM) && p.runs[0].off == 9 && CsiSeqValue(&q, 0) == 32);
    }

    {
        static const char old[] = "12345678901234567890123456789012345678901234567890123456789012345678901234567890";
        static const char shorter[] = "1234567890123456789012345678901234567890123456789012345678901234";
        char full[200], shrinking[200];
        size_t cut = 0, nfull, nshr;

        nfull = (size_t)sprintf(full, "%s\r%s", old, old);
        nshr = (size_t)sprintf(shrinking, "%s\r%s", old, shorter);
        RingPreparserPrepare(&p, (str){ full, nfull }, 0, TestView(3), true, NULL);
        CHECK(RingPreparserIsSpanObsolete(&p, 0, &(preparse_overwrite){ { full, nfull }, &cut, 0, 120 }));
        CHECK(cut == sizeof old - 1);
        CHECK(!RingPreparserIsSpanObsolete(&p, 0, &(preparse_overwrite){ { full, nfull }, &cut, 10, 120 }));
        CHECK(!RingPreparserIsSpanObsolete(&p, 0, &(preparse_overwrite){ { full, nfull }, &cut, 0, 80 }));
        RingPreparserPrepare(&p, (str){ shrinking, nshr }, 0, TestView(3), true, NULL);
        CHECK(!RingPreparserIsSpanObsolete(&p, 0, &(preparse_overwrite){ { shrinking, nshr }, &cut, 0, 120 }));
        RingPreparserPrepare(&p, (str){ full, nfull }, 0, TestView(3), false, NULL);
        CHECK(!RingPreparserIsSpanObsolete(&p, 0, &(preparse_overwrite){ { full, nfull }, &cut, 0, 120 }));
    }
}

/* Input that would overfill a batch comes in several, with nothing lost between. */
static void
TestPreparserBounded(void)
{
    static const char *patterns[] = { "\n", "\x1b[m", "\x1b[38;2;1;2;3;48;2;4;5;6mX", "\x1b[38:2::1:2:3;48:2::4:5:6mX" };
    static preparser p;

    for (int k = 0; k < 4; k++) {
        size_t len, off = 0, batches = 0;
        char *input = TestRepeat(patterns[k], 20000, &len);
        bool ok = true;

        while (off < len && ok) {
            preparse_result res =
                RingPreparserPrepare(&p, (str){ input + off, len - off }, (uint32_t)off, TestView(4), false, NULL);
            size_t covered = 0;

            for (size_t i = 0; i < p.runs_len; i++) {
                ok = ok && p.runs[i].off == off + covered;
                covered += p.runs[i].len;
            }
            ok = ok && !res.has_stream && covered > 0 && len - off - res.held == covered && (!res.held || res.retry);
            off += covered;
            batches++;
        }
        CHECK(ok && off == len && batches > 1);
        free(input);
    }
}

static ring *
TestRingNew(size_t capacity)
{
    ring_params params = { .capacity = capacity };

    return RingPlaceInMemory(params, PlatformMirrorMap(RingMemory(params), capacity));
}

static void
TestRingDrainAll(ring *r, test_sink *ts, const char *bytes, size_t len)
{
    size_t off = 0;

    while (off < len) {
        size_t n = RingFreeSpace(r) < len - off ? RingFreeSpace(r) : len - off;

        RingAppend(r, (str){ bytes + off, n });
        off += n;
        if (RingUnderPressure(r)) {
            RingDrain(r, TestSinkOf(ts), DRAIN_PRESSURE);
        }
    }
    RingDrain(r, TestSinkOf(ts), DRAIN_PRESSURE);
}

typedef struct {
    const char    *data;
    size_t         len;
    const size_t  *cuts;
    size_t         ncuts;
    const uint8_t *ring;
    size_t         ring_len;
    size_t         pos;
    size_t         step;
    size_t         direct;
} test_piece_source;

static int
TestPieceRead(void *ctx, char *dest, size_t cap)
{
    static const size_t sizes[] = { 1, 7, 4093, 13, 509, 3001, 65 };
    test_piece_source *s = ctx;
    size_t n;

    if (s->pos >= s->len) {
        return PTY_WOULD_BLOCK;
    }
    n = s->len - s->pos < cap ? s->len - s->pos : cap;
    n = n < sizes[s->step % 7] ? n : sizes[s->step % 7];
    s->step++;
    for (size_t i = 0; i < s->ncuts; i++) {
        if (s->cuts[i] > s->pos && s->cuts[i] < s->pos + n) {
            n = s->cuts[i] - s->pos;
        }
    }
    if ((const uint8_t *)dest < s->ring || (const uint8_t *)dest >= s->ring + s->ring_len) {
        s->direct++;
    }
    memcpy(dest, s->data + s->pos, n);
    s->pos += n;
    return (int)n;
}

static void
TestPieceWait(void *ctx, bool window_events, int timeout_ms)
{
    (void)ctx;
    (void)window_events;
    (void)timeout_ms;
}

static ring_source
TestPieceSourceOf(test_piece_source *s)
{
    return (ring_source){ s, TestPieceRead, TestPieceWait };
}

static test_piece_source
TestPieces(const char *data, size_t len, const size_t *cuts, size_t ncuts, const ring *r)
{
    return (test_piece_source){ data, len, cuts, ncuts, r->storage, 2 * r->capacity, 0, 0, 0 };
}

static void
TestReadAll(ring *r, test_piece_source *src, ring_sink sink)
{
    ring_read_options unpaced = { .hz = RING_UNPACED_HZ };

    while (src->pos < src->len) {
        RingReadSource(r, TestPieceSourceOf(src), unpaced, &sink);
    }
}

typedef struct {
    int      step;
    uint32_t waits;
    uint64_t until;
} test_burst_source;

static int
TestBurstRead(void *ctx, char *dest, size_t cap)
{
    test_burst_source *s = ctx;

    (void)cap;
    if (s->step != 1) {
        return PTY_WOULD_BLOCK;
    }
    s->step = 2;
    memcpy(dest, "hello", 5);
    return 5;
}

static void
TestBurstWait(void *ctx, bool window_events, int timeout_ms)
{
    test_burst_source *s = ctx;

    (void)window_events;
    (void)timeout_ms;
    s->waits++;
    s->step = s->step ? s->step : 1;
}

static int
TestActiveRead(void *ctx, char *dest, size_t cap)
{
    test_burst_source *s = ctx;

    (void)cap;
    if (s->step != 0 && s->step != 2) {
        return PTY_WOULD_BLOCK;
    }
    dest[0] = s->step == 0 ? 'a' : 'b';
    s->step++;
    return 1;
}

static void
TestActiveWait(void *ctx, bool window_events, int timeout_ms)
{
    test_burst_source *s = ctx;

    (void)window_events;
    (void)timeout_ms;
    s->waits++;
    if (s->step == 1) {
        s->step = 2;
    } else {
        while (PlatformTime() < s->until) {
        }
    }
}

typedef struct {
    arena  taken;
    size_t off;
    size_t len;
    bool   second;
} test_taker;

static size_t
TestTakerFeed(void *ctx, ring_batch *batch)
{
    test_taker *tk = ctx;

    for (size_t i = 0; i < batch->runs_len; i++) {
        run r = batch->runs[i];

        if (r.flags & RUN_STREAM) {
            tk->off = r.off;
            tk->len = r.len;
            tk->taken = RingBatchTakeStream(batch, r);
            tk->second = tk->second || RingBatchTakeStream(batch, r).base;
        }
    }
    return batch->runs_len;
}

static run_view
TestTakerView(void *ctx)
{
    (void)ctx;
    return TestView(4);
}

static void
TestRingBasics(void)
{
    static const char cleared[] = "a\x1b[31mb\x1b[2JX";
    static const char visible[] = "a\x1b[31mb\x1b[32mc";
    ring *r;
    test_sink ts = TestSinkMake(2);
    ring_batch batch;
    static char input[TEST_RING];

    r = TestRingNew(TEST_RING);
    RingAppend(r, STR("a\x1b[31mb\x1b[32mc\x1b[33md\x1b[34me\x1b[35mf\x1b[36mg\x1b[37mh\x1b[0mi\x1b[2JX"));
    RingScan(r, ts.view, DRAIN_PRESSURE);
    CHECK(!r->preparser.visibility_ready && ts.len == 0);
    batch = (ring_batch){ r, r->preparser.runs, r->preparser.runs_len, false };
    TestSinkFeed(&ts, &batch);
    CHECK(r->preparser.visibility_ready);
    CHECK(!memchr(ts.bytes, 'a', ts.len) && TestEndsWith(ts.bytes, ts.len, "\x1b[2JX"));
    CHECK(TestCount(ts.bytes, ts.len, "\x1b[") == 9);
    RingRelease(r);

    r = TestRingNew(TEST_RING);
    TestSinkClear(&ts);
    ts.view.rows = 4;
    RingAppend(r, STR("A\x1b[3"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(!RingPending(r));
    RingAppend(r, STR("1mB"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(TEST_SINK_IS(&ts, "A\x1b[31mB"));
    RingAppend(r, STR("\x1b]0;open"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(r->open);
    RingAppend(r, STR("\x07" "END"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(!r->open && TEST_SINK_IS(&ts, "A\x1b[31mB\x1b]0;open\x07" "END"));

    TestSinkClear(&ts);
    r->exact = true;
    RingAppend(r, STR(cleared));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(TEST_SINK_IS(&ts, cleared));
    TestSinkClear(&ts);
    r->exact = false;
    RingAppend(r, STR(cleared));
    RingDrain(r, TestSinkOf(&ts), DRAIN_FRAME);
    CHECK(TEST_SINK_IS(&ts, cleared) && !r->preparser.visibility_ready);
    TestSinkClear(&ts);
    RingAppend(r, STR(visible));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(TEST_SINK_IS(&ts, visible));

    TestSinkClear(&ts);
    RingAppend(r, STR("x\x1b[3"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(TEST_SINK_IS(&ts, "x") && !RingPending(r));
    RingAppend(r, STR("1my\xc3"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(TEST_SINK_IS(&ts, "x\x1b[31my"));
    RingAppend(r, STR("\xa9"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(TEST_SINK_IS(&ts, "x\x1b[31my\xc3\xa9"));
    RingRelease(r);

    r = TestRingNew(TEST_RING);
    r->exact = true;
    TestSinkClear(&ts);
    memset(input, '\n', sizeof input);
    RingAppend(r, (str){ input, sizeof input });
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(TestSinkIs(&ts, input, sizeof input) && r->head == r->tail);
    RingRelease(r);
    CHECK(sizeof(run) == 12);
    TestSinkFree(&ts);
}

static void
TestRingPruning(void)
{
    static const char *keep[] = { "keep\x1b[3J", "keep\x1b[2;3r\x1b[?6h\x1b[H\x1b[J\x1b[?6l" };
    static const char *alt[] = { ("prompt\x1b[?1049hTUI\x1b[?1049l" "back"), "\x1b[?1049hA\x1b[?1049l\x1b[?47hB\x1b[?47l",
                                 "\x1b[?1047hA\x1b[?1047l\x1b[?1047hB\x1b[?1047l" };
    static const char kitty[] = "\x1b_Ga=T,i=5,m=1;AAAA\x1b\\\x1b_Ga=q,i=6;AAAA\x1b\\\x1b_Gm=0;AAAA\x1b\\"
                                "\x1b_Ga=T,i=9;AAAA\x1b\\\x1b_Ga=T;AAAA\x1b\\\r\n\r\n\r\n\x1b_Ga=t,i=9;BBBB\x1b\\";
    ring *r;
    test_sink ts = TestSinkMake(3);
    const char *got;

    r = TestRingNew(TEST_RING);
    RingAppend(r, STR("a\r\nb\r\nc\r\nd\r\ne"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(TEST_SINK_IS(&ts, "a\r\nb\r\nc\r\nd\r\ne"));
    TestSinkClear(&ts);
    RingAppend(r, STR("a\r\nb\r\nc\r\nd\r\ne\r\nf\r\ng"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(TEST_SINK_IS(&ts, "\n\nc\r\nd\r\ne\r\nf\r\ng"));
    CHECK(ts.nruns && ts.ghosts[0] && !ts.ghosts[ts.nruns - 1] && !RingPending(r));

    TestSinkClear(&ts);
    ts.view.rows = 2;
    RingAppend(r, STR("\x1b[?2004hA\r\n\x1b[cB\x1b[1mC\x1b[?2004l\x1b]2;one\x07\x1b]2;two\x07" "D\r\nE\r\nF\r\nG"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    got = ts.bytes;
    CHECK(!memchr(got, 'A', ts.len) && !memchr(got, 'D', ts.len));
    CHECK(TestCount(got, ts.len, "\x1b[?2004h") && TestCount(got, ts.len, "\x1b[c") && TestCount(got, ts.len, "\x1b[1m"));
    CHECK(TestCount(got, ts.len, "\x1b[?2004l") && TestCount(got, ts.len, "one") && TestCount(got, ts.len, "two"));
    CHECK(TestEndsWith(got, ts.len, "\nE\r\nF\r\nG"));

    TestSinkClear(&ts);
    RingAppend(r, STR("old\r\nold\x1b[H\x1b[2Jnew"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(TEST_SINK_IS(&ts, "\n\x1b[H\x1b[2Jnew"));
    TestSinkClear(&ts);
    RingAppend(r, STR("a\r\nb\r\nc\x1b[3Ad"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(TEST_SINK_IS(&ts, "a\r\nb\r\nc\x1b[3Ad"));
    for (int k = 0; k < 2; k++) {
        TestSinkClear(&ts);
        RingAppend(r, (str){ keep[k], strlen(keep[k]) });
        RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
        CHECK(TestSinkIs(&ts, keep[k], strlen(keep[k])));
    }
    for (int k = 0; k < 3; k++) {
        TestSinkClear(&ts);
        RingAppend(r, (str){ alt[k], strlen(alt[k]) });
        RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
        CHECK(TestSinkIs(&ts, alt[k], strlen(alt[k])));
    }
    TestSinkClear(&ts);
    RingAppend(r, STR("\x1b[?1049hA\x1b[?1049l\x1b[?1049hB"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(TEST_SINK_IS(&ts, "\x1b[?1049h\x1b[?1049l\x1b[?1049hB"));

    TestSinkClear(&ts);
    RingAppend(r, STR(kitty));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(TestCount(ts.bytes, ts.len, "\x1b_G") == 6);

    TestSinkClear(&ts);
    RingAppend(r, STR("\x1b[1m\x1b[31m\x1b[0m\x1b[32mA\r\nB\r\nC\r\nD"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(ts.len >= 18 && !memcmp(ts.bytes, "\x1b[1m\x1b[31m\x1b[0m\x1b[32m", 18));
    TestSinkClear(&ts);
    RingAppend(r, STR("\x1b[1m\x1b[31m\x1b" "7\x1b[m\x1b[32mA\r\nB\r\nC\r\nD"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(ts.len >= 17 && !memcmp(ts.bytes, "\x1b[1m\x1b[31m\x1b" "7\x1b[m\x1b[32m", 17));
    RingRelease(r);
    TestSinkFree(&ts);
}

static void
TestRingCsiCache(void)
{
    static const uint32_t rgb[] = { 2, 1, 2, 3 };
    ring *r;
    preparse_result res;
    const run *runs;
    csi_seq q;
    size_t nsub;
    const uint32_t *sub;
    char seq[200];
    size_t n;
    bool ok = true;

    r = TestRingNew(TEST_RING);
    RingAppend(r, STR("\x1b[2\x01Jx\x1b[2J\x1b[38:2:1:2:3;1m\x1b[1;2"));
    res = RingScan(r, TestView(4), DRAIN_PRESSURE);
    runs = r->preparser.runs;
    CHECK(res.held == 5 && r->preparser.runs_len == 4);
    CHECK(runs[0].role == ROLE_OTHER && runs[2].role == ROLE_BARRIER && runs[3].role == ROLE_OTHER);
    CHECK(r->preparser.csis_len == 3 && RingPreparserCsiAt(&r->preparser, 0).final == 0);
    q = RingPreparserCsiAt(&r->preparser, 1);
    CHECK(q.final == 'J' && CsiSeqValue(&q, 0) == 2);
    q = RingPreparserCsiAt(&r->preparser, 2);
    sub = CsiSeqSubs(&q, q.params[0], &nsub);
    CHECK(q.params_len == 2 && nsub == 4 && !memcmp(sub, rgb, sizeof rgb) && CsiSeqValue(&q, 1) == 1);
    RingRelease(r);

    n = (size_t)sprintf(seq, "\x1b[");
    for (int k = 0; k < 31; k++) {
        n += (size_t)sprintf(seq + n, "1;");
    }
    n += (size_t)sprintf(seq + n, "4;7;9:5:6;31m");
    r = TestRingNew(TEST_RING);
    for (int k = 0; k < 100; k++) {
        RingAppend(r, (str){ seq, n });
    }
    RingAppend(r, STR("\x1b[31m"));
    res = RingScan(r, TestView(4), DRAIN_FRAME);
    CHECK(res.held == 0 && r->preparser.csis_len == 101);
    for (size_t k = 0; k < 100; k++) {
        q = RingPreparserCsiAt(&r->preparser, k);
        ok = ok && q.params_len == 32 && CsiSeqValue(&q, 31) == 4 && q.subs_len == 0;
    }
    q = RingPreparserCsiAt(&r->preparser, 100);
    CHECK(ok && CsiSeqValue(&q, 0) == 31);
    RingRelease(r);
}

static void
TestRingStreams(void)
{
    ring *r, *ref;
    test_sink ts = TestSinkMake(4), ts_ref = TestSinkMake(4);
    char *input = malloc(16 * TEST_RING);
    size_t cuts[2], len = 0;
    test_piece_source src;
    bool streamed = false, ok = true;
    test_taker tk = { 0 };

    len += (size_t)sprintf(input + len, "\x1b]52;c;");
    memset(input + len, 'Q', 5 * TEST_RING);
    len += 5 * TEST_RING;
    len += (size_t)sprintf(input + len, "\x1b\\after");
    r = TestRingNew(TEST_RING);
    TestRingDrainAll(r, &ts, input, len);
    CHECK(TestSinkIs(&ts, input, len));
    for (size_t i = 0; i < ts.nruns; i++) {
        streamed = streamed || (ts.runs[i].flags & RUN_STREAM);
    }
    CHECK(streamed && !r->open);
    RingRelease(r);

    len = 0;
    len += (size_t)sprintf(input + len, "head\r\n\x1b]0;small\x07");
    len += (size_t)sprintf(input + len, "\x1b_Gq=2;");
    memset(input + len, 'Q', 5 * TEST_RING + 123);
    len += 5 * TEST_RING + 123;
    cuts[0] = len + 1;
    len += (size_t)sprintf(input + len, "\x1b\\after one\r\n");
    len += (size_t)sprintf(input + len, "\x1b]52;c;");
    memset(input + len, 'R', 3 * TEST_RING);
    len += 3 * TEST_RING;
    len += (size_t)sprintf(input + len, "\x07" "after two");
    len += (size_t)sprintf(input + len, "\x1bPq");
    memset(input + len, '~', 2 * TEST_RING);
    len += 2 * TEST_RING;
    cuts[1] = len + 2;
    len += (size_t)sprintf(input + len, "\x1b\\tail");
    ref = TestRingNew(TEST_RING);
    r = TestRingNew(TEST_RING);
    TestSinkClear(&ts);
    TestRingDrainAll(ref, &ts_ref, input, len);
    src = TestPieces(input, len, cuts, 2, r);
    TestReadAll(r, &src, TestSinkOf(&ts));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(TestSinkIs(&ts, input, len));
    CHECK(TestSinkIs(&ts, ts_ref.bytes, ts_ref.len) && ts.nruns == ts_ref.nruns);
    for (size_t i = 0; i < ts.nruns && i < ts_ref.nruns; i++) {
        run x = ts.runs[i], y = ts_ref.runs[i];

        ok = ok && x.kind == y.kind && x.role == y.role && x.flags == y.flags && x.len == y.len;
        ok = ok && ts.ghosts[i] == ts_ref.ghosts[i];
    }
    CHECK(ok && src.direct > 4 && !r->open);
    RingRelease(r);
    RingRelease(ref);

    for (int direct = 0; direct < 2; direct++) {
        size_t max = direct ? 1024 * 1024 : 4 * 1024 * 1024;
        size_t blen = max + (direct ? 100000 : 1024);
        char *big = malloc(blen);

        memset(big, 'Q', blen);
        memcpy(big, "\x1bPq#", 4);
        memcpy(big + blen - 6, "\x1b\\done", 6);
        r = TestRingNew(TEST_RING);
        r->max_stream = max;
        TestSinkClear(&ts);
        if (direct) {
            src = TestPieces(big, blen, NULL, 0, r);
            TestReadAll(r, &src, TestSinkOf(&ts));
            RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
        } else {
            TestRingDrainAll(r, &ts, big, blen);
        }
        CHECK(TEST_SINK_IS(&ts, "done") && !r->open && r->stream.committed <= RING_STREAM_KEEP);
        RingRelease(r);
        free(big);
    }

    len = (size_t)sprintf(input, "\x1b_Gq=2;");
    memset(input + len, 'Q', 4 * TEST_RING);
    len += 4 * TEST_RING;
    len += (size_t)sprintf(input + len, "\x1b\\");
    r = TestRingNew(TEST_RING);
    src = TestPieces(input, len, NULL, 0, r);
    TestReadAll(r, &src, (ring_sink){ &tk, TestTakerFeed, TestTakerView });
    RingDrain(r, (ring_sink){ &tk, TestTakerFeed, TestTakerView }, DRAIN_PRESSURE);
    CHECK(tk.taken.base && !tk.second && tk.len == len && !memcmp(tk.taken.base + tk.off, input, len));
    CHECK(!r->stream.base);
    ArenaRelease(&tk.taken);
    RingRelease(r);
    free(input);
    TestSinkFree(&ts);
    TestSinkFree(&ts_ref);
}

/* Output at set times, against a clock that only waits move. */
typedef struct {
    ring_read_options options;
    uint64_t          start;
    uint64_t          at[3]; /* When each byte comes, 0 for never. */
    int               next;
    uint64_t          answered[3];
    int               answers;
    int               middle; /* The answers that are in the middle of a frame. */
    uint64_t          event;  /* When something else is to be drawn, or 0. */
} test_pacing;

static uint64_t
TestPacingNow(const test_pacing *p)
{
    return PlatformTime() - p->start;
}

static int
TestPacingRead(void *ctx, char *dest, size_t cap)
{
    test_pacing *p = ctx;

    (void)cap;
    if (p->next == 3 || !p->at[p->next] || TestPacingNow(p) < p->at[p->next]) {
        return PTY_WOULD_BLOCK;
    }
    p->next++;
    dest[0] = 'x';
    return 1;
}

static void
TestPacingWait(void *ctx, bool window_events, int timeout_ms)
{
    test_pacing *p = ctx;
    uint64_t end = TestPacingNow(p) + (uint64_t)timeout_ms * 1000000;

    if (p->next < 3 && p->at[p->next]) {
        end = MIN(end, p->at[p->next]);
    }
    if (window_events && p->event > TestPacingNow(p)) {
        end = MIN(end, p->event);
    }
    while (TestPacingNow(p) < end) {
    }
}

static bool
TestPacingPump(void *ctx)
{
    test_pacing *p = ctx;

    return p->event && TestPacingNow(p) >= p->event;
}

static bool
TestPacingAnswer(void *ctx)
{
    test_pacing *p = ctx;

    p->answered[p->answers] = TestPacingNow(p);
    return p->answers++ >= p->middle;
}

/* How long the read took, in ns. */
static uint64_t
TestPacingRun(test_pacing *p, uint64_t due)
{
    test_sink ts = TestSinkMake(4);
    ring_sink sink = TestSinkOf(&ts);
    ring *r = TestRingNew(TEST_RING);
    uint64_t took;

    p->start = PlatformTime();
    p->options = (ring_read_options){ .hz = 20, .pump_ctx = p, .pump = TestPacingPump, .answer = TestPacingAnswer,
                                      .pump_floods = true, .interactive = true, .due = p->start + due };
    CHECK(!RingReadSource(r, (ring_source){ p, TestPacingRead, TestPacingWait }, p->options, &sink));
    took = TestPacingNow(p);
    CHECK(ts.len == (size_t)p->next && !RingPending(r)); /* All was fed. */
    RingRelease(r);
    TestSinkFree(&ts);
    return took;
}

#define TEST_MS 1000000u

/* The bounds above are loose: another program may run in between. */
static void
TestRingPacing(void)
{
    test_pacing p;
    uint64_t took;

    /* Nothing comes: the whole period. */
    p = (test_pacing){ 0 };
    took = TestPacingRun(&p, 0);
    CHECK(took >= 50 * TEST_MS && !p.answers);

    /* Output after a rest is answered at once, and drawn when it pauses. */
    p = (test_pacing){ .at = { 5 * TEST_MS } };
    took = TestPacingRun(&p, 0);
    CHECK(p.answers == 1 && took >= p.answered[0] + TEST_MS * RING_PAUSE_MS / 2 && took < 45 * TEST_MS);

    /* Before the next frame is due it is answered at once, but drawn later. */
    p = (test_pacing){ .at = { 2 * TEST_MS, 9 * TEST_MS } };
    took = TestPacingRun(&p, 20 * TEST_MS);
    CHECK(p.answers == 2 && p.answered[0] < 9 * TEST_MS && p.answered[1] < 20 * TEST_MS);
    CHECK(took >= 20 * TEST_MS && took < 45 * TEST_MS);

    /* In the middle of a frame it waits for the rest. */
    p = (test_pacing){ .at = { 1 * TEST_MS, 15 * TEST_MS }, .middle = 1 };
    took = TestPacingRun(&p, 0);
    CHECK(p.answers == 2 && took >= 15 * TEST_MS && took < 45 * TEST_MS);

    /* Something else to draw ends it too, once due. */
    p = (test_pacing){ .event = 3 * TEST_MS };
    took = TestPacingRun(&p, 10 * TEST_MS);
    CHECK(!p.answers && took >= 10 * TEST_MS && took < 45 * TEST_MS);
}

static void
TestRingReads(void)
{
    ring *r;
    test_burst_source bs = { 0 };
    test_sink ts = TestSinkMake(4);
    static char input[2 * TEST_RING + 123];
    test_piece_source src;
    uint64_t remaining;
    ring_sink sink = TestSinkOf(&ts);

    r = TestRingNew(TEST_RING);
    RingReadSource(r, (ring_source){ &bs, TestBurstRead, TestBurstWait },
                   (ring_read_options){ .hz = 1, .interactive = true }, NULL);
    /* For the first output, then for more. */
    CHECK(bs.waits == 2 && !memcmp(r->storage, "hello", 5) && RingPending(r));
    RingRelease(r);

    r = TestRingNew(TEST_RING);
    bs = (test_burst_source){ 0, 0, PlatformTime() + 60000000 };
    RingReadSource(r, (ring_source){ &bs, TestActiveRead, TestActiveWait },
                   (ring_read_options){ .hz = 20, .interactive = true }, NULL);
    CHECK(bs.waits >= 2 && !memcmp(r->storage, "ab", 2));
    RingRelease(r);
    TestRingPacing();

    r = TestRingNew(TEST_RING);
    memset(input, 'x', sizeof input);
    src = TestPieces(input, sizeof input, NULL, 0, r);
    RingReadSource(r, TestPieceSourceOf(&src), (ring_read_options){ .hz = RING_UNPACED_HZ }, &sink);
    remaining = r->head - r->tail;
    CHECK(src.pos == sizeof input && r->preparser.prune);
    CHECK(remaining > 0 && remaining <= r->capacity - r->capacity / 4 && ts.len + remaining == sizeof input);
    RingDrain(r, sink, DRAIN_PRESSURE);
    CHECK(TestSinkIs(&ts, input, sizeof input) && r->head == r->tail);
    RingRelease(r);
    TestSinkFree(&ts);
}

static bool
TestAllTextGhost(const test_sink *ts)
{
    bool ok = true;

    for (size_t i = 0; i < ts->nruns; i++) {
        ok = ok && (ts->runs[i].kind != RUN_TEXT || ts->ghosts[i]);
    }
    return ok;
}

static void
TestRingPressure(void)
{
    ring *r;
    test_sink ts = TestSinkMake(4);
    size_t len, saved_len, at;
    char *input = TestRepeat("line\r\n", 650 * TEST_SCALE, &len);
    char *saved;
    static char x[TEST_RING];

    r = TestRingNew(TEST_RING);
    RingAppend(r, (str){ input, len });
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(RingPending(r) && !r->retain_live && r->head - r->tail > 0 && r->head - r->tail <= 48);
    at = (size_t)(r->tail & (r->capacity - 1));
    saved_len = (size_t)(r->head - r->tail);
    saved = malloc(saved_len);
    memcpy(saved, r->storage + at, saved_len);
    free(input);
    input = TestRepeat("next\r\n", 650 * TEST_SCALE, &len);
    RingAppend(r, (str){ input, len });
    CHECK(!memcmp(saved, r->storage + at, saved_len));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(TestAllTextGhost(&ts) && r->head - r->tail > 0 && r->head - r->tail <= 48);
    RingDrain(r, TestSinkOf(&ts), DRAIN_FRAME);
    CHECK(r->head == r->tail && TestEndsWith(ts.bytes, ts.len, "next\r\n"));
    free(saved);
    free(input);
    RingRelease(r);

    r = TestRingNew(TEST_RING);
    TestSinkClear(&ts);
    memset(x, 'x', sizeof x);
    RingAppend(r, (str){ x, sizeof x });
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(r->head == r->tail && TestSinkIs(&ts, x, sizeof x) && !r->retain_live);
    RingRelease(r);

    r = TestRingNew(TEST_RING);
    TestSinkClear(&ts);
    input = TestRepeat("line\r\n", 600 * TEST_SCALE, &len);
    RingAppend(r, (str){ input, len });
    RingAppend(r, STR("visible\x1b]0;unfinished"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(RingPending(r) && !r->open);
    RingDrain(r, TestSinkOf(&ts), DRAIN_FRAME);
    CHECK(r->open && r->head == r->tail);
    RingAppend(r, STR("\x07" "after"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_FRAME);
    CHECK(!r->open && TestEndsWith(ts.bytes, ts.len, "visible\x1b]0;unfinished\x07" "after"));
    RingRelease(r);

    r = TestRingNew(TEST_RING);
    TestSinkClear(&ts);
    r->head = r->tail = TEST_RING - 6;
    RingAppend(r, STR("\x1b]0;"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_FRAME);
    CHECK(r->open);
    RingAppend(r, STR("payload\x07"));
    RingAppend(r, (str){ input, len });
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(!r->open && r->tail <= r->head && r->head - r->tail > 0 && r->head - r->tail <= 48);
    CHECK(TestCount(ts.bytes, ts.len, "\x1b]0;payload\x07") == 1);
    RingDrain(r, TestSinkOf(&ts), DRAIN_FRAME);
    CHECK(r->head == r->tail);
    RingRelease(r);
    free(input);

    r = TestRingNew(TEST_RING);
    TestSinkClear(&ts);
    input = TestRepeat("\x1b[mX", 800 * TEST_SCALE, &len);
    RingAppend(r, (str){ input, len });
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(r->tail >= r->capacity / 4 && RingPending(r));
    RingAppend(r, STR("Y"));
    CHECK(!RingUnderPressure(r));
    RingDrain(r, TestSinkOf(&ts), DRAIN_FRAME);
    CHECK(ts.len > len && !memcmp(ts.bytes, input, len) && ts.bytes[len] == 'Y');
    RingRelease(r);
    free(input);

    r = TestRingNew(TEST_RING);
    TestSinkClear(&ts);
    input = TestRepeat("X\n", 30000, &len);
    RingAppend(r, (str){ input, len });
    RingDrain(r, TestSinkOf(&ts), DRAIN_PRESSURE);
    CHECK(TestAllTextGhost(&ts) && r->head - r->tail > 0 && r->head - r->tail <= 16);
    RingDrain(r, TestSinkOf(&ts), DRAIN_FRAME);
    CHECK(r->head == r->tail);
    RingRelease(r);
    free(input);
    TestSinkFree(&ts);
}

static void
TestRingMapped(void)
{
    static const char hex[] = "0123456789abcdef";
    ring *r;
    test_sink ts = TestSinkMake(4);
    size_t cap = TEST_RING;
    bool ok = true;

    CHECK(PlatformMirrorMap(4096, 4096) == NULL);
    CHECK(!TestRingNew(4096));
    CHECK((r = TestRingNew(cap)) != NULL);
    {
        volatile uint8_t *v = r->storage;

        v[5] = 'z';
        CHECK(v[cap + 5] == 'z');
        v[cap + 6] = 'y';
        CHECK(v[6] == 'y');
    }
    for (size_t off = cap - 16; off < cap; off++) {
        r->head = r->tail = off;
        RingAppend(r, STR(hex));
        for (size_t i = 0; i < 16; i++) {
            size_t at = (off + i) & (cap - 1);

            ok = ok && r->storage[off + i] == (uint8_t)hex[i] && r->storage[at] == (uint8_t)hex[i];
            ok = ok && r->storage[at + cap] == (uint8_t)hex[i];
        }
    }
    CHECK(ok);
    r->head = r->tail = cap - 3;
    RingAppend(r, STR("ab\x1b[31mcd"));
    RingDrain(r, TestSinkOf(&ts), DRAIN_FRAME);
    CHECK(TEST_SINK_IS(&ts, "ab\x1b[31mcd"));
    RingRelease(r);
    TestSinkFree(&ts);
}

#define TEST_PNG_1X1  "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGP4z8AAAAMBAQDJ/pLvAAAAAElFTkSuQmCC"
#define TEST_JPEG_2X1                                                                                                  \
    "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQH/" \
    "2wBDAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQEBAQH/wAARCAABAAIDAREAAhEBAxEB/" \
    "8QAFAABAAAAAAAAAAAAAAAAAAAACf/EABQQAQAAAAAAAAAAAAAAAAAAAAD/xAAVAQEBAAAAAAAAAAAAAAAAAAAJCv/EABQRAQAAAAAAAAAAAAAAAAAAAAD/" \
    "2gAMAwEAAhEDEQA/ABfFOv4f/9k="
#define TEST_GIF_2X1  "R0lGODlhAgABAPAAAAD/AAAAACH5BAAAAAAALAAAAAACAAEAAAICBAoAOw=="
#define TEST_CGBI_2X1                                                                                                  \
    "iVBORw0KGgoAAAAEQ2dCSVAAIAYsuHdmAAAADUlIRFIAAAACAAAAAQgGAAAA9CJ/igAAAANJREFUY2BgmxQxJAAAAAhJREFU+P+"                 \
    "foYGhAQBlw92wAAAAAElFTkSuQmCC"
#define TEST_ZLIB_RGB  "eJz7z8AAAAMAAQA="
#define TEST_ZLIB_RGBA "eJz7z8DQAAAEgAGA"
#define TEST_ZLIB_PNG                                                                                                  \
    "eJzrDPBz5+WS4mJgYOD19HAJAtKMIMzBBCQnlAffA1I8ni6OIRVzkn+cP8DAwMzIyHDy36T3QHEGT1c/l3VOCU0Azm0QjQ=="

static size_t
TestBase64Encode(const uint8_t *src, size_t n, char *out)
{
    static const char a[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    size_t o = 0;

    for (size_t i = 0; i < n; i += 3) {
        uint32_t v = (uint32_t)src[i] << 16 | (i + 1 < n ? (uint32_t)src[i + 1] << 8 : 0) | (i + 2 < n ? src[i + 2] : 0);

        out[o++] = a[v >> 18 & 63];
        out[o++] = a[v >> 12 & 63];
        out[o++] = i + 1 < n ? a[v >> 6 & 63] : '=';
        out[o++] = i + 2 < n ? a[v & 63] : '=';
    }
    out[o] = 0;
    return o;
}

static size_t
TestBase64Reference(const char *src, size_t len, uint8_t *dst, size_t cap)
{
    uint32_t acc = 0;
    unsigned acc_len = 0;
    size_t o = 0, i, pads = 0;

    if (len % 4) {
        return SIZE_MAX;
    }
    for (i = 0; i < len; i++) {
        const char *p = src[i] ? strchr("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/", src[i]) : NULL;

        if (!p) {
            if (src[i] != '=') {
                return SIZE_MAX;
            }
            break;
        }
        acc = (acc << 6 | (uint32_t)(p - "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/")) & 0xFFF;
        acc_len += 6;
        if (acc_len >= 8) {
            acc_len -= 8;
            if (o == cap) {
                return SIZE_MAX - 1;
            }
            dst[o++] = (uint8_t)(acc >> acc_len);
        }
    }
    if (acc_len > 4 || (acc & ((1u << acc_len) - 1))) {
        return SIZE_MAX;
    }
    for (size_t k = i; k < len; k++) {
        if (src[k] != '=') {
            return SIZE_MAX;
        }
        pads++;
    }
    if (i < len && pads != acc_len / 2) {
        return SIZE_MAX;
    }
    return o;
}

static void
TestStr(void)
{
    str s = STR("  key=value;rest \t"), a, b, rest, piece;
    str_buf buf = { 0 };
    uint64_t v;
    char cbuf[8];
    int pieces = 0;

    CHECK(StrEq(Str("abc", 3), STR("abc")) && !StrEq(STR("abc"), STR("abd")) && StrEq((str){ NULL, 0 }, STR("")));
    CHECK(StrEq(StrCstr("hi"), STR("hi")));
    CHECK(StrEqNoCase(STR("HeLLo"), STR("hello")) && !StrEqNoCase(STR("hello"), STR("hellp")));
    CHECK(StrEq(StrSlice(STR("abcdef"), 2, 4), STR("cd")) && StrEq(StrSlice(STR("abc"), 5, 9), STR("")));
    CHECK(StrEq(StrSlice(STR("abc"), 2, 1), STR("")));
    CHECK(StrEq(StrDrop(STR("abc"), 1), STR("bc")) && StrEq(StrDrop(STR("abc"), 9), STR("")));
    CHECK(StrEq(StrTake(STR("abc"), 2), STR("ab")) && StrEq(StrTake(STR("abc"), 9), STR("abc")));
    CHECK(StrEq(StrDropLast(STR("abc"), 1), STR("ab")) && StrEq(StrDropLast(STR("abc"), 9), STR("")));
    CHECK(StrStartsWith(STR("rgba:1"), STR("rgb")) && !StrStartsWith(STR("rg"), STR("rgb")));
    CHECK(StrStartsWith(STR(""), STR("")) && StrEndsWith(STR("a.png"), STR(".png")) && !StrEndsWith(STR("g"), STR("png")));
    CHECK(StrFind(STR("a;b;c"), ';') == 1 && StrFind(STR("abc"), ';') == STR_NPOS && StrFind(STR(""), 'a') == STR_NPOS);
    CHECK(StrFindLast(STR("a;b;c"), ';') == 3 && StrFindLast(STR("abc"), ';') == STR_NPOS);
    CHECK(StrFindAny(STR("abc,d"), STR(",;")) == 3 && StrFindAny(STR("abc"), STR(",;")) == STR_NPOS);
    CHECK(StrFindStr(STR("aaab"), STR("aab")) == 1 && StrFindStr(STR("abc"), STR("")) == 0);
    CHECK(StrFindStr(STR("ab"), STR("abc")) == STR_NPOS && StrFindStr(STR("xabcabc"), STR("cab")) == 3);
    CHECK(StrFindStr(STR("abc"), STR("c")) == 2 && StrFindStr(STR(""), STR("a")) == STR_NPOS);
    CHECK(StrContains(STR("a=b"), '=') && !StrContains(STR("ab"), '='));
    CHECK(StrEq(StrTrim(s), STR("key=value;rest")) && StrEq(StrTrimLeft(STR(" \nx ")), STR("x ")));
    CHECK(StrEq(StrTrimRight(STR(" x\r\n")), STR(" x")) && StrEq(StrTrim(STR(" \t ")), STR("")));
    CHECK(StrEq(StrTrimSet(STR("xxaxx"), STR("x")), STR("a")) && StrEq(StrTrimSet(STR("\0a"), STR(" ")), STR("\0a")));
    rest = STR("a;;b");
    CHECK(StrEq(StrChop(&rest, ';'), STR("a")) && StrEq(StrChop(&rest, ';'), STR("")));
    CHECK(StrEq(StrChop(&rest, ';'), STR("b")) && rest.len == 0 && StrEq(StrChop(&rest, ';'), STR("")));
    rest = STR("x:y:");
    while (StrSplit(&rest, ':', &piece)) {
        CHECK(StrEq(piece, pieces == 0 ? STR("x") : pieces == 1 ? STR("y") : STR("")));
        pieces++;
    }
    CHECK(pieces == 3);
    rest = STR("");
    pieces = 0;
    while (StrSplit(&rest, ':', &piece)) {
        pieces++;
    }
    CHECK(pieces == 1);
    CHECK(StrCut(STR("k=v=w"), '=', &a, &b) && StrEq(a, STR("k")) && StrEq(b, STR("v=w")));
    CHECK(!StrCut(STR("kv"), '=', &a, &b) && StrEq(a, STR("kv")) && StrEq(b, STR("")));
    CHECK(StrCutLast(STR("k=v=w"), '=', &a, &b) && StrEq(a, STR("k=v")) && StrEq(b, STR("w")));
    CHECK(StrDigit('7', 10) == 7 && StrDigit('f', 16) == 15 && StrDigit('F', 16) == 15 && StrDigit('a', 10) == -1);
    CHECK(StrParseInt(STR("1_000"), 10, UINT64_MAX, &v) && v == 1000);
    CHECK(StrParseInt(STR("+ff"), 16, 255, &v) && v == 255 && !StrParseInt(STR("100"), 16, 255, &v));
    CHECK(StrParseInt(STR("-0"), 10, 9, &v) && v == 0 && !StrParseInt(STR("-1"), 10, 9, &v));
    CHECK(!StrParseInt(STR(""), 10, 9, &v) && !StrParseInt(STR("_1"), 10, 9, &v) && !StrParseInt(STR("1_"), 10, 9, &v));
    CHECK(StrParseInt(STR("18446744073709551615"), 10, UINT64_MAX, &v) && v == UINT64_MAX);
    CHECK(!StrParseInt(STR("18446744073709551616"), 10, UINT64_MAX, &v));
    CHECK(StrParseDigits(STR("65535"), 65535, &v) && v == 65535 && !StrParseDigits(STR("65536"), 65535, &v));
    CHECK(!StrParseDigits(STR(""), 9, &v) && !StrParseDigits(STR("+1"), 9, &v) && !StrParseDigits(STR("1_0"), 99, &v));
    {
        /* Each byte and the length count, wherever the bytes are. */
        char text[41], moved[48];
        int same = 0, equal = 0;

        for (size_t n = 0; n < sizeof text; n++) {
            for (size_t i = 0; i < n; i++) {
                text[i] = (char)('a' + i % 26);
            }
            memcpy(moved + n % 8, text, n);
            same += StrHash((str){ text, n }) == StrHash((str){ moved + n % 8, n });
            for (size_t i = 0; i < n; i++) {
                uint64_t was = StrHash((str){ text, n });

                text[i] ^= 1;
                equal += StrHash((str){ text, n }) == was;
                text[i] ^= 1;
            }
            equal += n && StrHash((str){ text, n }) == StrHash((str){ text, n - 1 });
        }
        CHECK(same == sizeof text && !equal);
    }
    CHECK(StrToCstr(STR("abc"), cbuf, sizeof cbuf) && !strcmp(cbuf, "abc"));
    CHECK(!StrToCstr(STR("abcdefgh"), cbuf, sizeof cbuf) && !StrToCstr(STR("a\0b"), cbuf, sizeof cbuf));
    CHECK(StrBufAppend(&buf, STR("")) && buf.len == 0 && StrEq(StrBufView(&buf), STR("")));
    CHECK(StrBufExtend(&buf, 0) != NULL);
    CHECK(StrBufAppend(&buf, STR("ab")) && StrBufAppendByte(&buf, 'c') && StrEq(StrBufView(&buf), STR("abc")));
    CHECK(StrBufAppendFmt(&buf, "-%d-", 42) && StrEq(StrBufView(&buf), STR("abc-42-")));
    for (int i = 0; i < 100; i++) {
        CHECK(StrBufAppendFmt(&buf, "%08d", i));
    }
    CHECK(buf.len == 7 + 800 && !memcmp(buf.memory.base + buf.len - 8, "00000099", 8));
    CHECK(StrBufSet(&buf, STR("new")) && StrEq(StrBufView(&buf), STR("new")));
    StrBufClear(&buf);
    CHECK(buf.len == 0 && buf.memory.base && !buf.memory.used && !buf.memory.base[0]);
    CHECK(StrBufAppend(&buf, STR("again")) && StrEq(StrBufView(&buf), STR("again")));
    ArenaRelease(&buf.memory);
    buf.len = 0;
    CHECK(!buf.memory.base && StrEq(StrBufView(&buf), STR("")));
    TestArenaReserve(0);
    CHECK(!StrBufAppend(&buf, STR("x")) && buf.len == 0 && !StrBufAppendFmt(&buf, "%d", 1) && buf.len == 0);
    TestArenaReserve((size_t)64 << 30);
    CHECK(StrBufAppend(&buf, STR("x")) && buf.len == 1); /* It gets over it. */
    ArenaRelease(&buf.memory);
}

static bool
TestFormatIs(int cap, const char *fmt, ...)
{
    char got[700], want[700];
    va_list ap, again;
    int n, m;

    memset(got, '#', sizeof got);
    memset(want, '#', sizeof want);
    va_start(ap, fmt);
    va_copy(again, ap);
    n = stbsp_vsnprintf(got, cap, fmt, ap);
    m = vsnprintf(want, (size_t)cap, fmt, again);
    va_end(again);
    va_end(ap);
    return n == m && !strcmp(got, want) && got[cap] == '#';
}

/* Every kind of conversion the terminal uses, against the C library. */
static void
TestFormat(void)
{
    char wide[600];
    str_buf buf = { 0 };

    memset(wide, 'w', sizeof wide - 1);
    wide[sizeof wide - 1] = '\0';
    for (int cap = 1; cap < 640; cap += cap < 40 ? 1 : 37) {
        CHECK(TestFormatIs(cap, "%s/%.*s|%.*s", "omarchy", 5, "current/theme", 0, "x"));
        CHECK(TestFormatIs(cap, "\x1b[%u;%dH%c%%", 4294967295u, -2147483647 - 1, 'q'));
        CHECK(TestFormatIs(cap, "%02x%04X%08d%llu", 7, 0x1F, -42, 18446744073709551615ull));
        CHECK(TestFormatIs(cap, "%s", wide) && TestFormatIs(cap, "%.*s;%s", 520, wide, "end"));
    }

    /* A full buffer keeps its last byte, and the text goes in once it grows. */
    CHECK(StrBufAppend(&buf, STR("a")));
    while (buf.len < buf.memory.used) {
        CHECK(StrBufAppend(&buf, STR("a")));
    }
    CHECK(StrBufAppendFmt(&buf, "%s", "") && buf.memory.base[buf.len - 1] == 'a');
    CHECK(StrBufAppendFmt(&buf, "%d", 12345) && !memcmp(buf.memory.base + buf.len - 6, "a12345", 6));
    CHECK(StrBufAppendFmt(&buf, "%s", wide) && !memcmp(buf.memory.base + buf.len - 600, "5w", 2) && buf.memory.base[buf.len - 1] == 'w');
    ArenaRelease(&buf.memory);
}

static void
TestBase64(void)
{
    static const char alpha[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    static const char noise[] = "=\n -_.\x80\xff\0";
    char src[300];
    uint8_t want[300], got[300], raw[220];
    size_t n;
    uint8_t *out;

    out = TestUnb64Str((str){ "aGVs\nbG8", 8 }, &n);
    CHECK(out && n == 5 && !memcmp(out, "hello", 5));
    free(out);
    CHECK(!TestUnb64Str((str){ " \n", 2 }, &n));
    CHECK(!TestUnb64Str((str){ "", 0 }, &n));
    out = TestUnb64Str((str){ "/wAA/w", 6 }, &n);
    CHECK(out && n == 4 && !memcmp(out, "\xff\0\0\xff", 4));
    free(out);
    CHECK(SimdBase64Decode("A===", 4, got) == SIZE_MAX);
    CHECK(SimdBase64Decode("AB=A", 4, got) == SIZE_MAX);
    CHECK(SimdBase64Decode("AB==", 4, got) == SIZE_MAX);
    CHECK(SimdBase64Decode("AQ==", 4, got) == 1 && got[0] == 1);
    CHECK(SimdBase64Decode("====", 4, got) == SIZE_MAX);
    for (int iter = 0; iter < 20000; iter++) {
        size_t raw_len = TestRandom(sizeof raw), len, w, g;

        for (size_t i = 0; i < raw_len; i++) {
            raw[i] = (uint8_t)TestRandom(256);
        }
        len = TestBase64Encode(raw, raw_len, src);
        if (iter % 2) {
            int flips = 1 + TestRandom(3);

            for (int f = 0; f < flips && len; f++) {
                size_t at = TestRandom(len);

                src[at] = TestRandom(3) ? alpha[TestRandom(64)] : noise[TestRandom(sizeof noise - 1)];
            }
        }
        w = TestBase64Reference(src, len, want, sizeof want);
        g = SimdBase64Decode(src, len, got);
        CHECK(w == g);
        if (w == g && w < SIZE_MAX - 1) {
            CHECK(!memcmp(want, got, w));
        }
        if (iter % 2 == 0) {
            CHECK(g == raw_len && !memcmp(got, raw, raw_len));
        }
    }
    for (int iter = 0; iter < 20000; iter++) {
        static const char ws[] = " \n\r\t";
        char *messy = malloc(sizeof src * 44), *clean = malloc(sizeof src * 44);
        size_t raw_len = TestRandom(sizeof raw), len, m = 0, k = 0, w, g = SIZE_MAX;
        uint8_t *ref = malloc(sizeof src * 3 + 8);

        for (size_t i = 0; i < raw_len; i++) {
            raw[i] = (uint8_t)TestRandom(256);
        }
        len = TestBase64Encode(raw, raw_len, src);
        if (TestRandom(3) == 0) {
            while (len && src[len - 1] == '=') {
                len--;
            }
        }
        for (size_t i = 0; i < len; i++) {
            size_t gap = TestRandom(4) ? 0 : 1 + TestRandom(TestRandom(2) ? 2 : 40);

            for (size_t r = 0; r < gap && TestRandom(8); r++) {
                messy[m++] = ws[TestRandom(4)];
            }
            messy[m++] = src[i];
            if (TestRandom(40) == 0) {
                messy[m++] = TestRandom(2) ? '=' : noise[TestRandom(sizeof noise - 1)];
            }
        }
        if (TestRandom(4) == 0) {
            messy[m++] = '\n';
        }
        for (size_t i = 0; i < m; i++) {
            if (!memchr(ws, messy[i], 4) || !messy[i]) {
                clean[k++] = messy[i];
            }
        }
        while (k % 4) {
            clean[k++] = '=';
        }
        w = k ? TestBase64Reference(clean, k, ref, sizeof src * 3 + 8) : SIZE_MAX;
        {
            uint8_t *out2 = TestUnb64Str((str){ messy, m }, &g);

            CHECK((w == SIZE_MAX) == !out2);
            if (out2) {
                CHECK(g == w && !memcmp(out2, ref, w));
                free(out2);
            }
        }
        free(messy);
        free(clean);
        free(ref);
    }

}

static bool
TestSixelDecode(str body, sixel_params params, bitmap *out)
{
    *out = (bitmap){ 0 };
    return GraphicsSixelDecode(body, params, out);
}

static bool
TestImageDecode(str data, bitmap *out)
{
    arena scratch = { 0 };
    bool ok;

    *out = (bitmap){ 0 };
    ok = GraphicsImageDecode(data, &scratch, out);
    ArenaRelease(&scratch);
    if (!ok) {
        ArenaRelease(&out->memory);
    }
    return ok;
}

/* Every change of size has to keep what is drawn, and fill the rest. */
static void
TestSixelResize(void)
{
    static const uint8_t sizes[][2] = { { 1, 1 }, { 1, 6 }, { 5, 6 }, { 5, 9 }, { 12, 9 }, { 3, 9 }, { 3, 2 }, { 7, 11 } };
    uint32_t w = 0, h = 0;
    arena a = { 0 };

    for (size_t i = 0; i < sizeof sizes / sizeof *sizes; i++) {
        uint32_t nw = sizes[i][0], nh = sizes[i][1], bad = 0, *pix;

        CHECK(GraphicsSixelResize(&a, w, h, nw, nh, 7));
        pix = (uint32_t *)a.base;
        for (uint32_t y = 0; y < nh; y++) {
            for (uint32_t x = 0; x < nw; x++) {
                bad += pix[y * nw + x] != (x < w && y < h ? 1000 * y + x + 100 : 7);
                pix[y * nw + x] = 1000 * y + x + 100;
            }
        }
        CHECK(!bad);
        w = nw;
        h = nh;
    }
    ArenaRelease(&a);
}

static void
TestSixel(void)
{
    color pal[256];
    sixel_params params = { .transparent = true, .max_w = VT_SIXEL_MAX_DIM, .max_h = VT_SIXEL_MAX_DIM, .palette = pal,
                            .registers = 256 };
    static const char *const bodies[] = { "#1~~~~-#2!10~", "\"1;1;30;20#3!40?", "#0;2;100;0;0~~$~~-~-~",
                                          "!700~-!3~$!2000?~", "\"1;1;3;3!9~" };
    bool transparent;
    bitmap b;

    GraphicsSixelDefaultPalette(pal);
    CHECK(TestSixelDecode((str){ "#1;2;100;0;0~-", 14 }, params, &b));
    CHECK(b.width >= 1 && b.height >= 6 && b.rgba[0] == 255 && b.rgba[1] == 0);
    ArenaRelease(&b.memory);

    params.transparent = false;
    GraphicsSixelDefaultPalette(pal);
    CHECK(TestSixelDecode((str){ "#1;2;100;0;0@$#2;2;0;100;0A", 27 }, params, &b));
    CHECK(!memcmp(b.rgba, "\xff\0\0\xff", 4));
    CHECK(!memcmp(b.rgba + b.width * 4, "\0\xff\0\xff", 4));
    CHECK(!memcmp(b.rgba + b.width * 2 * 4, "\0\0\0\xff", 4));
    ArenaRelease(&b.memory);

    for (size_t i = 0; i < sizeof bodies / sizeof *bodies; i++) {
        str body = { bodies[i], strlen(bodies[i]) };
        bitmap m = GraphicsSixelMeasure(body, params);

        CHECK(TestSixelDecode(body, params, &b));
        CHECK(b.width == m.width && b.height == m.height);
        ArenaRelease(&b.memory);
    }

    /* Repeats give what as many of the same do, also where they run out of room. */
    for (int step = 0; step < 200; step++) {
        char packed[256], plain[4096];
        size_t pn = 0, n = 0;
        bitmap want;
        bool ok;

        params.transparent = TestRandom(2);
        params.max_w = 1 + TestRandom(90);
        params.max_h = 1 + TestRandom(40);
        for (int k = 0; k < 20; k++) {
            uint32_t count = 1 + TestRandom(40), what = TestRandom(8);

            if (what < 2) {
                n += (size_t)stbsp_snprintf(packed + n, 8, what ? "-" : "$");
                pn += (size_t)stbsp_snprintf(plain + pn, 8, what ? "-" : "$");
                continue;
            }
            n += (size_t)stbsp_snprintf(packed + n, 16, "#%u!%u%c", what, count, 0);
            packed[n - 1] = (char)(0x3F + (TestRandom(4) ? TestRandom(64) : 0));
            pn += (size_t)stbsp_snprintf(plain + pn, 16, "#%u", what);
            memset(plain + pn, packed[n - 1], count);
            pn += count;
        }
        GraphicsSixelDefaultPalette(pal);
        ok = TestSixelDecode((str){ packed, n }, params, &b);
        ok = TestSixelDecode((str){ plain, pn }, params, &want) && ok;
        CHECK(ok && b.width == want.width && b.height == want.height && !memcmp(b.rgba, want.rgba, (size_t)b.width * b.height * 4));
        ArenaRelease(&b.memory);
        ArenaRelease(&want.memory);
    }
    params = (sixel_params){ .max_w = VT_SIXEL_MAX_DIM, .max_h = VT_SIXEL_MAX_DIM, .palette = pal, .registers = 256 };

    TestArenaReserve(1 << 20);
    CHECK(TestSixelDecode(STR("\"1;1;500;500!500?"), params, &b) && b.width == 500);
    ArenaRelease(&b.memory);
    CHECK(!TestSixelDecode(STR("\"1;1;600;500?"), params, &b));
    ArenaRelease(&b.memory);
    CHECK(!TestSixelDecode(STR("\"1;1;500;500?-!600~"), params, &b));
    ArenaRelease(&b.memory);
    TestArenaReserve((size_t)64 << 30);

    GraphicsSixelDefaultPalette(pal);
    CHECK(TestSixelDecode((str){ "#0;2;16843010;4294967295;100~", 29 }, params, &b));
    CHECK(!memcmp(b.rgba, "\xff\xff\xff\xff", 4));
    ArenaRelease(&b.memory);
    CHECK(GraphicsSixelScale100(0) == 0 && GraphicsSixelScale100(50) == 127 && GraphicsSixelScale100(100) == 255);

    CHECK(GraphicsSixelHeader((str){ "\x1bP0;1;0q#1", 10 }, &transparent) == 8 && transparent);
    CHECK(GraphicsSixelHeader((str){ "\x1bPq", 3 }, &transparent) == 3 && !transparent);
    CHECK(!GraphicsSixelHeader((str){ "\x1bP1$r", 5 }, &transparent));
}

static kitty_store
TestStore(void)
{
    return (kitty_store){ .cell_w = 1, .cell_h = 1 };
}

static size_t
TestJobs(const kitty_store *s)
{
    size_t n = 0;

    for (size_t i = 0; i < KITTY_MAX_JOBS; i++) {
        n += s->jobs[i].thread.fn != NULL;
    }
    return n;
}

static kitty_fed
TestKittyFeed(kitty_store *s, const char *seq, kitty_cursor cursor, uint16_t cols, uint16_t rows, uint8_t which)
{
    return GraphicsKittyStoreFeed(s, (str){ seq, strlen(seq) }, cursor, cols, rows, which, NULL);
}

static bool
TestReplyIs(const kitty_store *s, const char *want)
{
    return s->reply_len == strlen(want) && !memcmp(s->reply, want, s->reply_len);
}

static bool
TestReplyHas(const kitty_store *s, const char *needle)
{
    char buf[sizeof s->reply + 1];

    memcpy(buf, s->reply, s->reply_len);
    buf[s->reply_len] = 0;
    return strstr(buf, needle) != NULL;
}

static bool
TestPixels(const kitty_image *img, const char *want, size_t n)
{
    return img && img->rgba && (size_t)img->width * img->height * 4 == n && !memcmp(img->rgba, want, n);
}

static uint8_t *
TestUnb64(const char *b64, size_t *n)
{
    return TestUnb64Str((str){ b64, strlen(b64) }, n);
}

static kitty_image
TestImage(uint32_t w, uint32_t h)
{
    kitty_image img = { .width = w, .height = h };

    img.rgba = ArenaPush(&img.pixels, (size_t)w * h * 4);
    memset(img.rgba, 255, (size_t)w * h * 4);
    return img;
}

static kitty_command
TestParse(const char *seq)
{
    kitty_command cmd;

    GraphicsKittyParse((str){ seq, strlen(seq) }, &cmd);
    return cmd;
}

static int
TestDecodeCommand(kitty_command cmd, bitmap *out)
{
    kitty_pending pend = { .memory = TestArenaOf(cmd.payload.ptr, cmd.payload.len), .cmd = cmd };

    pend.cmd.payload.ptr = (const char *)pend.memory.base;
    return GraphicsKittyDecodePending(pend, out) ? 0 : -1;
}

static bool
TestFinishDecodes(kitty_store *s)
{
    for (size_t i = 0; i < KITTY_MAX_JOBS; i++) {
        while (s->jobs[i].thread.fn && !__atomic_load_n(&s->jobs[i].done, __ATOMIC_ACQUIRE)) {
            PlatformThreadYield();
        }
    }
    return GraphicsKittyStoreCollectDecoded(s);
}

static void
TestKittyParse(void)
{
    kitty_command cmd = TestParse("\x1b_Ga=T,f=24,i=3,o=z,S=69;QQ\x1b\\");
    uint32_t v;

    CHECK(cmd.action == 'T' && cmd.place.image_id == 3 && cmd.format == 24 && cmd.compression == 'z' && cmd.data_size == 69);
    CHECK(cmd.payload.len == 2 && !memcmp(cmd.payload.ptr, "QQ", 2) && !cmd.more);
    cmd = TestParse("a=p,i=1_0,c=+3,r=4294967296,f=x");
    CHECK(cmd.place.image_id == 10 && cmd.place.size.cols == 0 && cmd.place.size.rows == 0 && cmd.format == 32 && !cmd.payload.len);
    CHECK(GraphicsKittyDiacriticValue(0x0305, &v) && v == 0);
    CHECK(GraphicsKittyDiacriticValue(0x1D244, &v) && v == 296);
    CHECK(!GraphicsKittyDiacriticValue(0x0306, &v));
}

/* Whether data inflates to want, or for NULL to anything. What fails leaves data alone. */
static bool
TestInflates(const uint8_t *data, size_t len, const kitty_command *cmd, const char *want)
{
    arena memory = TestArenaOf(data, len);
    str raw = { (const char *)memory.base, len };
    bool ok = GraphicsKittyInflate(&memory, &raw, cmd);

    CHECK(ok ? raw.ptr == (const char *)memory.base : raw.len == len && !memcmp(raw.ptr, data, len));
    ok = ok && (!want || (raw.len == 4 && !memcmp(raw.ptr, want, 4)));
    ArenaRelease(&memory);
    return ok;
}

static void
TestKittyDecode(void)
{
    static const struct {
        const char *b64;
        uint32_t w;
        uint8_t rgb[3];
    } cases[] = {
        { TEST_PNG_1X1, 1, { 255, 0, 0 } },
        { TEST_JPEG_2X1, 2, { 254, 0, 0 } },
        { TEST_GIF_2X1, 2, { 0, 255, 0 } },
        { "iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGP4z8AAAAMBAQA2/pLvAAAAAElFTkSuQmCC", 1, { 255, 0, 0 } },
    };
    static const char *const zlib[] = {
        "f=24,s=1,v=1,o=z;" TEST_ZLIB_RGB,     "f=32,s=1,v=1,o=z;" TEST_ZLIB_RGBA,
        "f=100,o=z,S=69;" TEST_ZLIB_PNG,       "f=32,s=1,v=1,o=z;eAEBBAD7//8AAIAEgAGA",
        "f=32,s=1,v=1,o=z;eAH7z8DQAAAEgAGA",  "f=32,s=1,v=1,o=z;eNr7z8DQAAAEgAGA",
    };
    static const char *const bad[] = {
        "f=24,s=1,v=1,o=z;" TEST_ZLIB_RGBA,         "f=32,s=2,v=1,o=z;" TEST_ZLIB_RGBA,
        "f=32,s=10000,v=10000,o=z;" TEST_ZLIB_RGBA, "f=32,s=10001,v=1,o=z;" TEST_ZLIB_RGBA,
        "f=32,o=z;" TEST_ZLIB_RGBA,                 "f=32,s=1,v=1,o=x;" TEST_ZLIB_RGBA,
        "f=100,o=z;" TEST_ZLIB_PNG,                 "f=100,o=z,S=68;" TEST_ZLIB_PNG,
        "f=100,o=z,S=70;" TEST_ZLIB_PNG,            "f=100,o=z,S=335544321;" TEST_ZLIB_PNG,
    };
    const char *dynamic = "f=32,s=128,v=256,o=z;eJztwwENAAAMAiCjv7k+CGw0uaqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqqr+ATOmizI=";
    kitty_command cmd = { .compression = 'z', .width = 1, .height = 1, .format = 32 };
    uint8_t *valid, *raw;
    size_t n, len;
    bitmap b;

    CHECK(!TestDecodeCommand(TestParse("a=T,f=24,s=1,v=1;/wAA"), &b));
    CHECK(b.width == 1 && b.height == 1 && !memcmp(b.rgba, "\xff\0\0\xff", 4));
    ArenaRelease(&b.memory);
    CHECK(!TestDecodeCommand(TestParse("a=T,f=100;" TEST_PNG_1X1), &b));
    CHECK(b.width == 1 && b.height == 1 && b.rgba[0] == 255 && b.rgba[1] == 0 && b.rgba[2] == 0);
    ArenaRelease(&b.memory);
    CHECK(!TestDecodeCommand(TestParse("a=T;" TEST_PNG_1X1), &b));
    CHECK(b.width == 1 && b.rgba[0] == 255);
    ArenaRelease(&b.memory);

    for (size_t i = 0; i < sizeof cases / sizeof *cases; i++) {
        raw = TestUnb64(cases[i].b64, &n);
        CHECK(TestImageDecode((str){ (const char *)raw, n }, &b));
        CHECK(b.width == cases[i].w && b.height == 1);
        for (size_t p = 0; p < (size_t)b.width * 4; p += 4) {
            for (int c = 0; c < 3; c++) {
                CHECK(abs((int)b.rgba[p + c] - cases[i].rgb[c]) <= 2);
            }
            CHECK(b.rgba[p + 3] == 255);
        }
        ArenaRelease(&b.memory);
        free(raw);
    }
    CHECK(!TestImageDecode((str){ "not an image", 12 }, &b));
    raw = TestUnb64("R0lGODlhAgABAIABAP8AAAD/ACwAAAAAAQABAAACAkQBADs=", &n);
    CHECK(TestImageDecode((str){ (const char *)raw, n }, &b));
    CHECK(!memcmp(b.rgba, "\xff\0\0\xff\0\xff\0\xff", 8));
    ArenaRelease(&b.memory);
    free(raw);

    raw = TestUnb64(TEST_CGBI_2X1, &n);
    CHECK(TestImageDecode((str){ (const char *)raw, n }, &b));
    CHECK(b.width == 2 && !memcmp(b.rgba, "\xff\0\0\xff\0\xff\0\x80", 8));
    ArenaRelease(&b.memory);
    free(raw);
    raw = TestUnb64(TEST_JPEG_2X1, &n);
    CHECK(n > 2 && raw[n - 2] == 0xFF && raw[n - 1] == 0xD9);
    CHECK(TestImageDecode((str){ (const char *)raw, n - 2 }, &b));
    CHECK(b.width == 2 && b.rgba[0] > 250 && b.rgba[1] < 5 && b.rgba[3] == 255);
    ArenaRelease(&b.memory);
    free(raw);

    for (size_t i = 0; i < sizeof zlib / sizeof *zlib; i++) {
        cmd = TestParse(zlib[i]);
        CHECK(!TestDecodeCommand(cmd, &b));
        CHECK(b.width == 1 && b.height == 1 && b.rgba[0] == 255 && b.rgba[1] == 0 && b.rgba[2] == 0);
        CHECK(b.rgba[3] == (cmd.format == 32 ? 128 : 255));
        ArenaRelease(&b.memory);
    }
    CHECK(!TestDecodeCommand(TestParse(dynamic), &b));
    CHECK(b.width == 128 && b.height == 256);
    for (size_t p = 0; p < (size_t)128 * 256 * 4; p += 4) {
        if (memcmp(b.rgba + p, "\xff\0\0\x80", 4)) {
            CHECK(!"dynamic block pixel");
            break;
        }
    }
    ArenaRelease(&b.memory);

    cmd = (kitty_command){ .compression = 'z', .width = 1, .height = 1, .format = 32 };
    valid = TestUnb64(TEST_ZLIB_RGBA, &len);
    for (size_t k = 0; k < len; k++) {
        CHECK(!TestInflates(valid, k, &cmd, NULL));
    }
    {
        size_t at[] = { 0, 1, 2, len - 1 };

        for (size_t k = 0; k < 4; k++) {
            valid[at[k]] ^= 1;
            CHECK(!TestInflates(valid, len, &cmd, NULL));
            valid[at[k]] ^= 1;
        }
    }
    raw = TestUnb64(TEST_ZLIB_RGBA, &n);
    raw[1] = 0xbb;
    CHECK(!TestInflates(raw, len, &cmd, NULL));
    free(raw);
    raw = malloc(len + 1);
    memcpy(raw, valid, len);
    raw[len] = 0;
    CHECK(!TestInflates(raw, len + 1, &cmd, NULL));
    CHECK(TestInflates(raw, len, &cmd, "\xff\0\0\x80"));
    free(raw);
    free(valid);
    for (size_t i = 0; i < sizeof bad / sizeof *bad; i++) {
        CHECK(TestDecodeCommand(TestParse(bad[i]), &b) == -1);
    }
}

/* zlib data without compression. */
static size_t
TestZlibStored(const uint8_t *src, size_t len, uint8_t *dst)
{
    uint32_t a = 1, b = 0;
    size_t o = 2;

    memcpy(dst, "\x78\x01", 2);
    for (size_t i = 0; i < len || !i;) {
        size_t n = MIN(len - i, 65535);

        dst[o++] = i + n == len;
        dst[o++] = (uint8_t)n;
        dst[o++] = (uint8_t)(n >> 8);
        dst[o++] = (uint8_t)~n;
        dst[o++] = (uint8_t)(~n >> 8);
        memcpy(dst + o, src + i, n);
        o += n;
        i += n;
    }
    for (size_t i = 0; i < len; i++) {
        a = (a + src[i]) % 65521;
        b = (b + a) % 65521;
    }
    NumPutBe32(dst + o, b << 16 | a);
    return o + 4;
}

/* An image that turns out too large for the cache is dropped, with its placement. */
static void
TestKittyTooLarge(void)
{
    for (int async = 0; async < 2; async++) {
        kitty_store s = TestStore();

        s.async_decode = async;
        TestKittyFeed(&s, "\x1b_Ga=T,f=24,s=1,v=1,i=1,q=2;/wAA\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
        CHECK(s.images_len == 1 && s.placements_len == 1);
        s.max_cache_bytes = 1;
        GraphicsKittyStoreDecodeVisible(&s, 0, 0, 4);
        TestFinishDecodes(&s);
        CHECK(!s.images_len && !s.placements_len);
        GraphicsKittyStoreRelease(&s);
        CHECK(!TestArenasOpen());
    }
}

/* Memory that runs out at any point only costs the image, and none of it leaks. */
static void
TestKittyMemoryFailures(void)
{
    enum { SIDE = 300, STEP = 128 << 10 };
    static const struct {
        const char *header;
        size_t      bytes; /* per pixel */
        bool        zlib;
    } kinds[] = {
        { "a=T,f=24,s=300,v=300,i=1,q=2", 3, false },
        { "a=T,f=32,s=300,v=300,i=1,q=2", 4, false },
        { "a=T,f=24,s=300,v=300,o=z,i=1,q=2", 3, true },
        { "a=T,f=32,s=300,v=300,o=z,i=1,q=2", 4, true },
    };
    uint8_t *px = malloc(SIDE * SIDE * 4), *z = malloc(SIDE * SIDE * 4 + 1024);
    char *seq = malloc(SIDE * SIDE * 6 + 2048);

    for (size_t i = 0; i < SIDE * SIDE * 4; i++) {
        px[i] = (uint8_t)(i * 7 + i / 251);
    }
    for (size_t k = 0; k < 2 * sizeof kinds / sizeof *kinds; k++) {
        size_t raw = SIDE * SIDE * kinds[k / 2].bytes, at = strlen(kinds[k / 2].header);
        size_t n = kinds[k / 2].zlib ? TestZlibStored(px, raw, z) : raw;
        int failed = 0, drawn = 0;

        memcpy(seq, kinds[k / 2].header, at);
        seq[at++] = ';';
        n = at + TestBase64Encode(kinds[k / 2].zlib ? z : px, n, seq + at);
        for (size_t reserve = STEP; drawn < 2 && reserve < 64 * STEP; reserve += STEP) {
            kitty_store s = TestStore();
            const kitty_image *img;
            size_t open;

            s.async_decode = k % 2;
            TestArenaReserve(reserve);
            open = TestArenasOpen(); /* Blocks that are not ours can have that size too. */
            GraphicsKittyStoreFeed(&s, (str){ seq, n }, (kitty_cursor){ 0 }, 8, 8, 0, NULL);
            CHECK(!s.chunks.base && !s.assembling);
            GraphicsKittyStoreDecodeVisible(&s, 0, 0, 8);
            TestFinishDecodes(&s);
            img = GraphicsKittyStoreFind(&s, 1);
            CHECK(img ? s.placements_len == 1 : !s.images_len && !s.placements_len);
            if (img) {
                CHECK(img->rgba && img->width == SIDE && img->rgba[0] == px[0] && img->rgba[4] == px[kinds[k / 2].bytes]);
                drawn++;
            } else {
                CHECK(!drawn);
                failed++;
            }
            GraphicsKittyStoreRelease(&s);
            CHECK(TestArenasOpen() == open);
            TestArenaReserve((size_t)64 << 30);
        }
        CHECK(failed && drawn);
    }
    free(px);
    free(z);
    free(seq);
}

static void
TestKittyLazy(void)
{
    static const struct {
        const char *header;
        const char *payload;
        uint8_t alpha;
    } fixtures[] = {
        { "f=24,s=1,v=1", TEST_ZLIB_RGB, 255 },
        { "f=32,s=1,v=1", TEST_ZLIB_RGBA, 128 },
        { "f=100,S=69", TEST_ZLIB_PNG, 255 },
    };
    uint8_t *jpeg, *padded;
    char *big_b64, *big_seq, buf[512];
    size_t n;
    kitty_store s;

    jpeg = TestUnb64(TEST_JPEG_2X1, &n);
    padded = malloc(n + 4 + 12000);
    memcpy(padded, jpeg, 2);
    memcpy(padded + 2, "\xff\xfe", 2);
    padded[4] = 12002 >> 8;
    padded[5] = 12002 & 0xFF;
    memset(padded + 6, 'x', 12000);
    memcpy(padded + 6 + 12000, jpeg + 2, n - 2);
    big_b64 = malloc((n + 4 + 12000) / 3 * 4 + 8);
    TestBase64Encode(padded, n + 4 + 12000, big_b64);
    big_seq = malloc(strlen(big_b64) + 64);
    sprintf(big_seq, "\x1b_Ga=T,f=100,i=4,q=2;%s\x1b\\", big_b64);
    {
        const char *seqs[] = {
            "\x1b_Ga=T,f=100,i=1,q=2;" TEST_JPEG_2X1 "\x1b\\",
            "\x1b_Ga=T,f=100,i=2,q=2;" TEST_GIF_2X1 "\x1b\\",
            "\x1b_Ga=T,f=100,i=3,q=2;" TEST_CGBI_2X1 "\x1b\\",
            big_seq,
            "\x1b_Ga=T,f=100,o=z,S=69,i=5,q=2;" TEST_ZLIB_PNG "\x1b\\",
        };

        s = TestStore();
        for (int k = 0; k < 5; k++) {
            TestKittyFeed(&s, seqs[k], (kitty_cursor){ .row = (uint16_t)k }, 8, 8, 0);
        }
        for (uint32_t id = 1; id <= 5; id++) {
            const kitty_image *img = GraphicsKittyStoreFind(&s, id);

            CHECK(img && img->pending.memory.base && !img->rgba && img->width && img->height);
        }
        CHECK(GraphicsKittyStoreFind(&s, 5)->pending.cmd.compression == 'z');
        CHECK(GraphicsKittyStoreFind(&s, 4)->width == 2);
        GraphicsKittyStoreDecodeVisible(&s, 0, 0, 8);
        for (uint32_t id = 1; id <= 5; id++) {
            const kitty_image *img = GraphicsKittyStoreFind(&s, id);

            CHECK(img && !img->pending.memory.base && img->rgba);
        }
        GraphicsKittyStoreRelease(&s);
    }
    free(jpeg);
    free(padded);
    free(big_b64);
    free(big_seq);

    for (size_t f = 0; f < 3; f++) {
        size_t plen = strlen(fixtures[f].payload);

        for (size_t split = 0; split < plen; split++) {
            const kitty_image *img;
            size_t cost;

            s = TestStore();
            stbsp_snprintf(buf, sizeof buf, "a=T,%s,o=z,i=7,p=3,m=1;%.*s", fixtures[f].header, (int)split, fixtures[f].payload);
            TestKittyFeed(&s, buf, (kitty_cursor){ 0 }, 8, 8, 0);
            CHECK(s.assembling);
            stbsp_snprintf(buf, sizeof buf, "m=0;%s", fixtures[f].payload + split);
            TestKittyFeed(&s, buf, (kitty_cursor){ 0 }, 8, 8, 0);
            CHECK(!s.assembling);
            CHECK(TestReplyIs(&s, "\x1b_Gi=7,p=3;OK\x1b\\"));
            img = GraphicsKittyStoreFind(&s, 7);
            CHECK(img && img->width == 1 && img->height == 1 && img->pending.memory.base && !img->rgba);
            cost = GraphicsKittyStoreCacheBytes(&s);
            GraphicsKittyStoreDecodeVisible(&s, 0, -10, 4);
            CHECK(GraphicsKittyStoreFind(&s, 7)->pending.memory.base);
            GraphicsKittyStoreDecodeVisible(&s, 0, 0, 4);
            img = GraphicsKittyStoreFind(&s, 7);
            CHECK(img && !img->pending.memory.base);
            CHECK(TestPixels(img, (const char[]){ (char)255, 0, 0, (char)fixtures[f].alpha }, 4));
            CHECK(cost == GraphicsKittyStoreCacheBytes(&s));
            GraphicsKittyStoreRelease(&s);
        }
    }

    s = TestStore();
    {
        static const char *const invalid[] = {
            "f=100,o=z,S=69;AAAA",
            "f=100,o=z;" TEST_ZLIB_PNG,
            "f=32,o=z;" TEST_ZLIB_RGBA,
            "f=32,s=1,v=1,o=x;" TEST_ZLIB_RGBA,
        };

        for (size_t i = 0; i < 4; i++) {
            size_t len = strlen(invalid[i]);
            arena owned = TestArenaOf(invalid[i], len);
            kitty_command cmd;
            kitty_image img;

            GraphicsKittyParse((str){ (const char *)owned.base, len }, &cmd);
            CHECK(!GraphicsKittyStoreLoad(&s, &cmd, owned, &img));
        }
    }
    TestKittyFeed(&s, "a=T,f=32,s=1,v=1,o=z,i=7;AAAA", (kitty_cursor){ 0 }, 8, 8, 0);
    GraphicsKittyStoreDecodeVisible(&s, 0, 0, 4);
    CHECK(!GraphicsKittyStoreFind(&s, 7) && !s.placements_len);
    TestKittyFeed(&s, "a=T,f=32,s=1,v=1,o=z,i=7;" TEST_ZLIB_RGBA, (kitty_cursor){ 0 }, 8, 8, 0);
    GraphicsKittyStoreDecodeVisible(&s, 0, 0, 4);
    CHECK(TestPixels(GraphicsKittyStoreFind(&s, 7), "\xff\0\0\x80", 4));
    TestKittyFeed(&s, "a=q,o=x,i=8;", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(TestReplyIs(&s, "\x1b_Gi=8;EINVAL:unsupported compression\x1b\\"));
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    TestKittyFeed(&s, "\x1b_Ga=T,f=100,i=1,q=2;" TEST_PNG_1X1 "\x1b\\", (kitty_cursor){ .row = 1 }, 8, 4, 0);
    TestKittyFeed(&s, "\x1b_Ga=t,f=100,i=2,q=2;" TEST_PNG_1X1 "\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    CHECK(GraphicsKittyStoreFind(&s, 1)->width == 1 && GraphicsKittyStoreFind(&s, 1)->pending.memory.base);
    GraphicsKittyStoreDecodeVisible(&s, 0, -10, 4);
    CHECK(GraphicsKittyStoreFind(&s, 1)->pending.memory.base);
    GraphicsKittyStoreDecodeVisible(&s, 0, 0, 4);
    CHECK(!GraphicsKittyStoreFind(&s, 1)->pending.memory.base && GraphicsKittyStoreFind(&s, 1)->rgba[0] == 255);
    CHECK(GraphicsKittyStoreFind(&s, 2)->pending.memory.base);
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    TestKittyFeed(&s, "\x1b_Ga=T,f=32,s=1,v=1,i=1;AAAA\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    CHECK(GraphicsKittyStoreFind(&s, 1));
    GraphicsKittyStoreDecodeVisible(&s, 0, 0, 4);
    CHECK(!GraphicsKittyStoreFind(&s, 1) && !s.placements_len);
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    {
        uint8_t png[33];
        char b64[48];

        memcpy(png, "\x89PNG\r\n\x1a\n\x00\x00\x00\x0dIHDR", 16);
        NumPutBe32(png + 16, IMAGE_MAX_DIMENSION + 1);
        NumPutBe32(png + 20, 1);
        memcpy(png + 24, "\x08\x06\x00\x00\x00\x00\x00\x00\x00", 9);
        TestBase64Encode(png, sizeof png, b64);
        stbsp_snprintf(buf, sizeof buf, "\x1b_Ga=T,f=100,i=9;%s\x1b\\", b64);
        TestKittyFeed(&s, buf, (kitty_cursor){ 0 }, 8, 8, 0);
        CHECK(TestReplyHas(&s, "EINVAL") && !GraphicsKittyStoreFind(&s, 9));
    }
    GraphicsKittyStoreRelease(&s);
}

static void
TestKittyAsync(void)
{
    static const char *const seqs[] = {
        "\x1b_Ga=T,f=100,i=1,q=2;" TEST_PNG_1X1 "\x1b\\",
        "\x1b_Ga=T,f=32,s=1,v=1,o=z,i=2,q=2;" TEST_ZLIB_RGBA "\x1b\\",
        "\x1b_Ga=T,f=24,s=1,v=1,i=3,q=2;/wAA\x1b\\",
    };
    kitty_store sync, as, s;
    char buf[96];
    uint32_t last = 20 + KITTY_MAX_JOBS;

    sync = TestStore();
    as = TestStore();
    as.async_decode = true;
    for (uint16_t row = 0; row < 3; row++) {
        TestKittyFeed(&sync, seqs[row], (kitty_cursor){ .row = row }, 8, 4, 0);
        TestKittyFeed(&as, seqs[row], (kitty_cursor){ .row = row }, 8, 4, 0);
    }
    GraphicsKittyStoreDecodeVisible(&sync, 0, 0, 4);
    GraphicsKittyStoreDecodeVisible(&as, 0, 0, 4);
    for (size_t i = 0; i < as.images_len; i++) {
        CHECK(!as.images[i].pending.memory.base);
    }
    CHECK(TestJobs(&as) == 3);
    CHECK(TestFinishDecodes(&as));
    CHECK(!TestJobs(&as) && sync.images_len == as.images_len);
    for (size_t i = 0; i < sync.images_len; i++) {
        const kitty_image *want = &sync.images[i];
        const kitty_image *got = GraphicsKittyStoreFind(&as, want->id);

        CHECK(got && got->width == want->width && got->height == want->height);
        CHECK(got && TestPixels(got, (const char *)want->rgba, (size_t)want->width * want->height * 4));
    }
    GraphicsKittyStoreRelease(&sync);
    GraphicsKittyStoreRelease(&as);

    s = TestStore();
    s.async_decode = true;
    TestKittyFeed(&s, "\x1b_Ga=T,f=100,i=5,q=2;" TEST_PNG_1X1 "\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    GraphicsKittyStoreDecodeVisible(&s, 0, 0, 4);
    TestKittyFeed(&s, "\x1b_Ga=d,d=I,i=5,q=2;\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    CHECK(!GraphicsKittyStoreFind(&s, 5));
    CHECK(TestFinishDecodes(&s));
    CHECK(!GraphicsKittyStoreFind(&s, 5));
    TestKittyFeed(&s, "\x1b_Ga=T,f=24,s=1,v=1,i=6,q=2;/wAA\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    GraphicsKittyStoreDecodeVisible(&s, 0, 0, 4);
    TestKittyFeed(&s, "\x1b_Ga=T,f=24,s=1,v=1,i=6,q=2;AP8A\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    TestFinishDecodes(&s);
    GraphicsKittyStoreDecodeVisible(&s, 0, 0, 4);
    TestFinishDecodes(&s);
    CHECK(TestPixels(GraphicsKittyStoreFind(&s, 6), "\0\xff\0\xff", 4));
    stbsp_snprintf(buf, sizeof buf, "\x1b_Ga=T,f=100,i=7,q=2;%.40s\x1b\\", TEST_PNG_1X1);
    TestKittyFeed(&s, buf, (kitty_cursor){ 0 }, 8, 4, 0);
    GraphicsKittyStoreDecodeVisible(&s, 0, 0, 4);
    TestFinishDecodes(&s);
    CHECK(!GraphicsKittyStoreFind(&s, 7));
    TestKittyFeed(&s, "\x1b_Ga=d,d=A,q=2;\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    for (uint32_t k = 0; k <= KITTY_MAX_JOBS; k++) {
        stbsp_snprintf(buf, sizeof buf, "\x1b_Ga=T,f=24,s=1,v=1,i=%u,q=2;/wAA\x1b\\", 20 + k);
        TestKittyFeed(&s, buf, (kitty_cursor){ .row = (uint16_t)(k % 4) }, 8, 4, 0);
    }
    GraphicsKittyStoreDecodeVisible(&s, 0, 0, 4);
    CHECK(GraphicsKittyStoreFind(&s, last) && GraphicsKittyStoreFind(&s, last)->pending.memory.base);
    for (uint32_t k = 0; k < KITTY_MAX_JOBS; k++) {
        stbsp_snprintf(buf, sizeof buf, "\x1b_Ga=d,d=I,i=%u,q=2;\x1b\\", 20 + k);
        TestKittyFeed(&s, buf, (kitty_cursor){ 0 }, 8, 4, 0);
    }
    CHECK(TestFinishDecodes(&s));
    GraphicsKittyStoreDecodeVisible(&s, 0, 0, 4);
    TestFinishDecodes(&s);
    CHECK(TestPixels(GraphicsKittyStoreFind(&s, last), "\xff\0\0\xff", 4));
    GraphicsKittyStoreRelease(&s);
}

static void
TestKittyPlacements(void)
{
    uint8_t rgba[32];
    char b64[64], buf[256];
    kitty_store s;
    kitty_fed fed;
    kitty_cursor cursor = { .row = 1, .col = 2 };
    kitty_image img = { .id = 1, .width = 4, .height = 2 };
    kitty_placement p = { .image_id = 1, .size.cols = 3 };
    uint64_t w, h;

    memset(rgba, 255, sizeof rgba);
    TestBase64Encode(rgba, sizeof rgba, b64);
    s = TestStore();
    stbsp_snprintf(buf, sizeof buf, "\x1b_Ga=T,f=32,s=4,v=2,i=7,q=2;%s\x1b\\", b64);
    GraphicsKittyStoreSetCellSize(&s, 2, 1);
    fed = TestKittyFeed(&s, buf, cursor, 20, 20, 0);
    CHECK(fed.moved && fed.cursor.row == 3 && fed.cursor.col == 4);
    CHECK(GraphicsKittyStoreFind(&s, 7)->pending.memory.base);
    CHECK(!TestKittyFeed(&s, "\x1b_Ga=p,i=7,C=1,c=3,r=2;\x1b\\", cursor, 20, 20, 0).moved);
    fed = TestKittyFeed(&s, "\x1b_Ga=p,i=7,c=3;\x1b\\", cursor, 20, 20, 0);
    CHECK(fed.moved && fed.cursor.row == 4 && fed.cursor.col == 5);
    stbsp_snprintf(buf, sizeof buf, "\x1b_Ga=t,f=32,s=4,v=2,i=8,q=2;%s\x1b\\", b64);
    CHECK(!TestKittyFeed(&s, buf, cursor, 20, 20, 0).moved);
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    GraphicsKittyStoreSetCellSize(&s, 1, 2);
    CHECK(GraphicsKittyStorePlaceImage(&s, TestImage(1, 6), (kitty_cursor){ 0 }, 0));
    CHECK(s.placements[0].span.rows == 3);
    GraphicsKittyStoreExpire(&s, 0, 1);
    GraphicsKittyStoreExpire(&s, 0, 2);
    CHECK(s.images_len == 1);
    GraphicsKittyStoreExpire(&s, 0, 3);
    CHECK(!s.images_len && !s.placements_len);
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    CHECK(GraphicsKittyStorePlaceImage(&s, TestImage(1, 3), (kitty_cursor){ .base = 99 }, 0));
    GraphicsKittyStoreExpire(&s, 0, 100);
    CHECK(s.placements_len == 1);
    GraphicsKittyStoreExpire(&s, 0, 102);
    CHECK(!s.placements_len && !s.images_len);
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    GraphicsKittyStoreSetCellSize(&s, 1, 2);
    CHECK(GraphicsKittyStorePlaceImage(&s, TestImage(1, 6), (kitty_cursor){ 0 }, 0));
    GraphicsKittyStoreSetCellSize(&s, 1, 1);
    CHECK(s.placements[0].span.rows == 6);
    GraphicsKittyStoreExpire(&s, 0, 3);
    CHECK(s.images_len == 1);
    GraphicsKittyStoreSetCellSize(&s, 1, 3);
    GraphicsKittyStoreExpire(&s, 0, 2);
    CHECK(!s.images_len);
    GraphicsKittyStoreRelease(&s);

    GraphicsKittyPlacementPixelSize(&p, &img, 2, 2, &w, &h);
    CHECK(w == 6 && h == 3);
    p.size.cols = 0;
    p.size.rows = 3;
    GraphicsKittyPlacementPixelSize(&p, &img, 2, 2, &w, &h);
    CHECK(w == 12 && h == 6);

    s = TestStore();
    CHECK(GraphicsKittyStorePlaceImage(&s, TestImage(1, 2), (kitty_cursor){ .row = 1, .base = 100 }, 0));
    TestKittyFeed(&s, "\x1b_Ga=T,f=32,s=1,v=1,i=900,r=1,q=2;/wAA/w==\x1b\\", (kitty_cursor){ .row = 3, .base = 100 }, 4, 4,
                  0);
    GraphicsKittyStoreExpire(&s, 0, 0);
    CHECK(s.placements[0].row == 101 && s.min_end[0] == 103);
    GraphicsKittyStoreExpire(&s, 0, 102);
    CHECK(s.images_len == 2);
    GraphicsKittyStoreExpire(&s, 0, 103);
    CHECK(s.images_len == 1 && s.images[0].id == 900 && s.min_end[0] == 104);
    GraphicsKittyStoreExpire(&s, 0, 104);
    CHECK(!s.placements_len && GraphicsKittyStoreFind(&s, 900));
    TestKittyFeed(&s, "\x1b_Ga=d,d=I,i=900,q=2\x1b\\", (kitty_cursor){ 0 }, 4, 4, 0);
    CHECK(!s.images_len);
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    CHECK(GraphicsKittyStorePlaceImage(&s, TestImage(1, 1), (kitty_cursor){ 0 }, 1));
    CHECK(GraphicsKittyStorePlaceImage(&s, TestImage(1, 2), (kitty_cursor){ .row = 3 }, 1));
    GraphicsKittyStoreScrollRegion(&s, 1, 0, 2, 5, 1);
    CHECK(s.placements[0].row == 0 && s.placements[1].row == 2);
    GraphicsKittyStoreScrollRegion(&s, 1, 0, 2, 5, 2);
    CHECK(s.placements_len == 1 && s.placements[0].row == 0);
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    CHECK(GraphicsKittyStorePlaceImage(&s, TestImage(1, 3), (kitty_cursor){ .row = 4 }, 1));
    GraphicsKittyStoreScrollRegion(&s, 1, 0, 2, 8, 3);
    CHECK(s.placements[0].row == 1);
    GraphicsKittyStoreScrollRegion(&s, 1, 0, 2, 8, 1);
    CHECK(s.placements_len == 1);
    GraphicsKittyStoreScrollRegion(&s, 1, 0, 2, 8, 1);
    CHECK(!s.placements_len && !s.images_len);
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    CHECK(GraphicsKittyStorePlaceImage(&s, TestImage(1, 1), (kitty_cursor){ .row = 1, .base = 100 }, 0));
    CHECK(GraphicsKittyStorePlaceImage(&s, TestImage(1, 1), (kitty_cursor){ .base = 90 }, 0));
    TestKittyFeed(&s, "\x1b_Ga=T,f=32,s=1,v=1,i=7,q=2;/wAA/w==\x1b\\", (kitty_cursor){ .row = 2, .base = 100 }, 4, 4, 0);
    CHECK(s.images_len == 3);
    GraphicsKittyStoreDropVisible(&s, 0, 100, 4);
    CHECK(s.placements_len == 1 && s.placements[0].row == 90 && s.images_len == 2 && GraphicsKittyStoreFind(&s, 7));
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    TestKittyFeed(&s, "\x1b_Ga=T,f=32,s=1,v=1,i=1,q=2;/wAA/w==\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    TestKittyFeed(&s, "\x1b_Ga=t,f=32,s=1,v=1,i=2,q=2;/wAA/w==\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    TestKittyFeed(&s, "\x1b_Ga=T,f=32,s=1,v=1,i=3,q=2;/wAA/w==\x1b\\", (kitty_cursor){ .row = 2 }, 8, 4, 0);
    TestKittyFeed(&s, "\x1b_Ga=T,f=32,s=1,v=1,i=4,q=2;/wAA/w==\x1b\\", (kitty_cursor){ .row = 3 }, 8, 4, 0);
    GraphicsKittyStoreExpire(&s, 0, 1);
    CHECK(GraphicsKittyStoreFind(&s, 1) && GraphicsKittyStoreFind(&s, 2));
    TestKittyFeed(&s, "\x1b_Ga=d,d=i,i=3\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    CHECK(GraphicsKittyStoreFind(&s, 3));
    TestKittyFeed(&s, "\x1b_Ga=p,i=2\x1b\\", (kitty_cursor){ .row = 1 }, 8, 4, 0);
    CHECK(s.placements_len == 2);
    GraphicsKittyStoreDropScreen(&s, 0);
    CHECK(s.images_len == 4);
    TestKittyFeed(&s, "\x1b_Ga=p,i=3,C=1,q=2\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    CHECK(s.placements_len == 1);
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    TestKittyFeed(&s, "\x1b_Ga=T,f=32,s=1,v=1,i=1,q=2;/wAA/w==\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    TestKittyFeed(&s, "\x1b_Ga=t,f=32,s=1,v=1,i=1,q=2;/wAA/w==\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    CHECK(!s.placements_len && s.images_len == 1);
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    TestKittyFeed(&s, "\x1b_Ga=T,f=32,s=1,v=1,i=1,C=1,q=2;/wAA/w==\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    img = TestImage(1, 1);
    memcpy(img.rgba, "\0\xff\0\xff", 4);
    CHECK(GraphicsKittyStorePlaceImage(&s, img, (kitty_cursor){ .row = 1 }, 0));
    TestKittyFeed(&s, "\x1b_Ga=T,f=32,s=1,v=1,C=1,q=2;AAD//w==\x1b\\", (kitty_cursor){ .row = 2 }, 8, 4, 0);
    CHECK(s.images_len == 3 && s.placements_len == 3);
    CHECK(!GraphicsKittyStoreFind(&s, 1)->assigned && GraphicsKittyStoreFind(&s, 2)->assigned &&
          GraphicsKittyStoreFind(&s, 3)->assigned);
    GraphicsKittyStoreDecodeVisible(&s, 0, 0, 4);
    CHECK(TestPixels(GraphicsKittyStoreFind(&s, 1), "\xff\0\0\xff", 4));
    CHECK(TestPixels(GraphicsKittyStoreFind(&s, 2), "\0\xff\0\xff", 4));
    CHECK(TestPixels(GraphicsKittyStoreFind(&s, 3), "\0\0\xff\xff", 4));
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    TestKittyFeed(&s, "\x1b_Ga=t,f=32,s=1,v=1,i=4294967295,q=2;/wAA/w==\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    TestKittyFeed(&s, "\x1b_Ga=t,f=32,s=1,v=1,i=1,q=2;/wAA/w==\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    s.next_id = UINT32_MAX;
    CHECK(GraphicsKittyStorePlaceImage(&s, TestImage(1, 1), (kitty_cursor){ 0 }, 0));
    CHECK(s.images_len == 3 && GraphicsKittyStoreFind(&s, 2)->assigned);
    CHECK(!GraphicsKittyStoreFind(&s, UINT32_MAX)->assigned && !GraphicsKittyStoreFind(&s, 1)->assigned);
    GraphicsKittyStoreRelease(&s);
}

static void
TestKittyCache(void)
{
    kitty_store s, stores[2];
    char buf[128];
    uint32_t anonymous;

    s = TestStore();
    s.max_cache_bytes = 24;
    TestKittyFeed(&s, "\x1b_Ga=T,f=32,s=1,v=1,i=1,C=1,q=2;/wAA/w==\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    for (int id = 2; id < 5; id++) {
        stbsp_snprintf(buf, sizeof buf, "\x1b_Ga=t,f=32,s=1,v=1,i=%d,q=2;/wAA/w==\x1b\\", id);
        TestKittyFeed(&s, buf, (kitty_cursor){ 0 }, 8, 4, 0);
        CHECK(GraphicsKittyStoreCacheBytes(&s) <= s.max_cache_bytes);
    }
    CHECK(GraphicsKittyStoreFind(&s, 1) && !GraphicsKittyStoreFind(&s, 2));
    CHECK(GraphicsKittyStoreFind(&s, 3) && GraphicsKittyStoreFind(&s, 4));
    GraphicsKittyStoreDecodeVisible(&s, 0, 0, 4);
    CHECK(GraphicsKittyStoreCacheBytes(&s) <= s.max_cache_bytes);
    CHECK(GraphicsKittyStoreFind(&s, 1)->rgba[0] == 255);
    TestKittyFeed(&s, "\x1b_Ga=p,i=2;\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    CHECK(TestReplyHas(&s, "ENOENT"));
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    TestKittyFeed(&s, "\x1b_Ga=t,f=32,s=1,v=1,q=2;/wAA/w==\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    anonymous = s.images[0].id;
    TestKittyFeed(&s, "\x1b_Ga=T,f=32,s=1,v=1,i=7,C=1,q=2;/wAA/w==\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    for (int k = 1; k < KITTY_MAX_PLACEMENTS; k++) {
        TestKittyFeed(&s, "\x1b_Ga=p,i=7,C=1,q=2;\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    }
    stbsp_snprintf(buf, sizeof buf, "\x1b_Ga=p,i=%u,C=1,q=2;\x1b\\", anonymous);
    TestKittyFeed(&s, buf, (kitty_cursor){ 0 }, 8, 4, 0);
    CHECK(GraphicsKittyStoreFind(&s, anonymous) && s.placements_len == KITTY_MAX_PLACEMENTS);
    CHECK(s.placements[KITTY_MAX_PLACEMENTS - 1].image_id == anonymous);
    GraphicsKittyStoreRelease(&s);

    for (int v = 0; v < 2; v++) {
        stores[v] = TestStore();
        stores[v].max_cache_bytes = 24;
    }
    for (int id = 1; id < 6; id++) {
        for (int v = 0; v < 2; v++) {
            stbsp_snprintf(buf, sizeof buf, "\x1b_Ga=T,f=32,s=1,v=1,i=%d,C=1,q=2;/wAA/w==\x1b\\", id);
            TestKittyFeed(&stores[v], buf, (kitty_cursor){ 0 }, 8, 4, 0);
            if (!v) {
                GraphicsKittyStoreDecodeVisible(&stores[v], 0, 0, 4);
            }
            stbsp_snprintf(buf, sizeof buf, "\x1b_Ga=d,d=i,i=%d,q=2;\x1b\\", id);
            TestKittyFeed(&stores[v], buf, (kitty_cursor){ 0 }, 8, 4, 0);
            CHECK(GraphicsKittyStoreCacheBytes(&stores[v]) <= stores[v].max_cache_bytes);
        }
    }
    for (uint32_t id = 1; id < 6; id++) {
        CHECK(!GraphicsKittyStoreFind(&stores[0], id) == !GraphicsKittyStoreFind(&stores[1], id));
    }
    CHECK(!GraphicsKittyStoreFind(&stores[0], 1) && GraphicsKittyStoreFind(&stores[0], 3));
    GraphicsKittyStoreRelease(&stores[0]);
    GraphicsKittyStoreRelease(&stores[1]);
}

static void
TestKittyDelete(void)
{
    kitty_store s;
    char buf[256];

    s = TestStore();
    TestKittyFeed(&s, "\x1b_Ga=T,f=32,s=1,v=1,i=1,C=1,q=2;/wAA/w==\x1b\\", (kitty_cursor){ .row = 1, .base = 100 }, 8, 4, 0);
    TestKittyFeed(&s, "\x1b_Ga=T,f=32,s=1,v=1,i=2,C=1,q=2;/wAA/w==\x1b\\", (kitty_cursor){ .base = 90 }, 8, 4, 0);
    TestKittyFeed(&s, "\x1b_Ga=T,f=32,s=1,v=1,i=3,C=1,q=2;/wAA/w==\x1b\\", (kitty_cursor){ .base = 100 }, 8, 4, 1);
    TestKittyFeed(&s, "\x1b_Ga=d,d=a,q=2;\x1b\\", (kitty_cursor){ .base = 100 }, 8, 4, 0);
    CHECK(s.placements_len == 2 && s.images_len == 3);
    TestKittyFeed(&s, "\x1b_Ga=p,i=1,C=1,q=2;\x1b\\", (kitty_cursor){ .base = 100 }, 8, 4, 0);
    CHECK(s.placements_len == 3);
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    TestKittyFeed(&s, "\x1b_Ga=T,f=32,s=1,v=1,i=7,p=11,C=1,q=2;/wAA/w==\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    TestKittyFeed(&s, "\x1b_Ga=p,i=7,p=22,C=1,q=2;\x1b\\", (kitty_cursor){ 0 }, 8, 4, 1);
    TestKittyFeed(&s, "\x1b_Ga=d,d=I,i=7,p=11,q=2;\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    CHECK(GraphicsKittyStoreFind(&s, 7) && s.placements_len == 1);
    TestKittyFeed(&s, "\x1b_Ga=d,d=i,i=7,p=22,q=2;\x1b\\", (kitty_cursor){ 0 }, 8, 4, 1);
    CHECK(GraphicsKittyStoreFind(&s, 7));
    TestKittyFeed(&s, "\x1b_Ga=d,d=I,i=7,q=2;\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    CHECK(!GraphicsKittyStoreFind(&s, 7));
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    TestKittyFeed(&s, "\x1b_Ga=T,f=32,s=1,v=1,i=7,c=3,r=2,C=1,q=2;/wAA/w==\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    TestKittyFeed(&s, "\x1b_Ga=d,d=?,q=2;\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    CHECK(s.placements_len == 1);
    TestKittyFeed(&s, "\x1b_Ga=d,d=c,q=2;\x1b\\", (kitty_cursor){ .row = 1, .col = 2 }, 8, 4, 0);
    CHECK(!s.placements_len && GraphicsKittyStoreFind(&s, 7));
    TestKittyFeed(&s, "\x1b_Ga=p,i=7,c=3,r=2,C=1,q=2;\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    TestKittyFeed(&s, "\x1b_Ga=d,d=p,x=3,y=2,q=2;\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    CHECK(!s.placements_len);
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    TestKittyFeed(&s, "\x1b_Ga=t,f=32,s=1,v=1,i=7,m=1,q=2;/wAA\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    CHECK(s.assembling);
    TestKittyFeed(&s, "\x1b_Ga=d,d=i,i=7,q=2;\x1b\\", (kitty_cursor){ 0 }, 8, 4, 0);
    CHECK(!s.assembling && !s.chunks_len);
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    {
        size_t mid = strlen(TEST_PNG_1X1) / 2;

        stbsp_snprintf(buf, sizeof buf, "\x1b_Ga=T,f=100,i=7,C=1,c=2,r=3,m=1;%.*s\x1b\\", (int)mid, TEST_PNG_1X1);
        CHECK(!TestKittyFeed(&s, buf, (kitty_cursor){ 0 }, 8, 8, 0).moved);
        stbsp_snprintf(buf, sizeof buf, "\x1b_Gm=0;%s\x1b\\", &TEST_PNG_1X1[mid]);
        CHECK(!TestKittyFeed(&s, buf, (kitty_cursor){ 0 }, 8, 8, 0).moved);
        CHECK(s.images_len == 1 && s.placements_len == 1 && s.placements[0].image_id == 7);
        CHECK(s.placements[0].size.cols == 2 && s.placements[0].size.rows == 3);
    }
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    TestKittyFeed(&s, "\x1b_Ga=T,f=100,i=4,C=1;" TEST_PNG_1X1 "\x1b\\", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(s.images_len == 1 && s.placements_len == 1);
    TestKittyFeed(&s, "\x1b_Ga=d,d=a,q=2\x1b\\", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(s.images_len == 1 && !s.placements_len);
    TestKittyFeed(&s, "\x1b_Ga=t,f=100,i=4,q=2;" TEST_PNG_1X1 "\x1b\\", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(s.images_len == 1);
    TestKittyFeed(&s, "\x1b_Ga=p,i=4,c=3,r=2,C=1\x1b\\", (kitty_cursor){ .row = 1, .col = 1 }, 8, 8, 0);
    CHECK(s.placements_len == 1 && s.placements[0].col == 1);
    TestKittyFeed(&s, "\x1b_Ga=d,d=A,q=2\x1b\\", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(!s.images_len);
    GraphicsKittyStoreRelease(&s);
}

static void
TestKittyReplies(void)
{
    kitty_store s;
    char *first, *payload;

    s = TestStore();
    TestKittyFeed(&s, "\x1b_Ga=q,t=d,i=31;AAAA\x1b\\", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(TestReplyIs(&s, "\x1b_Gi=31;OK\x1b\\") && !s.dirty);
    TestKittyFeed(&s, "\x1b_Ga=q,t=s,i=2;AAAA\x1b\\", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(TestReplyHas(&s, "EINVAL"));
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    TestKittyFeed(&s, "\x1b_Ga=T,f=32,s=1,v=1,i=7,p=1,C=1;/wAA/w==\x1b\\", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(TestReplyIs(&s, "\x1b_Gi=7,p=1;OK\x1b\\"));
    TestKittyFeed(&s, "\x1b_Ga=p,i=7,p=2,C=1\x1b\\", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(TestReplyIs(&s, "\x1b_Gi=7,p=2;OK\x1b\\") && s.placements_len == 2);
    TestKittyFeed(&s, "\x1b_Ga=p,i=8,p=4294967295\x1b\\", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(TestReplyIs(&s, "\x1b_Gi=8,p=4294967295;ENOENT:image not found\x1b\\"));
    TestKittyFeed(&s, "\x1b_Ga=T,f=32,s=1,v=1,i=9,p=3;\x1b\\", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(TestReplyIs(&s, "\x1b_Gi=9,p=3;EINVAL:could not load image\x1b\\"));
    TestKittyFeed(&s, "a=p,i=7,C=1", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(TestReplyIs(&s, "\x1b_Gi=7;OK\x1b\\"));
    TestKittyFeed(&s, "a=p,i=7,p=0,C=1", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(TestReplyIs(&s, "\x1b_Gi=7;OK\x1b\\"));
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    TestKittyFeed(&s, "a=T,f=32,s=1,v=1,i=7,p=3,C=1,m=1;/wAA", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(!s.reply_len);
    TestKittyFeed(&s, "m=0;/w==", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(TestReplyIs(&s, "\x1b_Gi=7,p=3;OK\x1b\\"));
    TestKittyFeed(&s, "a=p,i=7,p=3,C=1,q=1", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(!s.reply_len);
    TestKittyFeed(&s, "a=p,i=8,p=3,q=1", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(TestReplyIs(&s, "\x1b_Gi=8,p=3;ENOENT:image not found\x1b\\"));
    TestKittyFeed(&s, "a=p,i=7,p=3,C=1,q=2", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(!s.reply_len);
    TestKittyFeed(&s, "a=p,i=8,p=3,q=2", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(!s.reply_len);
    GraphicsKittyStoreRelease(&s);

    s = TestStore();
    s.max_transfer = 64 * 1024;
    payload = malloc(s.max_transfer + 1);
    memset(payload, 'A', s.max_transfer);
    payload[s.max_transfer] = 0;
    first = malloc(s.max_transfer + 32);
    sprintf(first, "a=t,i=42,m=1;%s", payload);
    TestKittyFeed(&s, first, (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(s.chunks_len == s.max_transfer);
    TestKittyFeed(&s, "m=1;AAAA", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(!s.assembling && s.discarding && !s.chunks_len && TestReplyHas(&s, "EINVAL"));
    TestKittyFeed(&s, "m=0;AAAA", (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(!s.discarding);
    TestKittyFeed(&s, "a=T,f=100,i=4,C=1;" TEST_PNG_1X1, (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(s.images_len == 1);
    free(payload);
    free(first);
    GraphicsKittyStoreRelease(&s);
}

typedef struct {
    arena buf;
    int   taken;
} test_donor;

static arena
TestDonorTake(void *ctx)
{
    test_donor *d = ctx;
    arena buf = d->buf;

    d->taken++;
    d->buf = (arena){ 0 };
    return buf;
}

static void
TestKittyDonor(void)
{
    static const char seq[] = "\x1b_Ga=T,f=100,i=3,q=2;" TEST_PNG_1X1 "\x1b\\";
    size_t pad = 5, len = sizeof seq - 1;
    test_donor d = { 0 };
    kitty_donor donor = { &d, pad, TestDonorTake };
    kitty_store s;
    const kitty_image *img;
    uint8_t *buf = ArenaPush(&d.buf, pad + len);

    memcpy(buf + pad, seq, len);
    s = TestStore();
    GraphicsKittyStoreFeed(&s, (str){ (const char *)buf + pad, len }, (kitty_cursor){ 0 }, 8, 4, 0, &donor);
    img = GraphicsKittyStoreFind(&s, 3);
    CHECK(d.taken == 1 && img && img->pending.memory.base);
    CHECK(img->pending.memory.base == buf);
    GraphicsKittyStoreDecodeVisible(&s, 0, 0, 4);
    CHECK(TestPixels(GraphicsKittyStoreFind(&s, 3), "\xff\0\0\xff", 4));
    GraphicsKittyStoreRelease(&s);
}

#if defined(_WIN32)
static bool
TestWriteFile(const char *path, const void *data, size_t n)
{
    FILE *f = fopen(path, "wb");
    bool ok = f && fwrite(data, 1, n, f) == n;

    if (f) {
        ok &= fclose(f) == 0;
    }
    return ok;
}

static void
TestKittyFiles(void)
{
    static const struct {
        const char *header;
        const char *payload;
        uint8_t alpha;
    } fixtures[] = {
        { "f=24,s=1,v=1", TEST_ZLIB_RGB, 255 },
        { "f=32,s=1,v=1", TEST_ZLIB_RGBA, 128 },
        { "f=100,S=69", TEST_ZLIB_PNG, 255 },
    };
    char tmp[MAX_PATH + 1], path[MAX_PATH + 64], path_b64[512], seq[1024];
    arena memory = { 0 };
    uint8_t *raw;
    size_t n;
    kitty_store s;
    kitty_command cmd;

    CHECK(GetTempPathA(sizeof tmp, tmp) > 0);
    stbsp_snprintf(path, sizeof path, "%svelocitty-kitty-test-%lu.png", tmp, GetCurrentProcessId());
    raw = TestUnb64(TEST_PNG_1X1, &n);
    CHECK(TestWriteFile(path, raw, n));
    free(raw);
    TestBase64Encode((const uint8_t *)path, strlen(path), path_b64);
    stbsp_snprintf(seq, sizeof seq, "\x1b_Ga=T,f=100,t=f,i=9,C=1,c=1,r=1;%s\x1b\\", path_b64);
    s = TestStore();
    TestKittyFeed(&s, seq, (kitty_cursor){ 0 }, 8, 8, 0);
    CHECK(s.images_len == 1 && s.placements_len == 1 && TestReplyIs(&s, "\x1b_Gi=9;OK\x1b\\"));
    GraphicsKittyStoreRelease(&s);
    cmd = (kitty_command){ .transmission = 't', .payload = { path_b64, strlen(path_b64) } };
    CHECK(!GraphicsKittyReadFile(&cmd, &memory, &n));
    CHECK(GraphicsKittyPathExists((str){ path_b64, strlen(path_b64) }));
    remove(path);

    stbsp_snprintf(path, sizeof path, "%svelocitty-tty-graphics-protocol-zlib-%lu", tmp, GetCurrentProcessId());
    TestBase64Encode((const uint8_t *)path, strlen(path), path_b64);
    for (size_t f = 0; f < 3; f++) {
        raw = TestUnb64(fixtures[f].payload, &n);
        for (int m = 0; m < 2; m++) {
            char medium = m ? 't' : 'f';

            CHECK(TestWriteFile(path, raw, n));
            s = TestStore();
            stbsp_snprintf(seq, sizeof seq, "a=T,%s,o=z,t=%c,i=9;%s", fixtures[f].header, medium, path_b64);
            TestKittyFeed(&s, seq, (kitty_cursor){ 0 }, 8, 8, 0);
            CHECK(TestReplyIs(&s, "\x1b_Gi=9;OK\x1b\\"));
            CHECK(GraphicsKittyStoreFind(&s, 9) && GraphicsKittyStoreFind(&s, 9)->pending.memory.base);
            GraphicsKittyStoreDecodeVisible(&s, 0, 0, 4);
            CHECK(TestPixels(GraphicsKittyStoreFind(&s, 9), (const char[]){ (char)255, 0, 0, (char)fixtures[f].alpha },
                             4));
            CHECK(GraphicsKittyPathExists((str){ path_b64, strlen(path_b64) }) == (medium == 'f'));
            GraphicsKittyStoreRelease(&s);
        }
        free(raw);
    }
    remove(path);

    {
        static const char *const rejected[] = { "\\\\.\\pipe\\velocitty-none", "\\\\localhost\\c$\\x", "relative.png",
                                                "C:\\Windows" };

        for (size_t i = 0; i < sizeof rejected / sizeof *rejected; i++) {
            TestBase64Encode((const uint8_t *)rejected[i], strlen(rejected[i]), path_b64);
            cmd = (kitty_command){ .transmission = 'f', .payload = { path_b64, strlen(path_b64) } };
            CHECK(!GraphicsKittyReadFile(&cmd, &memory, &n));
        }
    }
    stbsp_snprintf(path, sizeof path, "%stty-graphics-protocol-%lu", tmp, GetCurrentProcessId());
    CHECK(TestWriteFile(path, "abcd", 4));
    {
        char outside[MAX_PATH + 64], sub[MAX_PATH + 64];

        stbsp_snprintf(outside, sizeof outside, "%s..\\tty-graphics-protocol-%lu", tmp, GetCurrentProcessId());
        stbsp_snprintf(sub, sizeof sub, "%ssub\\tty-graphics-protocol-%lu", tmp, GetCurrentProcessId());
        CHECK(!PlatformFileTakeTemp(&memory, outside, GRAPHICS_KITTY_TEMP_MARK, 64, &n));
        CHECK(!PlatformFileTakeTemp(&memory, sub, GRAPHICS_KITTY_TEMP_MARK, 64, &n));
    }
    TestBase64Encode((const uint8_t *)path, strlen(path), path_b64);
    cmd = (kitty_command){ .transmission = 't', .payload = { path_b64, strlen(path_b64) } };
    raw = GraphicsKittyReadFile(&cmd, &memory, &n);
    CHECK(raw && n == 4 && !memcmp(raw, "abcd", 4));
    ArenaRelease(&memory);
    CHECK(!PlatformFileExists(path));
    remove(path);
}
#endif


static size_t
TestUtf8Encode(uint32_t cp, char *out)
{
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | cp >> 6);
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | cp >> 12);
        out[1] = (char)(0x80 | (cp >> 6 & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | cp >> 18);
    out[1] = (char)(0x80 | (cp >> 12 & 0x3F));
    out[2] = (char)(0x80 | (cp >> 6 & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

/* The arena it is in is kept right before it. */
#define TEST_VT_AT ((sizeof(arena) + ARENA_ALIGN - 1) / ARENA_ALIGN * ARENA_ALIGN)

static vt_state *
TestVtNew(uint16_t cols, uint16_t rows, uint32_t scrollback)
{
    arena memory = { 0 };
    arena *kept = ArenaPush(&memory, sizeof *kept);
    vt_state *vt = VtPlaceInMemory((vt_params){ cols, rows, scrollback }, &memory);

    *kept = memory;
    return vt;
}

static void
TestVtDel(vt_state *vt)
{
    arena memory = *(arena *)((uint8_t *)vt - TEST_VT_AT);

    GraphicsKittyStoreRelease(&vt->kitty);
    ArenaRelease(&memory);
}

static void
TestCsiOn(vt_state *vt, const char *seq)
{
    csi_bufs bufs;
    csi_seq s = CsiParse((str){ seq, strlen(seq) }, &bufs);

    CsiApply(&s, vt);
}

#define TEST_S(lit) ((str){ (lit), sizeof(lit) - 1 })

static uint32_t
TestCp(vt_state *vt, uint16_t row, uint16_t col)
{
    return GridCellAt(VtGrid(vt), row, col).codepoint;
}

static style
TestStyleAt(vt_state *vt, uint16_t row, uint16_t col)
{
    return GridStylesOf(vt->styles, GridCellAt(VtGrid(vt), row, col));
}

static bool
TestColorIs(color c, uint8_t r, uint8_t g, uint8_t b)
{
    return c.r == r && c.g == g && c.b == b;
}

static bool
TestRgbEq(color a, color b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

static bool
TestStrIs(str s, const char *want)
{
    return s.len == strlen(want) && !memcmp(s.ptr, want, s.len);
}

static bool
TestReplyIsVt(vt_state *vt, const char *want, size_t n)
{
    return StrEq(StrBufView(&vt->reply), (str){ want, n });
}

#define REPLY_IS(vt, lit) TestReplyIsVt((vt), (lit), sizeof(lit) - 1)

static bool
TestTakeReplyIs(vt_state *vt, const char *want, size_t n)
{
    str r = VtTakeReply(vt);

    return r.len == n && !memcmp(r.ptr, want, n);
}

#define TAKE_REPLY_IS(vt, lit) TestTakeReplyIs((vt), (lit), sizeof(lit) - 1)

static void
TestPrintAscii(vt_state *vt, const char *s)
{
    for (; *s; s++) {
        VtPrintCodepoint(vt, (uint8_t)*s);
    }
}

typedef struct {
    char  *ptr;
    size_t len;
    size_t cap;
} test_buf;

static void
TestBufPut(test_buf *b, const char *s, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 256;

        while (cap < b->len + n + 1) {
            cap *= 2;
        }
        b->ptr = realloc(b->ptr, cap);
        b->cap = cap;
    }
    memcpy(b->ptr + b->len, s, n);
    b->len += n;
    b->ptr[b->len] = 0;
}

static void
TestBufFree(test_buf *b)
{
    free(b->ptr);
    *b = (test_buf){ 0 };
}

static void
TestDumpText(const vt_state *vt, test_buf *out)
{
    out->len = 0;
    TestBufPut(out, "", 0);
    for (uint16_t y = 0; y < vt->rows; y++) {
        const cell *line = VtRowCells(vt, y);

        if (y) {
            TestBufPut(out, "\n", 1);
        }
        for (uint16_t x = 0; x < vt->cols; x++) {
            uint32_t one;
            size_t len;
            const uint32_t *cps = GridStylesText(vt->styles, line[x], &one, &len);

            for (size_t i = 0; i < len; i++) {
                char enc[4];
                uint32_t cp = cps[i] ? cps[i] : ' ';

                TestBufPut(out, enc, TestUtf8Encode(cp, enc));
            }
        }
    }
}

static void
TestDumpCells(const vt_state *vt, test_buf *out)
{
    out->len = 0;
    TestBufPut(out, "", 0);
    for (uint16_t y = 0; y < vt->rows; y++) {
        const cell *line = VtRowCells(vt, y);

        for (uint16_t x = 0; x < vt->cols; x++) {
            cell c = line[x];
            style st = GridStylesOf(vt->styles, c);
            char name[8 * CLUSTERS_MAX_LEN + 8];
            char attr[10];
            char row[sizeof name + 96];
            size_t nn = 0, na = 0;
            uint32_t one;
            size_t len;
            const uint32_t *cps;
            attrs a = st.attrs;
            int n;

            if ((c.codepoint == ' ' || c.codepoint == 0) && TestRgbEq(st.fg, vt->scheme.fg) &&
                TestRgbEq(st.bg, vt->scheme.bg) && st.attrs == 0) {
                continue;
            }
            cps = GridStylesText(vt->styles, c, &one, &len);
            for (size_t i = 0; i < len; i++) {
                nn += (size_t)stbsp_snprintf(name + nn, sizeof name - nn, "%s%04X", i ? "+" : "U+", cps[i]);
            }
            if (a & ATTR_BOLD) {
                attr[na++] = 'B';
            }
            if (a & ATTR_DIM) {
                attr[na++] = 'D';
            }
            if (a & ATTR_ITALIC) {
                attr[na++] = 'I';
            }
            if (GridAttrsUnderline(a) != UNDERLINE_NONE) {
                attr[na++] = 'U';
            }
            if (a & ATTR_INVERSE) {
                attr[na++] = 'R';
            }
            if (a & ATTR_HIDDEN) {
                attr[na++] = 'H';
            }
            if (a & ATTR_STRIKETHROUGH) {
                attr[na++] = 'S';
            }
            if (a & ATTR_BLINK) {
                attr[na++] = 'K';
            }
            if (a & ATTR_LINK) {
                attr[na++] = 'L';
            }
            if (!na) {
                attr[na++] = '-';
            }
            attr[na] = 0;
            n = stbsp_snprintf(row, sizeof row, "%u %u %s #%02x%02x%02x #%02x%02x%02x %s\n", (unsigned)y, (unsigned)x, name,
                         st.fg.r, st.fg.g, st.fg.b, st.bg.r, st.bg.g, st.bg.b, attr);
            TestBufPut(out, row, (size_t)n);
        }
    }
}

static bool
TestSameDump(const vt_state *a, const vt_state *b, bool cells)
{
    test_buf da = { 0 }, db = { 0 };
    bool same;

    if (cells) {
        TestDumpCells(a, &da);
        TestDumpCells(b, &db);
    } else {
        TestDumpText(a, &da);
        TestDumpText(b, &db);
    }
    same = da.len == db.len && !memcmp(da.ptr, db.ptr, da.len);
    if (!same) {
        fprintf(stderr, "dump differs:\n--- want\n%s\n--- got\n%s\n", db.ptr, da.ptr);
    }
    TestBufFree(&da);
    TestBufFree(&db);
    return same;
}

static bool
TestSameCellRange(const vt_state *va, const cell *want, const vt_state *vb, const cell *got, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        uint32_t oa, ob;
        size_t la, lb;
        const uint32_t *ta = GridStylesText(va->styles, want[i], &oa, &la);
        const uint32_t *tb = GridStylesText(vb->styles, got[i], &ob, &lb);
        uint64_t alo, ahi, blo, bhi;

        if (la != lb || memcmp(ta, tb, la * sizeof *ta)) {
            return false;
        }
        GridStyleKey(GridStylesOf(va->styles, want[i]), &alo, &ahi);
        GridStyleKey(GridStylesOf(vb->styles, got[i]), &blo, &bhi);
        if (alo != blo || ahi != bhi) {
            return false;
        }
    }
    return true;
}

static bool
TestSameGrids(const vt_state *want, const vt_state *got)
{
    for (int k = 0; k < 2; k++) {
        const grid *gw = &want->grids[k], *gg = &got->grids[k];
        size_t n = (size_t)gw->cap * gw->width;

        if ((size_t)gg->cap * gg->width != n || !TestSameCellRange(want, gw->cells, got, gg->cells, n)) {
            return false;
        }
    }
    return true;
}

static bool
TestCursorEq(const vt_state *a, const vt_state *b)
{
    cursor ca = VtCursor(a), cb = VtCursor(b);

    return ca.row == cb.row && ca.col == cb.col && a->grids[a->which].wrap_pending == b->grids[b->which].wrap_pending;
}

static void
TestFeedTextReference(vt_state *vt, const char *bytes, size_t n)
{
    size_t k = 0;

    while (k < n) {
        uint8_t c = (uint8_t)bytes[k];
        size_t len;
        uint32_t cp;

        if (c < 0x80) {
            if (c >= 0x20 && c <= 0x7E) {
                VtPrintCodepoint(vt, c);
            } else {
                VtC0Dispatch(vt, c);
            }
            k++;
            continue;
        }
        len = c >= 0xF0 && c <= 0xF7 ? 4 : c >= 0xE0 && c <= 0xEF ? 3 : c >= 0xC0 && c <= 0xDF ? 2 : 1;
        if (len == 1) {
            k++;
            continue;
        }
        if (k + len > n) {
            break;
        }
        if (SimdUtf8DecodeSeq((str){ bytes + k, len }, &cp)) {
            k += len;
            VtPrintCodepoint(vt, cp);
        } else {
            k += len;
        }
    }
}

typedef struct {
    ring    *ring;
    arena    memory;
    vt_state *vt;
} test_term;

static test_term *
TestTermNewWith(uint16_t cols, uint16_t rows, uint32_t scrollback)
{
    arena memory = { 0 };
    test_term *t = ArenaPush(&memory, sizeof *t);

    t->ring = TestRingNew(TEST_RING);
    if (!t->ring) {
        fprintf(stderr, "TestTermNew failed\n");
        exit(1);
    }
    t->ring->exact = true;
    t->vt = VtPlaceInMemory((vt_params){ cols, rows, scrollback }, &memory);
    t->memory = memory;
    return t;
}

static test_term *
TestTermNew(uint16_t cols, uint16_t rows)
{
    return TestTermNewWith(cols, rows, 20);
}

static void
TestTermDel(test_term *t)
{
    arena memory = t->memory;

    GraphicsKittyStoreRelease(&t->vt->kitty);
    RingRelease(t->ring);
    ArenaRelease(&memory);
}

static void
TestTermFeedN(test_term *t, const char *bytes, size_t n)
{
    RingFeedAll(t->ring, VtSink(t->vt), (str){ bytes, n });
}

#define TERM_FEED(t, lit) TestTermFeedN((t), (lit), sizeof(lit) - 1)

static size_t
TestTermText(test_term *t, uint16_t row, uint16_t col, char *buf)
{
    cell c = VtCell(t->vt, row, col);
    uint32_t one;
    size_t len, n = 0;
    const uint32_t *cps;

    if (c.codepoint == 0) {
        return 0;
    }
    cps = GridStylesText(t->vt->styles, c, &one, &len);
    for (size_t i = 0; i < len; i++) {
        n += TestUtf8Encode(cps[i], buf + n);
    }
    return n;
}

static bool
TestTermCellIs(test_term *t, uint16_t row, uint16_t col, const char *want, size_t n, int line)
{
    char buf[256];
    size_t got = TestTermText(t, row, col, buf);

    if (got == n && !memcmp(buf, want, n)) {
        return true;
    }
    fprintf(stderr, "line %d cell %u,%u: want %.*s got %.*s\n", line, row, col, (int)n, want, (int)got, buf);
    return false;
}

#define CELL_IS(t, row, col, lit) CHECK(TestTermCellIs((t), (row), (col), (lit), sizeof(lit) - 1, __LINE__))

static bool
TestTermCursorIs(test_term *t, uint16_t row, uint16_t col, bool pending)
{
    cursor c = VtCursor(t->vt);

    return c.row == row && c.col == col && VtGrid(t->vt)->wrap_pending == pending;
}

static bool
TestNotificationIs(vt_state *vt, const char *title, const char *body)
{
    host_requests r = VtTakeHostRequests(vt);

    if (!title) {
        return !r.notification;
    }
    return r.notification && TestStrIs(r.notification_title, title) && TestStrIs(r.notification_body, body);
}

static void
TestVtSgr(void)
{
    vt_state *vt = TestVtNew(8, 2, 2);
    test_buf dump = { 0 };
    style s;

    TestCsiOn(vt, "\x1b[48;2;30;60;90m");
    VtPrintCodepoint(vt, 'X');
    VtPrintCodepoint(vt, 'Y');
    CHECK(TestCp(vt, 0, 0) == 'X');
    CHECK(TestColorIs(TestStyleAt(vt, 0, 0).bg, 0x1e, 0x3c, 0x5a));
    TestVtDel(vt);

    vt = TestVtNew(8, 2, 2);
    TestCsiOn(vt, "\x1b[1;31m");
    VtPrintCodepoint(vt, 'A');
    TestCsiOn(vt, "\x1b[0;3m");
    VtPrintCodepoint(vt, 'B');
    TestCsiOn(vt, "\x1b[0;4m");
    VtPrintCodepoint(vt, 'C');
    CHECK(TestStyleAt(vt, 0, 0).attrs & ATTR_BOLD);
    CHECK(TestRgbEq(TestStyleAt(vt, 0, 0).fg, vt->scheme.palette[1]));
    CHECK(TestStyleAt(vt, 0, 1).attrs & ATTR_ITALIC);
    CHECK(GridAttrsUnderline(TestStyleAt(vt, 0, 2).attrs) != UNDERLINE_NONE);
    TestDumpCells(vt, &dump);
    CHECK(!strcmp(dump.ptr, "0 0 U+0041 #aa0000 #000000 B\n0 1 U+0042 #aaaaaa #000000 I\n0 2 U+0043 #aaaaaa #000000 U\n"));
    TestBufFree(&dump);
    TestVtDel(vt);

    vt = TestVtNew(8, 2, 2);
    VtPrintCodepoint(vt, 'A');
    VtPrintCodepoint(vt, 'B');
    TestCsiOn(vt, "\x1b[41m");
    VtPrintCodepoint(vt, 'C');
    VtPrintCodepoint(vt, 'D');
    TestCsiOn(vt, "\x1b[1;3H");
    TestCsiOn(vt, "\x1b[K");
    CHECK(TestCp(vt, 0, 0) == 'A');
    CHECK(TestCp(vt, 0, 2) == ' ');
    CHECK(TestRgbEq(TestStyleAt(vt, 0, 2).bg, vt->scheme.palette[1]));
    TestVtDel(vt);

    vt = TestVtNew(8, 2, 2);
    TestCsiOn(vt, "\x1b[38:2:30:60:90m");
    VtPrintCodepoint(vt, 'X');
    CHECK(TestColorIs(TestStyleAt(vt, 0, 0).fg, 30, 60, 90));
    TestVtDel(vt);

    vt = TestVtNew(8, 1, 2);
    TestCsiOn(vt, "\x1b[4;58:2:1:2:3m");
    VtPrintCodepoint(vt, 'X');
    s = TestStyleAt(vt, 0, 0);
    CHECK(GridAttrsUnderline(s.attrs) != UNDERLINE_NONE);
    CHECK(s.attrs & ATTR_UL_COLOR);
    CHECK(s.ul.r == 1 && s.ul.g == 2 && s.ul.b == 3);
    TestVtDel(vt);

    vt = TestVtNew(8, 1, 2);
    TestCsiOn(vt, "\x1b[38;2;10;20;30;48;2;40;50;60;1;3;4:3;58;2;7;8;9m");
    VtPrintCodepoint(vt, 'X');
    s = TestStyleAt(vt, 0, 0);
    CHECK((s.attrs & ATTR_BOLD) && (s.attrs & ATTR_ITALIC) && GridAttrsUnderline(s.attrs) != UNDERLINE_NONE);
    CHECK(s.fg.r == 10 && s.bg.b == 60);
    CHECK(s.attrs & ATTR_UL_COLOR);
    CHECK(s.ul.r == 7 && s.ul.g == 8 && s.ul.b == 9);
    TestVtDel(vt);

    vt = TestVtNew(8, 2, 2);
    TestCsiOn(vt, "\x1b[31;58:2::4:5:6m");
    VtEscDispatch(vt, STR("\x1b" "7"));
    TestCsiOn(vt, "\x1b[38:2::9:9:9;59m");
    VtEscDispatch(vt, STR("\x1b" "8"));
    s = VtPenStyle(vt);
    CHECK(s.attrs & ATTR_UL_COLOR);
    CHECK(s.ul.r == 4);
    CHECK(VtGrid(vt)->pen.fg_index == 1);
    TestVtDel(vt);

    vt = TestVtNew(8, 2, 2);
    TestCsiOn(vt, "\x1b[1;38;5;100;48;2;1;2;3;58:2::4:5:6m");
    VtDcsDispatch(vt, STR("\x1bP$qm\x1b\\"));
    CHECK(TAKE_REPLY_IS(vt, "\x1bP1$r0;1;38:5:100;48:2::1:2:3;58:2::4:5:6m\x1b\\"));
    TestVtDel(vt);
}

static void
TestVtScreens(void)
{
    vt_state *vt = TestVtNew(8, 2, 2);
    vt_state *v2;

    VtPrintCodepoint(vt, 'A');
    VtPrintCodepoint(vt, 'B');
    TestCsiOn(vt, "\x1b[?1049h");
    VtPrintCodepoint(vt, 'X');
    VtPrintCodepoint(vt, 'Y');
    CHECK(vt->which == 1);
    CHECK(TestCp(vt, 0, 0) == 'X');
    CHECK(GridCellAt(&vt->grids[0], 0, 0).codepoint == 'A');
    TestVtDel(vt);

    vt = TestVtNew(4, 2, 2);
    TestPrintAscii(vt, "ABCD");
    CHECK(TestCp(vt, 0, 0) == 'A' && TestCp(vt, 0, 3) == 'D');
    TestVtDel(vt);

    v2 = TestVtNew(8, 2, 2);
    VtPrintCodepoint(v2, 0x65E5);
    VtPrintCodepoint(v2, 0x672C);
    VtPrintCodepoint(v2, 0x8A9E);
    VtPrintCodepoint(v2, 'A');
    VtPrintCodepoint(v2, 'B');
    CHECK(TestCp(v2, 0, 0) == 0x65E5);
    CHECK(TestCp(v2, 0, 1) == 0);
    CHECK(TestCp(v2, 0, 6) == 'A');
    TestVtDel(v2);

    vt = TestVtNew(8, 2, 2);
    TestCsiOn(vt, "\x1b[?25$p");
    CHECK(REPLY_IS(vt, "\x1b[?25;1$y"));
    TestVtDel(vt);

    vt = TestVtNew(8, 2, 2);
    TestCsiOn(vt, "\x1b[65;1;1;1;4$x");
    CHECK(TestCp(vt, 0, 0) == 'A' && TestCp(vt, 0, 3) == 'A');
    TestCsiOn(vt, "\x1b[1;1;1;2$z");
    CHECK(TestCp(vt, 0, 0) == ' ' && TestCp(vt, 0, 2) == 'A');
    TestVtDel(vt);

    vt = TestVtNew(4, 2, 2);
    VtEscDispatch(vt, STR("\x1b#8"));
    CHECK(TestCp(vt, 0, 0) == 'E' && TestCp(vt, 1, 3) == 'E');
    TestVtDel(vt);

    vt = TestVtNew(4, 2, 8);
    VtPrintCodepoint(vt, 'A');
    VtPrintCodepoint(vt, 'B');
    VtResize(vt, 6, 3);
    CHECK(vt->cols == 6 && vt->rows == 3);
    CHECK(TestCp(vt, 0, 0) == 'A' && TestCp(vt, 0, 1) == 'B' && TestCp(vt, 0, 4) == ' ');
    VtResize(vt, 3, 2);
    CHECK(TestCp(vt, 0, 0) == 'A' && TestCp(vt, 0, 1) == 'B');
    TestVtDel(vt);

    vt = TestVtNew(4, 2, 8);
    TestPrintAscii(vt, "ABCDEFGH");
    CHECK(TestCp(vt, 0, 0) == 'A' && TestCp(vt, 0, 3) == 'D');
    CHECK(TestCp(vt, 1, 0) == 'E' && TestCp(vt, 1, 3) == 'H');
    CHECK(VtGrid(vt)->wraps[VtGrid(vt)->head % VtGrid(vt)->cap] == 1);
    TestVtDel(vt);

    vt = TestVtNew(4, 3, 8);
    TestPrintAscii(vt, "ABCD");
    CHECK(VtGrid(vt)->cursor.row == 0 && VtGrid(vt)->cursor.col == 3 && VtGrid(vt)->wrap_pending);
    CHECK(TestCp(vt, 0, 0) == 'A' && TestCp(vt, 0, 3) == 'D' && TestCp(vt, 1, 0) == ' ');
    VtPrintCodepoint(vt, 'E');
    CHECK(VtGrid(vt)->cursor.row == 1 && VtGrid(vt)->cursor.col == 1 && !VtGrid(vt)->wrap_pending);
    CHECK(TestCp(vt, 1, 0) == 'E');
    CHECK(VtGrid(vt)->wraps[VtGrid(vt)->head % VtGrid(vt)->cap] == 1);
    TestVtDel(vt);

    vt = TestVtNew(8, 3, 8);
    VtPrintCodepoint(vt, 'A');
    VtPrintCodepoint(vt, 'B');
    VtC0Dispatch(vt, 0x0A);
    CHECK(VtGrid(vt)->cursor.row == 1 && VtGrid(vt)->cursor.col == 2);
    VtPrintCodepoint(vt, 'C');
    CHECK(TestCp(vt, 1, 2) == 'C' && TestCp(vt, 1, 0) == ' ');
    TestVtDel(vt);

    vt = TestVtNew(4, 4, 8);
    TestPrintAscii(vt, "ABCD");
    VtC0Dispatch(vt, 0x0D);
    VtC0Dispatch(vt, 0x0A);
    VtPrintCodepoint(vt, 'E');
    CHECK(TestCp(vt, 0, 0) == 'A' && TestCp(vt, 0, 3) == 'D' && TestCp(vt, 1, 0) == 'E' && TestCp(vt, 2, 0) == ' ');
    CHECK(VtGrid(vt)->cursor.row == 1 && VtGrid(vt)->cursor.col == 1);
    TestVtDel(vt);

    vt = TestVtNew(4, 2, 8);
    TestPrintAscii(vt, "ABCD");
    TestCsiOn(vt, "\x1b[6n");
    CHECK(REPLY_IS(vt, "\x1b[1;4R"));
    TestVtDel(vt);

    vt = TestVtNew(4, 2, 8);
    TestPrintAscii(vt, "AABBCCDDEE");
    CHECK(TestCp(vt, 0, 0) == 'C' && TestCp(vt, 0, 3) == 'D');
    CHECK(TestCp(vt, 1, 0) == 'E' && TestCp(vt, 1, 1) == 'E' && TestCp(vt, 1, 2) == ' ');
    TestVtDel(vt);

    vt = TestVtNew(4, 2, 8);
    TestPrintAscii(vt, "AABB");
    VtC0Dispatch(vt, 0x0D);
    VtC0Dispatch(vt, 0x0A);
    TestPrintAscii(vt, "CCDD");
    CHECK(TestCp(vt, 0, 0) == 'A' && TestCp(vt, 0, 3) == 'B' && TestCp(vt, 1, 0) == 'C' && TestCp(vt, 1, 3) == 'D');
    TestVtDel(vt);

    vt = TestVtNew(4, 2, 8);
    TestPrintAscii(vt, "ABCD");
    VtBackspace(vt);
    CHECK(VtGrid(vt)->cursor.col == 3 && !VtGrid(vt)->wrap_pending);
    TestVtDel(vt);

    vt = TestVtNew(4, 2, 8);
    TestPrintAscii(vt, "AABBCCDDEEFF");
    VtViewScroll(vt, 4);
    CHECK(VtScrollOffset(vt) > 0);
    VtViewBottom(vt);
    CHECK(VtScrollOffset(vt) == 0);
    TestVtDel(vt);

    vt = TestVtNew(4, 2, 8);
    TestPrintAscii(vt, "AABBCCDDEEFF");
    CHECK(VtGrid(vt)->used > 2);
    TestCsiOn(vt, "\x1b[3J");
    CHECK(VtGrid(vt)->used == 2 && VtGrid(vt)->scroll == 0);
    TestVtDel(vt);

    vt = TestVtNew(4, 2, 2);
    VtPrintCodepoint(vt, 'A');
    TestCsiOn(vt, "\x1b[H");
    TestCsiOn(vt, "\x1b[2M");
    CHECK(TestCp(vt, 0, 0) == ' ' && TestCp(vt, 1, 0) == ' ');
    TestVtDel(vt);
}

static void
TestVtDeccraOverlap(void)
{
    enum { COLS = 12, ROWS = 8 };
    uint32_t want[ROWS][COLS];

    for (int iter = 0; iter < 400; iter++) {
        vt_state *vt = TestVtNew(COLS, ROWS, 0);
        uint32_t t = 1 + TestRandom(ROWS), l = 1 + TestRandom(COLS);
        uint32_t b = t + TestRandom(ROWS - t + 1), r = l + TestRandom(COLS - l + 1);
        uint32_t dt = 1 + TestRandom(ROWS - (b - t)), dl = 1 + TestRandom(COLS - (r - l));
        char seq[64];
        bool same = true;

        for (uint16_t y = 0; y < ROWS; y++) {
            stbsp_snprintf(seq, sizeof seq, "\x1b[%u;1H", y + 1u);
            TestCsiOn(vt, seq);
            for (uint16_t x = 0; x < COLS; x++) {
                VtPrintCodepoint(vt, 0x100 + y * COLS + x);
            }
        }
        for (uint16_t y = 0; y < ROWS; y++) {
            for (uint16_t x = 0; x < COLS; x++) {
                want[y][x] = TestCp(vt, y, x);
            }
        }
        for (uint32_t y = 0; y <= b - t; y++) {
            for (uint32_t x = 0; x <= r - l; x++) {
                want[dt - 1 + y][dl - 1 + x] = 0x100 + (t - 1 + y) * COLS + (l - 1 + x);
            }
        }
        stbsp_snprintf(seq, sizeof seq, "\x1b[%u;%u;%u;%u;1;%u;%u;1$v", t, l, b, r, dt, dl);
        TestCsiOn(vt, seq);
        for (uint16_t y = 0; y < ROWS; y++) {
            for (uint16_t x = 0; x < COLS; x++) {
                same &= TestCp(vt, y, x) == want[y][x];
            }
        }
        CHECK(same);
        TestVtDel(vt);
    }
}

static void
TestVtTabs(void)
{
    vt_state *vt = TestVtNew(24, 1, 2);
    cell before[24];
    const cell *after;
    bool same = true;

    TestCsiOn(vt, "\x1b[41m");
    VtFeedText(vt, STR("ABCDEFGHIJKLMNOPQRSTUVWX"));
    memcpy(before, VtRowCells(vt, 0), sizeof before);
    VtCarriageReturn(vt);
    TestCsiOn(vt, "\x1b[44m");
    VtC0Dispatch(vt, 0x09);
    CHECK(VtGrid(vt)->cursor.col == 8);
    TestCsiOn(vt, "\x1b[2I");
    CHECK(VtGrid(vt)->cursor.col == 23);
    after = VtRowCells(vt, 0);
    for (int i = 0; i < 24; i++) {
        same = same && before[i].codepoint == after[i].codepoint && before[i].style == after[i].style;
    }
    CHECK(same);
    VtPrintCodepoint(vt, 'Z');
    CHECK(TestCp(vt, 0, 23) == 'Z');
    TestVtDel(vt);
}

static void
TestVtHost(void)
{
    vt_state *vt = TestVtNew(8, 2, 2);
    test_term *t;
    host_requests r;

    TestCsiOn(vt, "\x1b[?1;1;0S");
    CHECK(REPLY_IS(vt, "\x1b[?1;0;256S"));
    TestVtDel(vt);

    vt = TestVtNew(8, 2, 2);
    VtOscDispatch(vt, STR("\x1b]9;4;1;0\x1b\\"));
    CHECK(TestNotificationIs(vt, NULL, NULL));
    VtOscDispatch(vt, STR("\x1b]9;4;0;0\x1b\\"));
    CHECK(TestNotificationIs(vt, NULL, NULL));
    VtOscDispatch(vt, STR("\x1b]9;9;/tmp/work\x07"));
    CHECK(TestNotificationIs(vt, NULL, NULL));
    VtOscDispatch(vt, STR("\x1b]9;hello\x07"));
    CHECK(TestNotificationIs(vt, "", "hello"));
    VtOscDispatch(vt, STR("\x1b]777;preedit;foo\x07"));
    CHECK(TestNotificationIs(vt, NULL, NULL));
    VtOscDispatch(vt, STR("\x1b]777;notify;Title;Body\x07"));
    CHECK(TestNotificationIs(vt, "Title", "Body"));
    VtOscDispatch(vt, STR("\x1b]99;i=id:d=2;\x07"));
    CHECK(TestNotificationIs(vt, NULL, NULL));
    VtOscDispatch(vt, STR("\x1b]99;i=id:d=0:p=body;saved\x07"));
    CHECK(TestNotificationIs(vt, "", "saved"));
    TestVtDel(vt);

    vt = TestVtNew(8, 2, 2);
    VtOscDispatch(vt, STR("\x1b]2;one\x07"));
    TestCsiOn(vt, "\x1b[22t");
    VtOscDispatch(vt, STR("\x1b]2;two\x07"));
    r = VtTakeHostRequests(vt);
    CHECK(r.title.ptr && TestStrIs(r.title, "two"));
    TestCsiOn(vt, "\x1b[23t");
    r = VtTakeHostRequests(vt);
    CHECK(r.title.ptr && TestStrIs(r.title, "one"));
    TestVtDel(vt);

    t = TestTermNew(8, 2);
    TERM_FEED(t, "\x1b]2;title\x07\x1b[c\x1b" "c");
    CHECK(VtTakeReply(t->vt).len != 0);
    r = VtTakeHostRequests(t->vt);
    CHECK(r.title.ptr && TestStrIs(r.title, "title"));
    TestTermDel(t);

    vt = TestVtNew(8, 2, 2);
    VtOscDispatch(vt, STR("\x1b]12;#ff0000\x07"));
    VtClearDirty(vt);
    VtOscDispatch(vt, STR("\x1b]112\x07"));
    CHECK(TestRgbEq(vt->orig.cursor, vt->scheme.cursor) && vt->orig.cursor.a == vt->scheme.cursor.a);
    CHECK(vt->line_dirty[0] != 0);
    TestVtDel(vt);

    vt = TestVtNew(8, 2, 2);
    VtDcsDispatch(vt, STR("\x1bP+q544e\x1b\\"));
    CHECK(StrFindStr(StrBufView(&vt->reply), STR("544e=")) != STR_NPOS);
    TestVtDel(vt);

    vt = TestVtNew(8, 2, 2);
    VtOscDispatch(vt, STR("\x1b]556;wrap,lcf\x07"));
    if (DEBUG_LIVE) {
        CHECK(vt->debug.overlay.wrap && vt->debug.overlay.lcf && !vt->debug.overlay.grid);
    } else {
        CHECK(!VtDebugOverlayAny(vt->debug.overlay));
    }
    TestCsiOn(vt, "\x1b[?556h");
    if (DEBUG_LIVE) {
        CHECK(VtDebugOverlayAny(vt->debug.overlay));
        CHECK(VtPrivateMode(vt, 556) == 1);
    }
    TestCsiOn(vt, "\x1b[?556l");
    CHECK(!VtDebugOverlayAny(vt->debug.overlay));
    VtOscDispatch(vt, STR("\x1b]556;off\x07"));
    CHECK(!VtDebugOverlayAny(vt->debug.overlay));
    TestVtDel(vt);

    vt = TestVtNew(8, 2, 2);
    VtOscDispatch(vt, STR("\x1b]11;rgb:ff/ff/ff\x07"));
    VtReportTheme(vt);
    CHECK(REPLY_IS(vt, "\x1b[?997;2n"));
    TestVtDel(vt);

    vt = TestVtNew(10, 2, 0);
    TestCsiOn(vt, "\x1b[>31u");
    TestCsiOn(vt, "\x1b[?u");
    CHECK(REPLY_IS(vt, "\x1b[?9u"));
    TestVtDel(vt);

    t = TestTermNew(10, 4);
    TERM_FEED(t, "\x1b[>0q\x1b_Gi=31,s=1,v=1,a=q,t=d,f=24;AAAA\x1b\\\x1b[c");
    CHECK(REPLY_IS(t->vt, "\x1bP>|ghostty\x1b\\" "\x1b_Gi=31;OK\x1b\\" "\x1b[?62;22;28c"));
    TestTermDel(t);
}

static void
TestVtColors(void)
{
    vt_state *vt = TestVtNew(8, 2, 2);
    color original = VtColorIndex(vt, 200);
    color_scheme orig, next;
    style st;

    VtOscDispatch(vt, STR("\x1b]4;200;#123456\x07"));
    TestCsiOn(vt, "\x1b[38;5;200;48:5:200;58;5;200m");
    VtPrintCodepoint(vt, 'X');
    st = GridStylesOf(vt->styles, VtCell(vt, 0, 0));
    CHECK(TestColorIs(st.fg, 0x12, 0x34, 0x56) && TestColorIs(st.bg, 0x12, 0x34, 0x56));
    CHECK(st.ul.r == 0x12 && st.ul.g == 0x34 && st.ul.b == 0x56);
    VtOscDispatch(vt, STR("\x1b]104;200\x07"));
    TestCsiOn(vt, "\x1b[38:5:200m");
    VtPrintCodepoint(vt, 'Y');
    CHECK(TestRgbEq(GridStylesOf(vt->styles, VtCell(vt, 0, 1)).fg, original));
    TestVtDel(vt);

    vt = TestVtNew(8, 2, 2);
    orig = vt->orig;
    VtOscDispatch(vt, STR("\x1b]4;1;#123456\x07"));
    VtOscDispatch(vt, STR("\x1b]104\x07"));
    CHECK(TestRgbEq(vt->table[1], orig.palette[1]) && TestRgbEq(vt->scheme.palette[1], orig.palette[1]));
    VtPrintCodepoint(vt, 'a');
    TestCsiOn(vt, "\x1b[38;2;170;170;170;48;2;0;0;0m");
    VtPrintCodepoint(vt, 'b');
    VtOscDispatch(vt, STR("\x1b]10;#112233\x07"));
    VtOscDispatch(vt, STR("\x1b]11;#123456\x07"));
    CHECK(TestColorIs(TestStyleAt(vt, 0, 0).fg, 0x11, 0x22, 0x33));
    CHECK(TestColorIs(TestStyleAt(vt, 0, 0).bg, 0x12, 0x34, 0x56));
    CHECK(TestRgbEq(TestStyleAt(vt, 0, 1).fg, orig.fg) && TestRgbEq(TestStyleAt(vt, 0, 1).bg, orig.bg));
    TestCsiOn(vt, "\x1b[39;49m");
    VtPrintCodepoint(vt, 'c');
    CHECK(TestColorIs(TestStyleAt(vt, 0, 2).fg, 0x11, 0x22, 0x33));
    CHECK(TestColorIs(TestStyleAt(vt, 0, 2).bg, 0x12, 0x34, 0x56));
    VtOscDispatch(vt, STR("\x1b]110\x07"));
    VtOscDispatch(vt, STR("\x1b]111\x07"));
    CHECK(TestRgbEq(TestStyleAt(vt, 0, 2).fg, orig.fg) && TestRgbEq(TestStyleAt(vt, 0, 2).bg, orig.bg));
    TestVtDel(vt);

    vt = TestVtNew(4, 2, 2);
    original = vt->scheme.bg;
    VtPrintCodepoint(vt, 'a');
    VtXtPushColors(vt, 0);
    VtOscDispatch(vt, STR("\x1b]11;#123456\x07"));
    VtPrintCodepoint(vt, 'b');
    TestCsiOn(vt, "\x1b[48;2;18;52;86m");
    VtPrintCodepoint(vt, 'c');
    VtXtPopColors(vt, 0);
    CHECK(TestRgbEq(vt->scheme.bg, original));
    CHECK(TestRgbEq(TestStyleAt(vt, 0, 0).bg, original) && TestRgbEq(TestStyleAt(vt, 0, 1).bg, original));
    CHECK(TestColorIs(TestStyleAt(vt, 0, 2).bg, 18, 52, 86));
    TestCsiOn(vt, "\x1b[49m");
    VtPrintCodepoint(vt, 'd');
    CHECK(TestRgbEq(TestStyleAt(vt, 0, 3).bg, original));
    TestVtDel(vt);

    vt = TestVtNew(8, 2, 2);
    TestCsiOn(vt, "\x1b[#P");
    VtOscDispatch(vt, STR("\x1b]4;1;rgb:12/34/56\x07"));
    TestCsiOn(vt, "\x1b[#Q");
    CHECK(TestRgbEq(VtColorIndex(vt, 1), vt->scheme.palette[1]));
    TestCsiOn(vt, "\x1b[31m");
    VtPrintCodepoint(vt, 'x');
    next = vt->scheme;
    next.palette[1] = (color){ 200, 10, 10, 255 };
    VtApplyScheme(vt, &next);
    CHECK(TestRgbEq(GridStylesOf(vt->styles, VtCell(vt, 0, 0)).fg, next.palette[1]));
    TestVtDel(vt);

    vt = TestVtNew(4, 1, 0);
    TestCsiOn(vt, "\x1b[4:3m");
    VtPrintCodepoint(vt, 'x');
    TestCsiOn(vt, "\x1b[1;1;1;1;4$t");
    CHECK(GridAttrsUnderline(TestStyleAt(vt, 0, 0).attrs) == UNDERLINE_NONE);
    TestCsiOn(vt, "\x1b[1;1;1;1;4$t");
    CHECK(GridAttrsUnderline(TestStyleAt(vt, 0, 0).attrs) == UNDERLINE_SINGLE);
    TestVtDel(vt);
}

static void
TestVtReflow(void)
{
    vt_state *vt = TestVtNew(8, 2, 16);

    TestPrintAscii(vt, "ABCDEFGH");
    VtResize(vt, 4, 4);
    CHECK(TestCp(vt, 0, 0) == 'A' && TestCp(vt, 0, 3) == 'D' && TestCp(vt, 1, 0) == 'E' && TestCp(vt, 1, 3) == 'H');
    VtResize(vt, 8, 2);
    CHECK(TestCp(vt, 0, 0) == 'A' && TestCp(vt, 0, 7) == 'H' && TestCp(vt, 1, 0) == ' ');
    TestVtDel(vt);

    vt = TestVtNew(4, 2, 2);
    VtPrintCodepoint(vt, 'a');
    VtPrintCodepoint(vt, 'b');
    VtPrintCodepoint(vt, 0x754C);
    VtResize(vt, 5, 2);
    VtPrintCodepoint(vt, 'X');
    CHECK(TestCp(vt, 0, 3) == 0 && TestCp(vt, 0, 4) == 'X');
    TestVtDel(vt);

    vt = TestVtNew(4, 4, 16);
    VtFeedText(vt, STR("ab\xe7\x95\x8c"));
    VtResize(vt, 3, 4);
    VtFeedText(vt, STR("Z"));
    CHECK(TestCp(vt, 1, 1) == 0 && TestCp(vt, 1, 2) == 'Z');
    TestVtDel(vt);

    vt = TestVtNew(4, 4, 16);
    VtGrid(vt)->pen.bg = (color){ 200, 0, 0, 255 };
    VtFeedText(vt, STR(" "));
    VtGrid(vt)->pen.bg = vt->scheme.bg;
    VtResize(vt, 5, 4);
    CHECK(TestStyleAt(vt, 0, 0).bg.r == 200);
    TestVtDel(vt);

    vt = TestVtNew(4, 4, 16);
    VtFeedText(vt, STR("AAAABBBBCCCCDDDD"));
    VtResize(vt, 4, 2);
    CHECK(TestCp(vt, VtCursor(vt).row, 0) == 'D');
    CHECK(VtGrid(vt)->wrap_pending);
    TestVtDel(vt);
}

static void
TestVtImages(void)
{
    vt_state *vt = TestVtNew(10, 4, 0);
    const kitty_placement *p;
    uint64_t w, h;
    char header[600];
    size_t n;
    bool clear = true;

    VtSetPixelSize(vt, 8, 16, 80, 64);
    VtDcsDispatch(vt, STR("\x1bPq#1;2;100;0;0~~\x1b\\"));
    CHECK(vt->kitty.placements_len == 1);
    p = &vt->kitty.placements[0];
    GraphicsKittyPlacementPixelSize(p, GraphicsKittyStoreFind(&vt->kitty, p->image_id), 8, 16, &w, &h);
    CHECK(w == 2 && h == 6);
    CHECK(VtGrid(vt)->cursor.row == 1);
    TestVtDel(vt);

    vt = TestVtNew(10, 4, 0);
    TestCsiOn(vt, "\x1b[?2;3;65535;65535S");
    CHECK(TAKE_REPLY_IS(vt, "\x1b[?2;0;2048;2048S"));
    VtResize(vt, 400, 4);
    TestCsiOn(vt, "\x1b[?2;1S");
    CHECK(TAKE_REPLY_IS(vt, "\x1b[?2;0;3200;2048S"));
    TestCsiOn(vt, "\x1b[?2;2S");
    CHECK(TAKE_REPLY_IS(vt, "\x1b[?2;0;3200;64S"));
    TestVtDel(vt);

    vt = TestVtNew(8, 8, 8);
    vt->flags.sixel_private_palette = false;
    n = (size_t)stbsp_snprintf(header, sizeof header, "\x1bP0;1;");
    for (int i = 0; i < 256; i++) {
        header[n++] = '0';
        header[n++] = ';';
    }
    memcpy(header + n, "q?\x1b\\", 4);
    n += 4;
    VtDcsDispatch(vt, (str){ header, n });
    CHECK(vt->kitty.images_len == 1);
    if (vt->kitty.images_len == 1) {
        const kitty_image *img = &vt->kitty.images[0];

        CHECK(img->rgba != NULL);
        for (size_t i = 3; img->rgba && i < (size_t)img->width * img->height * 4; i += 4) {
            clear = clear && img->rgba[i] == 0;
        }
        CHECK(clear);
    }
    TestVtDel(vt);

    vt = TestVtNew(8, 4, 8);
    VtSetPixelSize(vt, 1, 6, 0, 0);
    VtIndex(vt);
    VtDcsDispatch(vt, STR("\x1bPq#0;2;100;0;0#0~~\x1b\\"));
    CHECK(vt->kitty.placements_len == 1);
    CHECK(vt->kitty.placements[0].row == 1);
    CHECK(vt->kitty.placements[0].row - VtImageBase(vt) == 1);
    for (int k = 0; k < 3; k++) {
        VtRegionScrollUp(vt, 1);
    }
    CHECK(vt->kitty.placements[0].row - VtImageBase(vt) == -2);
    VtGrid(vt)->scroll = 3;
    CHECK(vt->kitty.placements[0].row - VtImageBase(vt) == 1);
    VtGrid(vt)->scroll = 0;
    while (VtOldestLine(vt) <= 1) {
        VtRegionScrollUp(vt, 1);
    }
    CHECK(vt->kitty.placements_len == 0 && vt->kitty.images_len == 0);
    TestVtDel(vt);

    vt = TestVtNew(8, 8, 20);
    VtSetPixelSize(vt, 4, 4, 0, 0);
    VtGrid(vt)->cursor = (cursor){ 1, 7 };
    VtGrid(vt)->wrap_pending = true;
    VtFeedKitty(vt, STR("\x1b_Ga=T,f=32,s=1,v=1,i=8,q=2;/wAA/w==\x1b\\"), NULL);
    CHECK(VtCursor(vt).row == 2 && VtCursor(vt).col == 7 && !VtGrid(vt)->wrap_pending);
    VtPrintPlain(vt, STR("Z"));
    CHECK(TestCp(vt, 2, 7) == 'Z');
    TestVtDel(vt);

    vt = TestVtNew(8, 8, 20);
    VtSetPixelSize(vt, 4, 4, 0, 0);
    VtFeedKitty(vt, STR("\x1b_Ga=T,f=32,s=1,v=1,i=8,q=2;/wAA/w==\x1b\\"), NULL);
    CHECK(VtLineDirty(vt, 0) && VtLineDirty(vt, 7));
    VtClearDirty(vt);
    VtFeedKitty(vt, STR("\x1b_Ga=q,t=d,i=31,q=2;AAAA\x1b\\"), NULL);
    VtFeedKitty(vt, STR("\x1b_Ga=d,d=i,i=99,q=2;\x1b\\"), NULL);
    clear = true;
    for (uint16_t r = 0; r < vt->rows; r++) {
        clear = clear && !VtLineDirty(vt, r);
    }
    CHECK(clear);
    VtFeedKitty(vt, STR("\x1b_Ga=d,d=I,i=8,q=2;\x1b\\"), NULL);
    CHECK(VtLineDirty(vt, 0) && VtLineDirty(vt, 7));
    TestVtDel(vt);

    vt = TestVtNew(8, 4, 20);
    VtSetPixelSize(vt, 4, 4, 0, 0);
    VtFeedKitty(vt, STR("\x1b_Ga=T,f=32,s=1,v=1,i=8,q=2;/wAA/w==\x1b\\"), NULL);
    CHECK(VtCursor(vt).row == 1 && VtCursor(vt).col == 1);
    VtResize(vt, 4, 4);
    CHECK(VtCursor(vt).row == 1 && VtCursor(vt).col == 1);
    TestVtDel(vt);

    vt = TestVtNew(4, 4, 8);
    VtSetPixelSize(vt, 4, 4, 0, 0);
    VtGrid(vt)->cursor = (cursor){ 3, 0 };
    VtDcsDispatch(vt, STR("\x1bPq#1;2;100;0;0#1~\x1b\\"));
    CHECK(VtGrid(vt)->base == 2);
    CHECK(VtCursor(vt).row == 3 && VtCursor(vt).col == 0);
    CHECK(vt->kitty.placements_len == 1 && vt->kitty.placements[0].row == 3);
    CHECK(vt->kitty.placements[0].row - VtImageBase(vt) == 1);
    TestVtDel(vt);
}

static void
TestVtPlaceholders(void)
{
    test_term *t = TestTermNew(10, 6);
    uint32_t gen;

    VtSetPixelSize(t->vt, 4, 4, 0, 0);
    TERM_FEED(t, "\x1b_Ga=T,U=1,q=2,f=32,s=2,v=1,i=42,c=2,r=1;/wAA/wAA//8=\x1b\\");
    CHECK(TestTermCursorIs(t, 0, 0, false));
    CHECK(GraphicsKittyStoreVirtual(&t->vt->kitty, 42));
    CHECK(t->vt->kitty.placements_len == 0);
    TERM_FEED(t, "\x1b[38;5;42m\xf4\x8e\xbb\xae\xcc\x85\xcc\x85\xf4\x8e\xbb\xae\xcc\x85\xcc\x8d\x1b[39m");
    CHECK(TestTermCursorIs(t, 0, 2, false));
    CHECK(GridStyleImage(GridStylesOf(t->vt->styles, VtCell(t->vt, 0, 0))) == 42);
    CHECK(GridStyleImage(GridStylesOf(t->vt->styles, VtCell(t->vt, 0, 1))) == 42);
    TERM_FEED(t, "\r\n\x1b[38;2;0;1;2m\xf4\x8e\xbb\xae\xcc\x85\xcc\x85");
    CHECK(GridStyleImage(GridStylesOf(t->vt->styles, VtCell(t->vt, 1, 0))) == 0x000102);
    TERM_FEED(t, "\r\n\x1b[38;5;42m\x1b[38;2;9;9;9m\xf4\x8e\xbb\xae\xcc\x85\xcc\x85");
    CHECK(GridStyleImage(GridStylesOf(t->vt->styles, VtCell(t->vt, 2, 0))) == 0x090909);
    TERM_FEED(t, "\r\n\x1b[?2027h\x1b[38;5;42m\xf4\x8e\xbb\xae\xcc\x85\xcc\x85\x1b[?2027l");
    CHECK(GridStyleImage(GridStylesOf(t->vt->styles, VtCell(t->vt, 3, 0))) == 42);
    TERM_FEED(t, "\r\n\x1b[38;5;42me\xcc\x81");
    CHECK(GridStyleImage(GridStylesOf(t->vt->styles, VtCell(t->vt, 4, 0))) == 0);

    /* The image's style is one too many, and renumbers the one that the rest is written in. */
    TERM_FEED(t, "\r\n");
    for (int i = 0; i < 50; i++) {
        char seq[32];

        TestTermFeedN(t, seq, (size_t)stbsp_snprintf(seq, sizeof seq, "\x1b[38;2;%d;7;7mx\r", i));
    }
    t->vt->styles->limit = (uint32_t)t->vt->styles->list_len + 1;
    gen = t->vt->styles->gen;
    TERM_FEED(t, "\x1b[38;5;43m\xf4\x8e\xbb\xae\xcc\x85\xcc\x85\xc3\xa9\xc3\xa9");
    CHECK(t->vt->styles->gen != gen);
    for (uint16_t col = 0; col < 3; col++) {
        CHECK(VtColorEqual(GridStylesOf(t->vt->styles, VtCell(t->vt, 5, col)).fg, VtColorIndex(t->vt, 43)));
    }
    TERM_FEED(t, "\x1b_Ga=d,d=I,i=42,q=2\x1b\\");
    CHECK(!GraphicsKittyStoreVirtual(&t->vt->kitty, 42));
    CHECK(GraphicsKittyStoreFind(&t->vt->kitty, 42) == NULL);
    TestTermDel(t);
}

static void
TestVtLargeKitty(void)
{
    enum { W = 3840, H = 2160 };
    size_t raw_len = (size_t)W * H * 4;
    uint8_t *rgba = malloc(raw_len);
    char *b64 = malloc((raw_len + 2) / 3 * 4 + 1);
    size_t b64_len;

    for (size_t i = 0; i < raw_len; i++) {
        rgba[i] = (uint8_t)((uint64_t)i * 2654435761u >> 7);
    }
    b64_len = TestBase64Encode(rgba, raw_len, b64);
    for (int chunked = 1; chunked >= 0; chunked--) {
        test_buf stream = { 0 };
        ring *r;
        vt_state *vt;
        const kitty_image *img;
        char head[96];

        if (chunked) {
            size_t off = 0;

            while (off < b64_len) {
                size_t end = off + 4096 < b64_len ? off + 4096 : b64_len;
                int more = end < b64_len;
                int n = off == 0 ? stbsp_snprintf(head, sizeof head, "\x1b_Ga=T,f=32,s=%d,v=%d,i=7,q=2,c=20,r=10,m=%d;", W, H, more)
                                 : stbsp_snprintf(head, sizeof head, "\x1b_Gm=%d;", more);

                TestBufPut(&stream, head, (size_t)n);
                TestBufPut(&stream, b64 + off, end - off);
                TestBufPut(&stream, "\x1b\\", 2);
                off = end;
            }
        } else {
            int n = stbsp_snprintf(head, sizeof head, "\x1b_Ga=T,f=32,s=%d,v=%d,i=7,q=2,c=20,r=10;", W, H);

            TestBufPut(&stream, head, (size_t)n);
            TestBufPut(&stream, b64, b64_len);
            TestBufPut(&stream, "\x1b\\", 2);
        }
        CHECK((r = TestRingNew(64 * 1024)) != NULL);
        vt = TestVtNew(80, 24, 100);
        RingFeedAll(r, VtSink(vt), (str){ stream.ptr, stream.len });
        img = GraphicsKittyStoreFind(&vt->kitty, 7);
        CHECK(img != NULL);
        if (img) {
            CHECK(img->width == W);
            CHECK(vt->kitty.placements_len == 1);
            VtPrepareImages(vt);
            img = GraphicsKittyStoreFind(&vt->kitty, 7);
            CHECK(img && img->rgba && !memcmp(img->rgba, rgba, raw_len));
            CHECK(!vt->kitty.chunks.base);
            CHECK(r->stream.committed <= 1024 * 1024);
        }
        TestVtDel(vt);
        RingRelease(r);
        TestBufFree(&stream);
    }
    free(b64);
    free(rgba);
}

static void
TestVtPrintPaths(void)
{
    static const char text[] = "abcdefghijklmnopqrstuvwxyz0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZ!#$%";
    static const struct {
        uint16_t col;
        bool     wrap, insert, dec, pending;
    } cases[] = {
        { 0, true, false, false, false }, { 5, true, false, false, false }, { 9, true, false, false, true },
        { 3, false, false, false, false }, { 2, true, true, false, false }, { 1, true, false, true, false },
    };
    static const size_t lens[] = { 1, 7, 10, 23, sizeof text - 1 };
    static const char sample[] =
        "\xe6\x97\xa6\xe6\xb5\xb7\xe5\x8f\xb8\xe6\x9c\x89\xe5\xb9\xbc\xe9\x9b\x9e\xe2\x80\x98\xe2\x80\x99\xe2\x80\x9c"
        "\xe2\x80\x9d\xf0\x9f\x98\x80\xf0\x9f\x98\x9b \xe2\x80\x94\xe2\x80\x93\xc2\xa7\xc2\xb6 \xc3\x80\xc3\x81\xc3\x82 "
        "\xc5\xab\xcc\x80n\xcc\x82o\xe1\xb7\xb5H\xcc\xa8 a\xcc\x81\xcc\x82\xcc\x83x\xff\xc3\n\t\xc3\xa9\xe6\x9c\x80\xe5"
        "\xbe\x8c";
    static const uint16_t widths[] = { 5, 7, 13 };
    vt_state *a, *b;

    for (size_t ci = 0; ci < sizeof cases / sizeof *cases; ci++) {
        for (size_t li = 0; li < sizeof lens / sizeof *lens; li++) {
            vt_state *vts[2];
            bool same = true;

            a = TestVtNew(10, 4, 4);
            b = TestVtNew(10, 4, 4);
            vts[0] = a;
            vts[1] = b;
            for (int k = 0; k < 2; k++) {
                vt_state *vt = vts[k];

                TestCsiOn(vt, "\x1b[1;31m");
                vt->flags.auto_wrap = cases[ci].wrap;
                vt->flags.insert_mode = cases[ci].insert;
                if (cases[ci].dec) {
                    vt->charsets.g[0] = CHARSET_DEC_SPECIAL;
                }
                VtGrid(vt)->cursor = (cursor){ 1, cases[ci].col };
                VtGrid(vt)->wrap_pending = cases[ci].pending;
                VtClearDirty(vt);
            }
            VtPrintPlain(a, (str){ text, lens[li] });
            for (size_t i = 0; i < lens[li]; i++) {
                VtPrintCodepoint(b, (uint8_t)text[i]);
            }
            for (uint16_t r = 0; r < 4; r++) {
                same = same && TestSameCellRange(b, VtRowCells(b, r), a, VtRowCells(a, r), 10);
                same = same && VtLineDirty(b, r) == VtLineDirty(a, r);
            }
            CHECK(same);
            CHECK(TestCursorEq(a, b) && a->last_cp == b->last_cp);
            TestVtDel(a);
            TestVtDel(b);
        }
    }

    a = TestVtNew(7, 3, 8);
    b = TestVtNew(7, 3, 8);
    VtPrintCodepoint(a, 'z');
    VtRep(a, 12);
    for (int i = 0; i < 13; i++) {
        VtPrintCodepoint(b, 'z');
    }
    CHECK(TestSameDump(a, b, false));
    CHECK(TestCursorEq(a, b));
    TestVtDel(a);
    TestVtDel(b);

    for (size_t wi = 0; wi < sizeof widths / sizeof *widths; wi++) {
        for (int shaping = 1; shaping >= 0; shaping--) {
            a = TestVtNew(widths[wi], 4, 8);
            b = TestVtNew(widths[wi], 4, 8);
            a->flags.grapheme_shaping = shaping;
            b->flags.grapheme_shaping = shaping;
            for (int k = 0; k < 3; k++) {
                VtFeedText(a, TEST_S(sample));
                TestFeedTextReference(b, sample, sizeof sample - 1);
            }
            CHECK(TestSameDump(a, b, true));
            CHECK(TestCursorEq(a, b));
            TestVtDel(a);
            TestVtDel(b);
        }
    }
}

static void
TestVtRandomText(void)
{
    static const char *pieces[] = {
        "\xe6\x97\xa6", "\xe6\xb5\xb7", "\xef\xbc\x9a", "\xe9\x9b\x9e", "\xc3\xa9", "\xc3\x9f", "\xce\xa9",
        "\xf0\x9f\x98\x80", "\xcc\x81", "\xcd\xaf", "\xe2\x80\x8d", "a", "Zq", " ", "hello world ", "\n", "\r", "\t",
        "\x08", "\x0e", "\x0f", "\x7f", "\xff", "\x80", "\xc3", "\xe6\x97", "\xed\xa0\x80", "\xe6\x41\x42",
        "0123456789012345678901234567890123456789",
    };
    size_t npieces = sizeof pieces / sizeof *pieces;
    char text[700];
    int bad = 0;

    for (int round = 0; round < 400; round++) {
        size_t len = 0;
        size_t target = TestRandom(sizeof text - 64);
        bool clean = TestRandom(2);
        uint16_t cols = (uint16_t)(2 + TestRandom(30));
        bool shaping = TestRandom(2), wrap = TestRandom(4) != 0, insert = TestRandom(6) == 0;
        bool g1 = TestRandom(2), ghost = TestRandom(5) == 0;
        vt_state *a, *b, *vts[2];

        while (len < target) {
            const char *p = pieces[TestRandom(clean ? 15 : (uint32_t)npieces)];
            size_t n = strlen(p);

            memcpy(text + len, p, n);
            len += n;
        }
        a = TestVtNew(cols, 5, 12);
        b = TestVtNew(cols, 5, 12);
        vts[0] = a;
        vts[1] = b;
        for (int k = 0; k < 2; k++) {
            vts[k]->flags.grapheme_shaping = shaping;
            vts[k]->flags.auto_wrap = wrap;
            vts[k]->flags.insert_mode = insert;
            if (g1) {
                vts[k]->charsets.g[1] = CHARSET_DEC_SPECIAL;
            }
            TestCsiOn(vts[k], "\x1b[1;31m");
            vts[k]->ghost = ghost;
        }
        VtFeedText(a, (str){ text, len });
        TestFeedTextReference(b, text, len);
        if (!ghost && !TestSameDump(a, b, true)) {
            bad++;
        }
        if (!TestCursorEq(a, b) || a->last_cp != b->last_cp || memcmp(&a->charsets, &b->charsets, sizeof a->charsets)) {
            bad++;
        }
        TestVtDel(a);
        TestVtDel(b);
        if (bad) {
            fprintf(stderr, "random text round %d\n", round);
            break;
        }
    }
    CHECK(bad == 0);
}

static void
TestVtRingPair(ring *ra, ring *rb, vt_state *a, vt_state *b, const char *piece, size_t n)
{
    RingAppend(ra, (str){ piece, n });
    RingDrain(ra, VtSink(a), DRAIN_PRESSURE);
    RingAppend(rb, (str){ piece, n });
    RingDrain(rb, VtSink(b), DRAIN_PRESSURE);
}

static void
TestVtStyleCompaction(void)
{
    static const char *pieces[] = {
        "hello", " world", "\r\n", "\n", "\t", "\x1b[41m", "\x1b[0m", "\x1b[1;4:3;58:2:9:8:7m", "\x1b[K", "\x1b[1K",
        "\x1b[2K", "\x1b[J", "\x1b[2J", "\x1b[3J", "\x1b[3@", "\x1b[2P", "\x1b[4X", "\x1b[2;5r", "\x1b[r", "\x1b[S",
        "\x1b[T", "\x1b[2L", "\x1b[M", "\x1b[H", "\x1b[5;9H", "\x1bM", "\x1b[?1049h", "\x1b[?1049l", "\x1b#8",
        "\xe6\x97\xa6\xe6\xb5\xb7\xf0\x9f\x98\x80", "e\xcc\x81", "x\x1b[7b", "\x1b]11;#102030\x07",
        "\x1b]10;#c0c0c0\x07", "\x1b]111\x07", "\x1b[2;3;4;6$z", "\x1b[1;1;3;5;7$r", "\x1b[65;2;2;3;5$x",
        "\x1b]8;;http://x\x07", "\x1b]8;;\x07", "\x1b[39;49m", "\x1b[7m", "\x1b[2;3;4;6;1;1;1$v",
    };
    int bad = 0;

    for (int round = 0; round < 12 && !bad; round++) {
        ring *ra, *rb;
        vt_state *a = TestVtNew(13, 6, 30), *b = TestVtNew(13, 6, 30);
        uint32_t gens = 0;

        ra = TestRingNew(TEST_RING);
        rb = TestRingNew(TEST_RING);
        CHECK(ra && rb);
        ra->exact = rb->exact = true;
        a->styles->limit = 16;
        for (int step = 0; step < 1500; step++) {
            char buf[48];
            const char *piece;
            size_t n;
            uint32_t gen = a->styles->gen;

            if (TestRandom(3) == 0) {
                n = (size_t)stbsp_snprintf(buf, sizeof buf, "\x1b[38;2;%u;%u;%u;48;5;%um", TestRandom(256), TestRandom(256),
                                     TestRandom(4), TestRandom(256));
                piece = buf;
            } else {
                piece = pieces[TestRandom(sizeof pieces / sizeof *pieces)];
                n = strlen(piece);
            }
            TestVtRingPair(ra, rb, a, b, piece, n);
            if (a->styles->gen != gen) {
                gens++;
            }
            if (step % 211 == 210) {
                uint16_t cols = (uint16_t)(8 + TestRandom(10));

                VtResize(a, cols, 6);
                VtResize(b, cols, 6);
            }
            if (step % 307 == 306) {
                color_scheme next = a->scheme;

                next.palette[TestRandom(16)] = (color){ (uint8_t)TestRandom(256), 1, 2, 255 };
                VtApplyScheme(a, &next);
                VtApplyScheme(b, &next);
            }
            if (!TestSameGrids(b, a)) {
                fprintf(stderr, "style compaction round %d step %d\n", round, step);
                bad++;
                break;
            }
        }
        CHECK(gens > 20);
        CHECK(a->styles->list_len <= a->styles->limit);
        TestVtDel(a);
        TestVtDel(b);
        RingRelease(ra);
        RingRelease(rb);
    }
    CHECK(bad == 0);
}

static void
TestVtExtents(void)
{
    static const char *pieces[] = {
        "hello", " world", "\r\n", "\n", "\t", "\x1b[41m", "\x1b[0m", "\x1b[44;33m", "\x1b[K", "\x1b[1K", "\x1b[2K",
        "\x1b[J", "\x1b[1J", "\x1b[2J", "\x1b[3J", "\x1b[3@", "\x1b[2P", "\x1b[4X", "\x1b[2;5r", "\x1b[r", "\x1b[S",
        "\x1b[T", "\x1b[2L", "\x1b[M", "\x1b[H", "\x1b[5;9H", "\x1bM", ("\x1b" "D"), "\x1b[4h", "\x1b[4l", "x\x1b[7b",
        "\xe6\x97\xa6\xe6\xb5\xb7\xf0\x9f\x98\x80", "e\xcc\x81", "\x1b[?1049h", "\x1b[?1049l", "\x1b#8", "\x1b[?7l",
        "\x1b[?7h", "\x1b]11;#102030\x07", "\x1b[2;3;4;6$z", "\x1b[65;2;2;3;5$x", "0123456789012345678901234567890",
    };
    int bad = 0;

    for (int round = 0; round < 40 && !bad; round++) {
        ring *ra, *rb;
        vt_state *a = TestVtNew(13, 6, 20), *b = TestVtNew(13, 6, 20);

        ra = TestRingNew(TEST_RING);
        rb = TestRingNew(TEST_RING);
        CHECK(ra && rb);
        ra->exact = rb->exact = true;
        b->grids[0].lazy_clear = b->grids[1].lazy_clear = false;
        for (int step = 0; step < 400 && !bad; step++) {
            const char *piece = pieces[TestRandom(sizeof pieces / sizeof *pieces)];

            TestVtRingPair(ra, rb, a, b, piece, strlen(piece));
            if (step % 97 == 96) {
                uint16_t cols = (uint16_t)(8 + TestRandom(10));

                VtResize(a, cols, 6);
                VtResize(b, cols, 6);
                b->grids[0].lazy_clear = b->grids[1].lazy_clear = false;
            }
            for (int k = 0; k < 2; k++) {
                const grid *ga = &a->grids[k], *gb = &b->grids[k];
                size_t n = (size_t)ga->cap * ga->width;

                if ((size_t)gb->cap * gb->width != n || memcmp(ga->cells, gb->cells, n * sizeof *ga->cells)) {
                    fprintf(stderr, "extents round %d step %d grid %d\n", round, step, k);
                    bad++;
                    break;
                }
            }
        }
        TestVtDel(a);
        TestVtDel(b);
        RingRelease(ra);
        RingRelease(rb);
    }
    CHECK(bad == 0);
}

static void
TestVtPruning(void)
{
    static const char *pieces[] = {
        "hello ", "x", "\r\n", "\r\n", "\x1b[m", "\x1b[0m", "\x1b[1m", "\x1b[31m", "\x1b[44;33m", "\x1b[0;4m",
        "\x1b[;7m", "\x1b[38;5;9m", "\x1b[38;2;1;2;3m", "\x1b[3m", "\x1b[22m", "\x1b" "7", "\x1b" "8", "\x1b[s",
        "\x1b[2J", "\x1b[H", "\x1b[?1049h", "\x1b[?1049l", "\x1b" "c",
    };
    int bad = 0;

    for (int round = 0; round < 60 && !bad; round++) {
        ring *ra, *rb;
        vt_state *a = TestVtNew(13, 4, 20), *b = TestVtNew(13, 4, 20);

        ra = TestRingNew(TEST_RING);
        rb = TestRingNew(TEST_RING);
        CHECK(ra && rb);
        rb->exact = true;
        for (int step = 0; step < 40 && !bad; step++) {
            uint32_t idx[30];

            for (int i = 0; i < 30; i++) {
                idx[i] = TestRandom(sizeof pieces / sizeof *pieces);
            }
            for (int i = 0; i < 30; i++) {
                RingAppend(ra, (str){ pieces[idx[i]], strlen(pieces[idx[i]]) });
                RingAppend(rb, (str){ pieces[idx[i]], strlen(pieces[idx[i]]) });
            }
            RingDrain(ra, VtSink(a), DRAIN_PRESSURE);
            RingDrain(rb, VtSink(b), DRAIN_PRESSURE);
            for (int k = 0; k < 2; k++) {
                const pen *pa = &a->grids[k].pen, *pb = &b->grids[k].pen;

                if (pa->attrs != pb->attrs || memcmp(&pa->fg, &pb->fg, sizeof pa->fg) ||
                    memcmp(&pa->bg, &pb->bg, sizeof pa->bg)) {
                    fprintf(stderr, "pruning round %d step %d grid %d\n", round, step, k);
                    bad++;
                    break;
                }
            }
        }
        TestVtDel(a);
        TestVtDel(b);
        RingRelease(ra);
        RingRelease(rb);
    }
    CHECK(bad == 0);
}

static void
TestVtDeadLines(void)
{
    static const char *pool[] = { "a", "Z", " ", "~", "\x7f", "\xc3\xa9", "\xe6\x97\xa6", "\xf0\x9f\x98\x80", "\xc2",
                                  "\xe6\x97", "\xf0\x9f", "\x80", "\xff", "\xc2" "A", "\xe6" "A\x97", "\xcc\x81" };
    char line[60 * 4 + 2];
    int bad = 0, skipped = 0;

    for (int round = 0; round < 3000 && !bad; round++) {
        size_t len = 0;
        uint32_t n = TestRandom(60);

        for (uint32_t i = 0; i < n; i++) {
            const char *p = pool[TestRandom(sizeof pool / sizeof *pool)];

            memcpy(line + len, p, strlen(p));
            len += strlen(p);
        }
        line[len++] = '\r';
        for (int wrap = 1; wrap >= 0; wrap--) {
            vt_state *a = TestVtNew(9, 4, 8), *b = TestVtNew(9, 4, 8), *vts[2] = { a, b };

            for (int k = 0; k < 2; k++) {
                vts[k]->flags.auto_wrap = wrap;
                VtGrid(vts[k])->cursor.row = 3;
                vts[k]->last_cp = 'Q';
                vts[k]->ghost = true;
            }
            if (VtSkipDeadLine(a, (str){ line, len })) {
                skipped++;
                VtFeedText(b, (str){ line, len });
                if (a->last_cp != b->last_cp || !TestCursorEq(a, b)) {
                    fprintf(stderr, "dead line round %d wrap %d\n", round, wrap);
                    bad++;
                }
            }
            TestVtDel(a);
            TestVtDel(b);
        }
    }
    CHECK(bad == 0);
    CHECK(skipped > 100);
}

static void
TestVtClusters(void)
{
    test_term *t = TestTermNew(8, 3);
    test_buf dump = { 0 };

    TERM_FEED(t, "e\xcc\x81\xcc\x82x");
    CELL_IS(t, 0, 0, "e\xcc\x81\xcc\x82");
    CELL_IS(t, 0, 1, "x");
    CHECK(TestTermCursorIs(t, 0, 2, false));
    CHECK(GridCellIsCluster(VtCell(t->vt, 0, 0)));
    CHECK(!GridCellIsCluster(VtCell(t->vt, 0, 1)));
    TERM_FEED(t, "\r\n\xcc\x81" "a");
    CELL_IS(t, 1, 0, "a");
    TERM_FEED(t, "\xe1\x84\x80\xe1\x85\xa1\xe1\x86\xa8\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9");
    CELL_IS(t, 1, 1, "\xe1\x84\x80\xe1\x85\xa1\xe1\x86\xa8");
    CELL_IS(t, 1, 3, "\xf0\x9f\x91\xa8\xe2\x80\x8d");
    CELL_IS(t, 1, 4, "");
    CELL_IS(t, 1, 5, "\xf0\x9f\x91\xa9");
    CHECK(TestTermCursorIs(t, 1, 7, false));
    TERM_FEED(t, "\r\na\xef\xb8\x8f\xe2\x9d\xa4\xef\xb8\x8f" "b");
    CELL_IS(t, 2, 0, "a");
    CELL_IS(t, 2, 1, "\xe2\x9d\xa4\xef\xb8\x8f");
    CELL_IS(t, 2, 2, "b");
    TestTermDel(t);

    t = TestTermNew(10, 4);
    TERM_FEED(t, "e\x1b[31m\xcc\x81");
    CELL_IS(t, 0, 0, "e\xcc\x81");
    CHECK(TestTermCursorIs(t, 0, 1, false));
    TERM_FEED(t, "\x1b[D\x1b[C\xcc\x82");
    CELL_IS(t, 0, 0, "e\xcc\x81");
    TERM_FEED(t, "a\r\x1b[2C\xcc\x82");
    CELL_IS(t, 0, 1, "a");
    TERM_FEED(t, "\x1b[H\x1b[?2027hb\x1b[1m\xcc\x81\x1b[?2027l\xcc\x82");
    CELL_IS(t, 0, 0, "b\xcc\x81");
    VtPrintCodepoint(t->vt, 'q');
    VtCup(t->vt, 3, 3);
    VtPrintCodepoint(t->vt, 0x301);
    CELL_IS(t, 0, 1, "q");
    CELL_IS(t, 2, 2, " ");
    TestTermDel(t);

    t = TestTermNew(4, 3);
    TERM_FEED(t, "abcd\xcc\x81");
    CELL_IS(t, 0, 3, "d\xcc\x81");
    CHECK(TestTermCursorIs(t, 0, 3, true));
    TERM_FEED(t, "e");
    CELL_IS(t, 1, 0, "e");
    TERM_FEED(t, "\x1b[?2027h\r\nwxyz\xcc\x81\xcc\x82");
    CELL_IS(t, 2, 3, "z\xcc\x81\xcc\x82");
    CHECK(TestTermCursorIs(t, 2, 3, true));
    TestTermDel(t);

    t = TestTermNew(20, 6);
    TERM_FEED(t, "\x1b[?2027h");
    TERM_FEED(t, "\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7x");
    CELL_IS(t, 0, 0, "\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9\xe2\x80\x8d\xf0\x9f\x91\xa7");
    CELL_IS(t, 0, 1, "");
    CELL_IS(t, 0, 2, "x");
    TERM_FEED(t, "\r\n\xf0\x9f\x87\xba\xf0\x9f\x87\xb8\xf0\x9f\x87\xab\xf0\x9f\x87\xb7\xf0\x9f\x87\xa9");
    CELL_IS(t, 1, 0, "\xf0\x9f\x87\xba\xf0\x9f\x87\xb8");
    CELL_IS(t, 1, 2, "\xf0\x9f\x87\xab\xf0\x9f\x87\xb7");
    CELL_IS(t, 1, 4, "\xf0\x9f\x87\xa9");
    CHECK(TestTermCursorIs(t, 1, 6, false));
    TERM_FEED(t, "\r\n\xe1\x84\x80\xe1\x85\xa1\xe1\x86\xa8\xea\xb0\x80\xe1\x86\xa8\xf0\x9f\x91\x8d\xf0\x9f\x8f\xbd");
    CELL_IS(t, 2, 0, "\xe1\x84\x80\xe1\x85\xa1\xe1\x86\xa8");
    CELL_IS(t, 2, 2, "\xea\xb0\x80\xe1\x86\xa8");
    CELL_IS(t, 2, 4, "\xf0\x9f\x91\x8d\xf0\x9f\x8f\xbd");
    CHECK(TestTermCursorIs(t, 2, 6, false));
    TERM_FEED(t, "\r\n\xe2\x9d\xa4\xef\xb8\x8f|\xe2\x8c\x9a\xef\xb8\x8e|a\xef\xb8\x8f|");
    CELL_IS(t, 3, 0, "\xe2\x9d\xa4\xef\xb8\x8f");
    CELL_IS(t, 3, 1, "");
    CELL_IS(t, 3, 2, "|");
    CELL_IS(t, 3, 3, "\xe2\x8c\x9a\xef\xb8\x8e");
    CELL_IS(t, 3, 4, "|");
    CELL_IS(t, 3, 5, "a");
    CELL_IS(t, 3, 6, "|");
    TERM_FEED(t, "\r\n\xe0\xa4\x95\xe0\xa4\xbf|\xd8\x80" "1|");
    CELL_IS(t, 4, 0, "\xe0\xa4\x95\xe0\xa4\xbf");
    CELL_IS(t, 4, 2, "|");
    CELL_IS(t, 4, 3, "\xd8\x80" "1");
    CELL_IS(t, 4, 5, "|");
    TERM_FEED(t, "\r\n\xe0\xa4\x95\xe0\xa5\x8d\xe0\xa4\xa4x");
    CELL_IS(t, 5, 0, "\xe0\xa4\x95\xe0\xa5\x8d\xe0\xa4\xa4");
    CELL_IS(t, 5, 2, "x");
    TestTermDel(t);

    t = TestTermNew(4, 3);
    TERM_FEED(t, "\x1b[?2027habc\xe2\x9d\xa4\xef\xb8\x8f");
    CELL_IS(t, 0, 3, " ");
    CELL_IS(t, 1, 0, "\xe2\x9d\xa4\xef\xb8\x8f");
    CELL_IS(t, 1, 1, "");
    CHECK(TestTermCursorIs(t, 1, 2, false));
    CHECK(VtGrid(t->vt)->wraps[GridLineIndex(VtGrid(t->vt), 0)] != 0);
    TERM_FEED(t, "\r\x1b[Kab\xe2\x9d\xa4\xef\xb8\x8f");
    CELL_IS(t, 1, 2, "\xe2\x9d\xa4\xef\xb8\x8f");
    CHECK(TestTermCursorIs(t, 1, 3, true));
    TERM_FEED(t, "\x1b[?7l\r\n\x1b[Kabc\xe2\x9d\xa4\xef\xb8\x8f");
    CELL_IS(t, 2, 3, "\xe2\x9d\xa4");
    CHECK(TestTermCursorIs(t, 2, 3, false));
    TestTermDel(t);

    for (int shaping = 0; shaping < 2; shaping++) {
        uint32_t one;
        size_t len;
        const uint32_t *got;

        t = TestTermNew(8, 2);
        if (shaping) {
            TERM_FEED(t, "\x1b[?2027h");
        }
        TERM_FEED(t, "e");
        for (int i = 0; i < 3 * CLUSTERS_MAX_LEN; i++) {
            TERM_FEED(t, "\xcc\x81");
        }
        TERM_FEED(t, "x");
        got = GridStylesText(t->vt->styles, VtCell(t->vt, 0, 0), &one, &len);
        CHECK(len == CLUSTERS_MAX_LEN && got[0] == 'e');
        CELL_IS(t, 0, 1, "x");
        CHECK(TestTermCursorIs(t, 0, 2, false));
        TestTermDel(t);
    }

    t = TestTermNew(8, 2);
    TERM_FEED(t, "e\xcc\x81\x1b[2b");
    CELL_IS(t, 0, 0, "e\xcc\x81");
    CELL_IS(t, 0, 1, "e");
    CELL_IS(t, 0, 2, "e");
    CHECK(TestTermCursorIs(t, 0, 3, false));
    TestTermDel(t);

    t = TestTermNew(6, 4);
    TERM_FEED(t, "ae\xcc\x81" "b\x1b[H\x1b[2@");
    CELL_IS(t, 0, 3, "e\xcc\x81");
    TERM_FEED(t, "\x1b[P");
    CELL_IS(t, 0, 2, "e\xcc\x81");
    TERM_FEED(t, "\x1b[1;2H\x1b[X");
    CELL_IS(t, 0, 2, "e\xcc\x81");
    TERM_FEED(t, "\r\nabcde\xcc\x81" "fgh");
    CELL_IS(t, 1, 4, "e\xcc\x81");
    VtResize(t->vt, 10, 4);
    CELL_IS(t, 1, 4, "e\xcc\x81");
    CELL_IS(t, 1, 7, "h");
    VtResize(t->vt, 3, 6);
    TestDumpText(t->vt, &dump);
    CHECK(strstr(dump.ptr, "abc\nde\xcc\x81" "f\ngh") != NULL);
    TestBufFree(&dump);
    TERM_FEED(t, "\r\n\n\n\n\n\n");
    VtResize(t->vt, 10, 4);
    VtViewScroll(t->vt, 10);
    {
        bool found = false;

        for (uint16_t r = 0; r < 4; r++) {
            char buf[64];
            size_t n = TestTermText(t, r, 4, buf);

            found = found || (n == 3 && !memcmp(buf, "e\xcc\x81", 3));
        }
        CHECK(found);
    }
    TestTermDel(t);
}

static void
TestVtBreakTestCells(void)
{
    size_t n = sizeof unicode_break_tests / sizeof *unicode_break_tests;
    size_t checked = 0, bad = 0;
    size_t i = 0;

    while (i < n) {
        size_t start = i, end = i;
        bool skip = false;

        while (unicode_break_tests[end]) {
            uint32_t v = unicode_break_tests[end];
            grapheme_props p = UnicodeGraphemeProps(v & 0x1FFFFF);

            if (p.klass == GRAPHEME_CONTROL || p.klass == GRAPHEME_CR || p.klass == GRAPHEME_LF) {
                skip = true;
            }
            if ((v & 0x80000000u) && p.width == 0) {
                skip = true;
            }
            end++;
        }
        i = end + 1;
        if (skip) {
            continue;
        }
        {
            vt_state *vt = TestVtNew(200, 1, 1);
            uint16_t col = 0;
            size_t k = start;

            vt->flags.grapheme_shaping = true;
            for (size_t j = start; j < end; j++) {
                VtPrintCodepoint(vt, unicode_break_tests[j] & 0x1FFFFF);
            }
            while (k < end) {
                uint32_t want[64];
                size_t wn = 0;
                grapheme_props prev = { 0 };
                size_t j = k;
                uint32_t one;
                size_t len;
                const uint32_t *got;

                for (; j < end && (j == k || !(unicode_break_tests[j] & 0x80000000u)); j++) {
                    uint32_t cp = unicode_break_tests[j] & 0x1FFFFF;
                    grapheme_props p = UnicodeGraphemeProps(cp);

                    if (j != k && UnicodeGraphemeEffect(prev, cp, p) == GRAPHEME_EFFECT_IGNORE) {
                        continue;
                    }
                    want[wn++] = cp;
                    prev = p;
                }
                got = GridStylesText(vt->styles, VtCell(vt, 0, col), &one, &len);
                if (len != wn || memcmp(got, want, wn * sizeof *want)) {
                    bad++;
                }
                col++;
                if (col < 200 && VtCell(vt, 0, col).codepoint == 0) {
                    col++;
                }
                k = j;
            }
            if (col != VtCursor(vt).col) {
                bad++;
            }
            if (bad == 1) {
                fprintf(stderr, "break test case at %zu\n", start);
                bad++;
            }
            checked++;
            TestVtDel(vt);
        }
    }
    CHECK(bad == 0);
    CHECK(checked > 300);
}

static void
TestVtClusterCompaction(void)
{
    static const char *pieces[] = {
        "e\xcc\x81", "a\xcc\x82\xcc\x83", "\xf0\x9f\x91\xa8\xe2\x80\x8d\xf0\x9f\x91\xa9", "x", " ", "\r\n", "\n",
        "\x1b[2J", "\x1b[H", "\x1b[3@", "\x1b[2P", "\x1b[K", "\x1b[?1049h", "\x1b[?1049l", "\x1b[?2027h", "\x1b[?2027l",
        "\xe2\x9d\xa4\xef\xb8\x8f", "\xf0\x9f\x87\xba\xf0\x9f\x87\xb8", "\x1b[31m", "\x1b[S", "\x1b[T", "\x1b[3b",
        "\x1b[2J\x1b[3J", "\x1b[2J\x1b[3J",
    };
    int bad = 0;

    for (int round = 0; round < 6 && !bad; round++) {
        test_term *a = TestTermNew(13, 6), *b = TestTermNew(13, 6);
        uint32_t gens = 0;

        a->vt->styles->clusters.limit = 4;
        for (int step = 0; step < 1500 && !bad; step++) {
            char buf[16];
            const char *piece;
            size_t n = 0;
            uint32_t gen = a->vt->styles->gen;

            if (TestRandom(2) == 0) {
                uint32_t marks = 1 + TestRandom(3);

                buf[n++] = (char)('a' + TestRandom(26));
                for (uint32_t m = 0; m < marks; m++) {
                    n += TestUtf8Encode(0x300 + TestRandom(0x70), buf + n);
                }
                piece = buf;
            } else {
                piece = pieces[TestRandom(sizeof pieces / sizeof *pieces)];
                n = strlen(piece);
            }
            TestTermFeedN(a, piece, n);
            TestTermFeedN(b, piece, n);
            if (a->vt->styles->gen != gen) {
                gens++;
            }
            if (step % 211 == 210) {
                uint16_t cols = (uint16_t)(8 + TestRandom(10));

                VtResize(a->vt, cols, 6);
                VtResize(b->vt, cols, 6);
            }
            if (!TestSameGrids(b->vt, a->vt) || a->vt->styles->clusters.spans_len > a->vt->styles->clusters.limit) {
                fprintf(stderr, "cluster compaction round %d step %d\n", round, step);
                bad++;
            }
        }
        CHECK(gens > 10);
        TestTermDel(a);
        TestTermDel(b);
    }
    CHECK(bad == 0);
}

static void
TestFontPut16(uint8_t *d, size_t at, uint16_t v)
{
    d[at] = (uint8_t)(v >> 8);
    d[at + 1] = (uint8_t)v;
}

static void
TestFontPut32(uint8_t *d, size_t at, uint32_t v)
{
    TestFontPut16(d, at, (uint16_t)(v >> 16));
    TestFontPut16(d, at + 2, (uint16_t)v);
}

static uint32_t
TestFontGet32(const uint8_t *d, size_t at)
{
    return (uint32_t)d[at] << 24 | (uint32_t)d[at + 1] << 16 | (uint32_t)d[at + 2] << 8 | d[at + 3];
}

static const uint8_t test_sbix_red[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x02,
    0x00, 0x00, 0x00, 0x02, 0x08, 0x06, 0x00, 0x00, 0x00, 0x72, 0xb6, 0x0d, 0x24, 0x00, 0x00, 0x00, 0x11, 0x49, 0x44, 0x41,
    0x54, 0x78, 0x9c, 0x63, 0x38, 0x21, 0xc2, 0xd5, 0x00, 0xc2, 0x0c, 0x30, 0x06, 0x00, 0x34, 0x2e, 0x05, 0x99, 0x8f, 0xc1,
    0x19, 0xf5, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};

static const uint8_t test_sbix_green[] = {
    0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d, 0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x02,
    0x00, 0x00, 0x00, 0x02, 0x08, 0x06, 0x00, 0x00, 0x00, 0x72, 0xb6, 0x0d, 0x24, 0x00, 0x00, 0x00, 0x10, 0x49, 0x44, 0x41,
    0x54, 0x78, 0x9c, 0x63, 0x60, 0x38, 0x61, 0xf3, 0x1f, 0x8c, 0x61, 0x0c, 0x00, 0x43, 0x9c, 0x08, 0x0d, 0x89, 0x31, 0x54,
    0xfd, 0x00, 0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82,
};

#define TEST_SBIX_AT        108
#define TEST_SBIX_SMALL_LEN (24 + 8 + sizeof test_sbix_red + 10)
#define TEST_SBIX_LARGE_LEN (24 + 8 + sizeof test_sbix_green + 10 + 8 + sizeof test_sbix_green)
#define TEST_SBIX_LEN       (16 + TEST_SBIX_SMALL_LEN + TEST_SBIX_LARGE_LEN)
#define TEST_SBIX_CMAP_AT   ((TEST_SBIX_AT + TEST_SBIX_LEN + 3) & ~(size_t)3)
#define TEST_SBIX_HEAD_AT   (TEST_SBIX_CMAP_AT + 40)
#define TEST_SBIX_HHEA_AT   (TEST_SBIX_HEAD_AT + 20)
#define TEST_SBIX_HMTX_AT   (TEST_SBIX_HHEA_AT + 36)
#define TEST_SBIX_MAXP_AT   (TEST_SBIX_HMTX_AT + 16)
#define TEST_SBIX_USED      (TEST_SBIX_MAXP_AT + 6)

static void
TestSbixStrike(uint8_t *dst, size_t len, uint16_t ppem, const uint8_t *png, size_t png_len, bool last_glyph)
{
    size_t duplicate_at = 24 + 8 + png_len, last_at = duplicate_at + 10;
    size_t offsets[5] = { 24, 24, duplicate_at, last_at, len };

    TestFontPut16(dst, 0, ppem);
    TestFontPut16(dst, 2, 72);
    for (int i = 0; i < 5; i++) {
        TestFontPut32(dst, 4 + (size_t)i * 4, (uint32_t)offsets[i]);
    }
    TestFontPut16(dst, 24, (uint16_t)-2);
    TestFontPut16(dst, 26, (uint16_t)-1);
    memcpy(dst + 28, "png ", 4);
    memcpy(dst + 32, png, png_len);
    TestFontPut16(dst, duplicate_at, 3);
    TestFontPut16(dst, duplicate_at + 2, 4);
    memcpy(dst + duplicate_at + 4, "dupe", 4);
    TestFontPut16(dst, duplicate_at + 8, 1);
    if (last_glyph) {
        memcpy(dst + last_at + 4, "png ", 4);
        memcpy(dst + last_at + 8, png, png_len);
    }
}

static void
TestSbixFont(uint8_t data[TEST_SBIX_USED])
{
    static const char *tags[6] = { "sbix", "cmap", "head", "hhea", "hmtx", "maxp" };
    size_t starts[6] = { TEST_SBIX_AT, TEST_SBIX_CMAP_AT, TEST_SBIX_HEAD_AT, TEST_SBIX_HHEA_AT, TEST_SBIX_HMTX_AT, TEST_SBIX_MAXP_AT };
    size_t lengths[6] = { TEST_SBIX_LEN, 40, 20, 36, 16, 6 };
    size_t s = TEST_SBIX_AT, c = TEST_SBIX_CMAP_AT;

    memset(data, 0, TEST_SBIX_USED);
    TestFontPut32(data, 0, 0x00010000);
    TestFontPut16(data, 4, 6);
    for (int i = 0; i < 6; i++) {
        memcpy(data + 12 + i * 16, tags[i], 4);
        TestFontPut32(data, 20 + (size_t)i * 16, (uint32_t)starts[i]);
        TestFontPut32(data, 24 + (size_t)i * 16, (uint32_t)lengths[i]);
    }
    TestFontPut16(data, s, 1);
    TestFontPut16(data, s + 2, 1);
    TestFontPut32(data, s + 4, 2);
    TestFontPut32(data, s + 8, 16);
    TestFontPut32(data, s + 12, (uint32_t)(16 + TEST_SBIX_SMALL_LEN));
    TestSbixStrike(data + s + 16, TEST_SBIX_SMALL_LEN, 16, test_sbix_red, sizeof test_sbix_red, false);
    TestSbixStrike(data + s + 16 + TEST_SBIX_SMALL_LEN, TEST_SBIX_LARGE_LEN, 32, test_sbix_green, sizeof test_sbix_green, true);
    TestFontPut16(data, c + 2, 1);
    TestFontPut16(data, c + 4, 3);
    TestFontPut16(data, c + 6, 10);
    TestFontPut32(data, c + 8, 12);
    TestFontPut16(data, c + 12, 12);
    TestFontPut32(data, c + 16, 28);
    TestFontPut32(data, c + 24, 1);
    TestFontPut32(data, c + 28, 0x1f600);
    TestFontPut32(data, c + 32, 0x1f602);
    TestFontPut32(data, c + 36, 1);
    TestFontPut16(data, TEST_SBIX_HEAD_AT + 18, 1000);
    TestFontPut16(data, TEST_SBIX_HHEA_AT + 4, 800);
    TestFontPut16(data, TEST_SBIX_HHEA_AT + 6, (uint16_t)-200);
    TestFontPut16(data, TEST_SBIX_HHEA_AT + 34, 4);
    for (int gid = 0; gid < 4; gid++) {
        TestFontPut16(data, TEST_SBIX_HMTX_AT + (size_t)gid * 4, (uint16_t)(500 + gid * 100));
    }
    TestFontPut16(data, TEST_SBIX_MAXP_AT + 4, 4);
}

static bool
TestSbixOpen(const uint8_t *bytes, size_t len, sbix_font *out)
{
    hmetrics m;

    return FontHMetricsParse(bytes, len, 0, &m) && FontSbixParse(bytes, len, 0, m, out);
}

static bool
TestPixelIs(const uint8_t *p, uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    return p[0] == r && p[1] == g && p[2] == b && p[3] == a;
}

static void
TestFontCollection(uint8_t data[528])
{
    static const char *tags[7] = { "CBLC", "CBDT", "cmap", "head", "hhea", "hmtx", "maxp" };
    static const size_t lengths[7] = { 56, 4, 4, 20, 36, 4, 6 };
    size_t at = 268;

    memset(data, 0, 528);
    memcpy(data, "ttcf", 4);
    TestFontPut32(data, 4, 0x00010000);
    TestFontPut32(data, 8, 2);
    for (size_t member = 0; member < 2; member++) {
        size_t dir = 20 + member * 124;

        TestFontPut32(data, 12 + member * 4, (uint32_t)dir);
        TestFontPut32(data, dir, 0x00010000);
        TestFontPut16(data, dir + 4, 7);
        for (size_t table = 0; table < 7; table++) {
            size_t entry = dir + 12 + table * 16;

            memcpy(data + entry, tags[table], 4);
            TestFontPut32(data, entry + 8, (uint32_t)at);
            TestFontPut32(data, entry + 12, (uint32_t)lengths[table]);
            if (table == 0) {
                TestFontPut32(data, at + 4, 1);
                TestFontPut32(data, at + 16, 1);
                data[at + 52] = 16;
            } else if (table == 3) {
                TestFontPut16(data, at + 18, (uint16_t)(1000 * (member + 1)));
            } else if (table == 4) {
                TestFontPut16(data, at + 4, (uint16_t)(800 * (member + 1)));
                TestFontPut16(data, at + 6, (uint16_t)-200);
                TestFontPut16(data, at + 34, 1);
            } else if (table == 6) {
                TestFontPut16(data, at + 4, 1);
            }
            at += lengths[table];
        }
    }
}

static void
TestArena(void)
{
    arena a = { 0 }, part;
    uint8_t *p, *q;
    bool zero = true;

    p = ArenaPush(&a, 3);
    q = ArenaPush(&a, 3 * ARENA_COMMIT);
    CHECK(p && q == p + ARENA_ALIGN);
    for (size_t i = 0; i < 3 * ARENA_COMMIT; i++) {
        zero = zero && !q[i];
    }
    CHECK(zero);
    part = ArenaSplit(&a, 2 * ARENA_COMMIT);
    p = ArenaPush(&a, 1);
    CHECK(part.base && !part.used && p == part.base + 2 * ARENA_COMMIT);
    ArenaGrow(&part, 5);
    ArenaGrow(&part, 5);
    CHECK(part.used == ARENA_ALIGN);
    ArenaGrow(&part, 2 * ARENA_COMMIT);
    CHECK(part.used == part.size && !*p);
    memset(part.base, 0xFF, 2 * ARENA_COMMIT);
    CHECK(!*p);
    ArenaRelease(&a);
    CHECK(!a.base && !a.used);
}

static void
TestHashMap(void)
{
    static uint8_t seen[5000];
    arena memory = { 0 };
    hashmap *m = NULL;
    uint32_t probe = 0;
    bool ok = true;

    CHECK(HashMapNext(NULL, 7, &probe) == HASHMAP_NONE);
    for (int round = 0; round < 2; round++) {
        for (uint32_t id = 0; id < sizeof seen; id++) {
            m = HashMapReserve(m, &memory);
            HashMapPut(m, id / 3 * 0x10000001u, id); /* Three to a hash. */
            ok = ok && m->len == id + 1 && m->len <= m->capacity && m->capacity <= m->mask / 2 + 1;
        }
        for (uint32_t h = 0; h <= sizeof seen / 3; h++) {
            uint32_t id;

            probe = 0;
            while ((id = HashMapNext(m, h * 0x10000001u, &probe)) != HASHMAP_NONE) {
                ok = ok && id / 3 == h;
                seen[id]++;
            }
        }
        for (size_t i = 0; i < sizeof seen; i++) {
            ok = ok && seen[i] == round + 1;
        }
        probe = 0;
        ok = ok && HashMapNext(m, 0x12345u, &probe) == HASHMAP_NONE;
        HashMapClear(m);
        probe = 0;
        ok = ok && !m->len && HashMapNext(m, 0, &probe) == HASHMAP_NONE;
    }
    CHECK(ok);
    ArenaRelease(&memory);
}

/* All lines of g, with those that were wrapped joined again. */
static size_t
TestGridText(const grid *g, char *out)
{
    size_t n = 0;

    for (uint32_t k = 0; k < g->used; k++) {
        uint32_t j = (g->head + g->cap - (g->used - g->height) + k) % g->cap;
        uint32_t end = MIN(g->extent[j], g->width);

        for (uint32_t c = 0; c < end; c++) {
            uint32_t cp = g->cells[g->starts[j] + c].codepoint;

            if (cp > ' ') {
                out[n++] = (char)cp;
            }
        }
        if (!g->wraps[j]) {
            out[n++] = '\n';
        }
    }
    while (n && out[n - 1] == '\n') {
        n--;
    }
    return n;
}

/* No size may lose or move any text, while there is scrollback for it. */
/* The text that the next goes after. */
static uint32_t
TestBeforeCursor(grid *g)
{
    cursor c = g->cursor;

    if (!g->wrap_pending && !c.col--) {
        c.col = (uint16_t)(g->width - 1);
        c.row--;
    }
    return GridCellAt(g, c.row, c.col).codepoint;
}

static void
TestGridResizeText(void)
{
    enum { LINES = 120, MAX = 1 << 16 };
    char *want = malloc(MAX), *got = malloc(MAX);
    uint32_t seed = 12345;

    for (int round = 0; round < 8; round++) {
        vt_state *vt = TestVtNew(80, 24, 20000);
        size_t n = 0;

        for (int i = 0; i < LINES; i++) {
            uint32_t len = 1 + (seed = seed * 1103515245 + 12345) / 65536 % 200;
            size_t at = n;

            for (uint32_t c = 0; c < len; c++) {
                want[n++] = (char)('!' + (seed = seed * 1103515245 + 12345) / 65536 % 94);
            }
            VtFeedText(vt, (str){ want + at, len });
            if (i < LINES - 1) {
                want[n++] = '\n';
                VtC0Dispatch(vt, '\r');
                VtC0Dispatch(vt, '\n');
            }
        }
        CHECK(TestGridText(&vt->grids[0], got) == n && !memcmp(got, want, n));
        for (int i = 0; i < 25; i++) {
            uint16_t cols = (uint16_t)(1 + (seed = seed * 1103515245 + 12345) / 65536 % (i % 5 ? 160 : 6));
            uint16_t rows = (uint16_t)(1 + (seed = seed * 1103515245 + 12345) / 65536 % 60);

            VtResize(vt, cols, rows);
            CHECK(vt->grids[0].width == cols && vt->grids[0].height == rows && vt->grids[0].used >= rows);
            CHECK(TestBeforeCursor(&vt->grids[0]) == (uint32_t)want[n - 1]);
            CHECK(TestGridText(&vt->grids[0], got) == n && !memcmp(got, want, n));
        }
        TestVtDel(vt);
    }
    free(want);
    free(got);
}

/* Lines that a narrow window needs are given back when it is wide again. */
static void
TestGridMemory(void)
{
    vt_state *vt = TestVtNew(80, 24, 4000);
    const grid *g = &vt->grids[0];
    size_t open = TestArenasOpen(), used = g->lines[g->lines_now].used;
    char line[80];

    CHECK(g->cap == 4000);
    memset(line, 'x', sizeof line);
    for (int i = 0; i < 4100; i++) {
        VtFeedText(vt, (str){ line, sizeof line });
    }
    CHECK(g->used == 4000 && g->lines[g->lines_now].used == used);
    VtResize(vt, 10, 24);
    CHECK(g->cap >= 30000 && g->used <= g->cap);
    CHECK(!g->lines[!g->lines_now].committed && g->cells == (cell *)g->lines[g->lines_now].base);
    VtResize(vt, 80, 24);
    CHECK(g->cap == 4000 && g->lines[g->lines_now].used == used && !g->lines[!g->lines_now].committed);
    CHECK(TestArenasOpen() == open);
    TestVtDel(vt);
}

/* Titles that a program saves come back in turn, and those too long are cut. */
static void
TestVtTitles(void)
{
    vt_state *vt = TestVtNew(8, 2, 2);
    char osc[VT_TEXT_MAX + 64], want[16];
    host_requests r;
    int n;

    CHECK(!VtTakeHostRequests(vt).title.ptr);
    for (int i = 0; i < VT_TITLE_STACK_MAX + 3; i++) {
        n = sprintf(osc, "\x1b]2;t%d\x07", i);
        VtOscDispatch(vt, (str){ osc, (size_t)n });
        TestCsiOn(vt, "\x1b[22t");
    }
    CHECK(vt->host.titles_top == VT_TITLE_STACK_MAX);
    CHECK(StrEq(VtTakeHostRequests(vt).title, (str){ osc + 4, (size_t)n - 5 }));
    for (int i = VT_TITLE_STACK_MAX - 1; i >= 0; i--) {
        TestCsiOn(vt, "\x1b[23t");
        sprintf(want, "t%d", i);
        CHECK(StrEq(VtTakeHostRequests(vt).title, StrCstr(want)));
    }
    TestCsiOn(vt, "\x1b[23t");
    CHECK(!vt->host.titles_top && !VtTakeHostRequests(vt).title.ptr);

    n = sprintf(osc, "\x1b]2;");
    memset(osc + n, 'x', VT_TEXT_MAX + 9);
    osc[n + VT_TEXT_MAX + 9] = '\x07';
    VtOscDispatch(vt, (str){ osc, (size_t)n + VT_TEXT_MAX + 10 });
    r = VtTakeHostRequests(vt);
    CHECK(r.title.len == VT_TEXT_MAX && r.title.ptr[VT_TEXT_MAX - 1] == 'x');
    memcpy(osc + n + VT_TEXT_MAX - 2, "\xe6\x97\xa6", 3);
    VtOscDispatch(vt, (str){ osc, (size_t)n + VT_TEXT_MAX + 10 });
    CHECK(VtTakeHostRequests(vt).title.len == VT_TEXT_MAX - 2); /* Not half of a character. */
    VtOscDispatch(vt, STR("\x1b]2;\x07"));
    r = VtTakeHostRequests(vt);
    CHECK(r.title.ptr && !r.title.len);
    TestVtDel(vt);
}

/* What is copied stays until it is taken, but for a later copy that is valid. */
static void
TestVtCopies(void)
{
    vt_state *vt = TestVtNew(8, 2, 2);
    host_requests r;

    VtOscDispatch(vt, STR("\x1b]52;c;b25l\x07"));
    VtOscDispatch(vt, STR("\x1b]52;c;!not base64!\x07"));
    r = VtTakeHostRequests(vt);
    CHECK(r.clipboard_set && StrEq(r.clipboard_text, STR("one")) && r.clipboard_into.clipboard && !r.clipboard_into.primary);
    CHECK(!VtTakeHostRequests(vt).clipboard_set);
    VtOscDispatch(vt, STR("\x1b]52;c;!not base64!\x07"));
    CHECK(!VtTakeHostRequests(vt).clipboard_set);
    VtOscDispatch(vt, STR("\x1b]52;c;b25l\x07"));
    VtOscDispatch(vt, STR("\x1b]52;p;dHdvIQ==\x07"));
    r = VtTakeHostRequests(vt);
    CHECK(r.clipboard_set && StrEq(r.clipboard_text, STR("two!")) && r.clipboard_into.primary && !r.clipboard_into.clipboard);
    VtOscDispatch(vt, STR("\x1b]52;c;?\x07"));
    CHECK(!VtTakeHostRequests(vt).clipboard_set);
    VtOscDispatch(vt, STR("\x1b]52;c;\x07")); /* Nothing clears the clipboard. */
    CHECK(!VtTakeHostRequests(vt).clipboard_set);
    TestVtDel(vt);
}

/* A tab takes its memory along, whether its shell ran or not. */
static void
TestTabMemory(void)
{
#if defined(_WIN32)
    static const char *const good[] = { "cmd.exe", "/c", "exit", NULL };
#else
    static const char *const good[] = { "/bin/sh", "-c", "exit", NULL };
#endif
    static const char *const bad[] = { "/no/such/program", NULL };
    static const color_scheme scheme;
    tab_options o = { .title = "test", .dims = { .cols = 20, .rows = 5 }, .scrollback = 50, .scheme = &scheme, .cell_w = 8, .cell_h = 16 };
    size_t open;

    TestArenaReserve(test_default_reserve); /* It is enough for what is not in the tab's own. */
    open = TestArenasOpen();
#if defined(_WIN32)
    /* The lib folder is in the working directory, not beside the tests. */
    CHECK(GetFullPathNameW(WIN32_LIB L"conpty.dll", MAX_PATH, win32_conpty, NULL) && GetFileAttributesW(win32_conpty) != INVALID_FILE_ATTRIBUTES);
#endif
    for (int i = 0; i < 4; i++) {
        tabs all = { .scale = 1 };
        window w = { .tabs = &all };
        tab *t;

        o.cmd = i % 2 ? bad : good;
        t = TabStart(&o);
        CHECK((uint8_t *)t == t->memory.base && !t->vt);
        if (i < 2) {
            CHECK(!TabOpened(t) == !(i % 2));
            CHECK(!t->failed || (TabRetry(t, bad) == -1 && TabRetry(t, good) == 0));
            TabClose(t);
        } else {
            CHECK(!TabsAdd(&w, t, &o) && all.count == 1 && t->vt->cols == 20 && t->vt->rows == 5);
            CHECK(!TabOpened(t) == !(i % 2));
            CHECK((uint8_t *)t->vt > t->memory.base && (uint8_t *)t->vt < t->memory.base + t->memory.committed);
            CHECK(TestArenasOpen() > open);
            TabsClose(&all);
        }
        CHECK(TestArenasOpen() == open);
    }
    TestArenaReserve((size_t)64 << 30);
}

#if !defined(_WIN32)
/* Without memory the program ends, in a child here. */
static void
TestFatal(void)
{
    pid_t pid = fork();
    int status = 0;

    if (!pid) {
        arena a = { 0 };

        close(2);
        TestArenaReserve(ARENA_COMMIT);
        ArenaPush(&a, 1);
        ArenaPush(&a, ARENA_COMMIT);
        _exit(0);
    }
    CHECK(pid > 0 && waitpid(pid, &status, 0) == pid && WIFEXITED(status) && WEXITSTATUS(status) == 1);
}

/* A second paste must not change the text of one that is still to come. */
static void
TestLinuxPaste(void)
{
    static linux_queue q;
    window w = { 0 };
    event ev;

    LinuxQueuePush(&q, (event){ .kind = EVENT_PASTE_REQUEST });
    LinuxQueuePush(&q, (event){ .kind = EVENT_KEY_PRESS });
    for (int i = 0; i < 2; i++) {
        CHECK(LinuxQueuePop(&q, &ev) && ev.kind == (i ? EVENT_KEY_PRESS : EVENT_PASTE_REQUEST));
        CHECK(StrBufSet(&w.paste, i ? STR("two") : STR("one")));
        LinuxPushPaste(&w, &q);
        CHECK(LinuxQueuePop(&q, &ev) && ev.kind == EVENT_PASTE && StrEq(ev.paste, i ? STR("two") : STR("one")));
    }
    CHECK(!q.len);
    ArenaRelease(&w.paste.memory);
}
#endif

/* What does not fit is refused without a trace, and cleared memory is zeroed. */
static void
TestArenaLimits(void)
{
    arena a = { 0 }, part;
    uint8_t *p;
    size_t open = TestArenasOpen(), used, bad = 0;

    TestArenaReserve(2 * ARENA_COMMIT);
    CHECK(!ArenaTryPush(&a, 2 * ARENA_COMMIT + 1) && !a.used && !a.committed);
    p = ArenaTryPush(&a, ARENA_COMMIT + 1);
    CHECK(p == a.base && a.used == ARENA_COMMIT + ARENA_ALIGN && a.committed == 2 * ARENA_COMMIT);
    used = a.used;
    CHECK(!ArenaTryPush(&a, ARENA_COMMIT) && a.used == used);
    CHECK(!ArenaTryGrow(&a, 2 * ARENA_COMMIT + 1) && a.used == used);
    CHECK(ArenaTryGrow(&a, used) && ArenaTryGrow(&a, 1) && a.used == used);
    CHECK(ArenaTryGrow(&a, 2 * ARENA_COMMIT) && a.used == a.size);
    CHECK(ArenaTryPush(&a, 0) && !ArenaTryPush(&a, 1));
    memset(a.base, 0xFF, a.used);
    ArenaRewind(&a, 64);
    CHECK(a.used == 64 && a.base[63] == 0xFF && a.committed == 2 * ARENA_COMMIT);
    p = ArenaPush(&a, ARENA_COMMIT);
    for (size_t i = 0; i < ARENA_COMMIT; i++) {
        bad += p[i];
    }
    CHECK(p == a.base + 64 && !bad);
    ArenaRewind(&a, 0);
    CHECK(a.base && !a.used && !a.base[0]);
    ArenaRelease(&a);
    ArenaRelease(&a);
    CHECK(!a.base);
    TestArenaReserve((size_t)64 << 30);

    /* A tab full of images, with some to spare, has room where there are 39 bits of addresses. */
    CHECK(TAB_RESERVE + TYPE_RESERVE + WINDOW_RESERVE + 2 * GRID_LINES_RESERVE + (2 * KITTY_MAX_IMAGES + 16) * test_default_reserve < (size_t)1 << 39);
    a.size = 3 * ARENA_COMMIT;
    CHECK(ArenaTryPush(&a, 3 * ARENA_COMMIT) && a.size == 3 * ARENA_COMMIT && !ArenaTryPush(&a, 1));
    ArenaRelease(&a);
    CHECK(!a.size);

    /* Released arenas are used again, zeroed, unless they are large or were split. */
    p = ArenaPush(&a, 100);
    memset(p, 0xFF, 100);
    ArenaRelease(&a);
    part = (arena){ 0 };
    CHECK(ArenaPush(&part, 200) == (void *)p && part.used == 208 && !part.split);
    for (size_t i = 0; i < 200; i++) {
        bad += p[i];
    }
    CHECK(!bad);
    ArenaSplit(&part, 1);
    ArenaRelease(&part);
    CHECK(!arena_spares[0]);
    ArenaPush(&a, ARENA_KEEP + 1);
    ArenaRelease(&a);
    CHECK(!arena_spares[0]);
    {
        arena many[ARENA_SPARES + 2] = { 0 };

        for (int i = 0; i < ARENA_SPARES + 2; i++) {
            ArenaPush(&many[i], 1);
        }
        for (int i = 0; i < ARENA_SPARES + 2; i++) {
            ArenaRelease(&many[i]);
        }
        for (int i = 0; i < ARENA_SPARES; i++) {
            bad += !arena_spares[i];
        }
        CHECK(!bad && TestArenasOpen() == open);
    }

    /* What was dropped is only zeroed for those that count on it, also in a new arena. */
    p = ArenaPushRaw(&a, 1000);
    memset(p, 0xFF, 1000);
    ArenaDrop(&a, 16);
    CHECK(a.used == 16 && ArenaPushRaw(&a, 16) == (void *)(p + 16) && p[16] == 0xFF);
    CHECK(ArenaPush(&a, 100) == (void *)(p + 32) && p[31] == 0xFF && p[144] == 0xFF);
    for (size_t i = 32; i < 132; i++) {
        bad += p[i];
    }
    ArenaRewind(&a, 0);
    CHECK(ArenaPush(&a, 2000) == (void *)p);
    for (size_t i = 0; i < 2000; i++) {
        bad += p[i];
    }
    memset(p, 0xFF, 2000);
    ArenaDrop(&a, 0);
    ArenaRelease(&a);
    p = ArenaPush(&a, 2000);
    for (size_t i = 0; i < 2000; i++) {
        bad += p[i];
    }
    CHECK(!bad);
    ArenaPushRaw(&a, ARENA_KEEP);
    ArenaDrop(&a, 0);
    CHECK(!a.used && !a.committed && !a.dirty); /* That much goes back. */
    ArenaRelease(&a);

    /* Rewinding gives much memory back, and little is only zeroed. */
    ArenaRewind(&a, 0);
    CHECK(!a.base);
    p = ArenaPush(&a, 2 * ARENA_KEEP);
    memset(p, 0xFF, 2 * ARENA_KEEP);
    CHECK(TestArenasOpen() > open);
    ArenaRewind(&a, 112);
    CHECK(a.base == p && a.used == 112 && p[111] == 0xFF && a.committed == ARENA_COMMIT && TestArenasOpen() > open);
    CHECK(ArenaPush(&a, ARENA_KEEP) == (void *)(p + 112));
    for (size_t i = 112; i < 112 + ARENA_KEEP; i++) {
        bad += p[i];
    }
    CHECK(!bad);
    ArenaRewind(&a, 0);
    CHECK(a.base == p && !a.used && !a.committed);
    ArenaPush(&a, 1);
    part = ArenaSplit(&a, ARENA_COMMIT);
    CHECK(ArenaTryGrow(&part, ARENA_COMMIT) && !ArenaTryGrow(&part, ARENA_COMMIT + 1) && !ArenaTryPush(&part, 1));
    memset(part.base, 0xFF, ARENA_COMMIT);

    /* Not all below a split is memory: rewinding starts over. */
    ArenaRewind(&a, 0);
    CHECK(!a.used && !a.committed && !a.split);
    p = ArenaPush(&a, 3 * ARENA_COMMIT);
    for (size_t i = 0; i < 3 * ARENA_COMMIT; i++) {
        bad += p[i];
    }
    CHECK(p == a.base && !bad);
    ArenaRelease(&a);
}

static void
TestNum(void)
{
    uint64_t words[3] = { 0 };
    uint8_t b[4];

    CHECK(NumSat16(UINT64_MAX) == UINT16_MAX && NumSat16(65535) == 65535 && NumSat16(7) == 7);
    CHECK(NumSatI16(40000) == INT16_MAX && NumSatI16(-40000) == INT16_MIN && NumSatI16(-5) == -5);
    CHECK(NumSatAdd16(UINT32_MAX, 2) == UINT16_MAX && NumSatAdd16(3, 4) == 7);
    CHECK(NumSatSub16(3, 4) == 0 && NumSatSub16(4, 3) == 1);
    CHECK(NumBitWords(0) == 0 && NumBitWords(64) == 1 && NumBitWords(65) == 2);
    NumBitSet(words, 64);
    NumBitSet(words, 127);
    CHECK(NumBitGet(words, 64) && NumBitGet(words, 127) && !NumBitGet(words, 63) && !NumBitGet(words, 128));
    NumBitClear(words, 127);
    CHECK(!words[0] && words[1] == 1 && !words[2]);
    NumPutBe32(b, 0x81020304u);
    CHECK(b[0] == 0x81 && NumBe32(b) == 0x81020304u && NumBe16(b + 2) == 0x0304);
    CHECK(CLAMP(5, 1, 3) == 3 && CLAMP(0, 1, 3) == 1 && MIN(2, 1) == 1 && MAX(2, 1) == 2);
}

static void
TestColorMix(void)
{
    const uint8_t rgba[4] = { 1, 2, 3, 4 };
    bool ok = true;

    CHECK(ColorPack((color){ 1, 2, 3, 4 }) == 0x04010203u && ColorPackBytes(rgba) == 0x04010203u);
    for (uint32_t u = 0; u < 256; u++) {
        for (uint32_t o = 0; o < 256; o++) {
            for (uint32_t a = 0; a < 256; a += 8) {
                uint32_t under = 0x7F000000u | u << 16 | o << 8 | (255 - u), over = 0x12000000u | o << 16 | u << 8 | o;
                simd_u32x8 alpha = { a, a + 1, a + 2, a + 3, a + 4, a + 5, a + 6, a + 7 };
                simd_u32x8 v = ColorMixVec((simd_u32x8){ 0 } + under, (simd_u32x8){ 0 } + over, alpha);

                for (uint32_t k = 0; k < 8; k++) {
                    uint32_t t = a + k, want = 0x7Fu;

                    for (int shift = 16; shift >= 0; shift -= 8) {
                        want = want << 8 | (2 * ((under >> shift & 0xFF) * (255 - t) + (over >> shift & 0xFF) * t) + 255) / 510;
                    }
                    ok = ok && v[k] == want && ColorMix(under, over, t) == want;
                }
            }
        }
    }
    CHECK(ok);
}

static glyph_cache *
TestGlyphCacheNew(arena *a, uint32_t capacity)
{
    glyph_cache_params params = { .capacity = capacity };

    return GlyphCachePlaceInMemory(params, ArenaPush(a, GlyphCacheMemory(params)));
}

static void
TestGlyphCache(void)
{
    arena memory = { 0 };
    glyph_cache *c;
    uint32_t a, b, d;

    c = TestGlyphCacheNew(&memory, 2);
    CHECK(!GlyphCacheLookup(c, 10));
    a = GlyphCacheInsert(c, 10);
    b = GlyphCacheInsert(c, 20);
    CHECK(a && b && a != b);
    CHECK(GlyphCacheInsert(c, 10) == a);
    d = GlyphCacheInsert(c, 30);
    CHECK(d == b);
    CHECK(!GlyphCacheLookup(c, 20));
    CHECK(GlyphCacheLookup(c, 10) == a && GlyphCacheLookup(c, 30) == d);
    CHECK(GlyphCacheLookup(c, 10) == a);
    CHECK(GlyphCacheInsert(c, 40) == d);
    CHECK(!GlyphCacheLookup(c, 30) && GlyphCacheLookup(c, 10) == a);
    c = TestGlyphCacheNew(&memory, 3);
    CHECK(c->capacity == 3 && !GlyphCacheLookup(c, 10));
    for (uint64_t k = 0; k < 1000; k++) {
        uint32_t slot = GlyphCacheInsert(c, k * 0x100000001ull);

        CHECK(slot >= 1 && slot <= 3 && GlyphCacheLookup(c, k * 0x100000001ull) == slot);
        if (k >= 3) {
            CHECK(!GlyphCacheLookup(c, (k - 3) * 0x100000001ull));
        }
    }
    for (int round = 0; round < 50; round++) {
        struct { uint64_t key; uint32_t slot; } want[64], now; /* The least recently used first. */
        uint32_t cap = 1 + TestRandom(64), used = 0;

        c = TestGlyphCacheNew(&memory, cap);
        for (int step = 0; step < 4000; step++) {
            uint32_t at = 0;
            bool insert = !TestRandom(2);

            now.key = TestRandom(96);
            while (at < used && want[at].key != now.key) {
                at++;
            }
            now.slot = insert ? GlyphCacheInsert(c, now.key) : GlyphCacheLookup(c, now.key);
            if (at < used) {
                CHECK(now.slot == want[at].slot);
            } else if (!insert) {
                CHECK(!now.slot);
                continue;
            } else if (used == cap) {
                at = 0;
                CHECK(now.slot == want[0].slot);
            } else {
                CHECK(now.slot == ++used);
            }
            memmove(want + at, want + at + 1, (used - at - 1) * sizeof *want);
            want[used - 1] = now;
        }
    }
    ArenaRelease(&memory);
    CHECK(!memory.base && !memory.used);
}

static void
TestGlyphAtlas(void)
{
    glyph_atlas_params params = { .pixel_size = 1, .tile_w = 3, .tile_h = 2, .tiles = 5 };
    arena memory = { 0 };
    glyph_atlas *a;
    uint8_t mono[6] = { 1, 2, 3, 4, 5, 6 }, rgba[8] = { 200, 20, 10, 128, 1, 2, 3, 4 };
    uint32_t x, y, px;

    a = GlyphAtlasPlaceInMemory(params, ArenaPush(&memory, GlyphAtlasMemory(params)));
    CHECK(a->columns == 3 && a->width == 9 && a->height == 4);
    GlyphAtlasTile(a, 4, &x, &y);
    CHECK(x == 3 && y == 2);
    GlyphAtlasStore(a, 4, mono, 3, 3, 2);
    CHECK(a->pixels[2 * 9 + 3] == 1 && a->pixels[2 * 9 + 5] == 3 && a->pixels[3 * 9 + 4] == 5);
    CHECK(GlyphAtlasTilePixels(a, 4) == a->pixels + 2 * 9 + 3);
    params.tile_w = 70000;
    CHECK(GlyphAtlasMemory(params) == SIZE_MAX);
    params = (glyph_atlas_params){ .pixel_size = 4, .tile_w = 2, .tile_h = 1, .tiles = 1 };
    a = GlyphAtlasPlaceInMemory(params, ArenaPush(&memory, GlyphAtlasMemory(params)));
    GlyphAtlasStore(a, 0, rgba, 2, 2, 1);
    memcpy(&px, a->pixels, 4);
    CHECK(px == 0x80c8140a);
    memcpy(&px, a->pixels + 4, 4);
    CHECK(px == 0x04010203);
    ArenaRelease(&memory);
}

static void
TestFontJunk(void)
{
    uint8_t ff[12], dir[12] = { 0 };
    font f;

    memset(ff, 0xff, sizeof ff);
    CHECK(FontOpen(&f, NULL, 0, 0) == FONT_INVALID);
    CHECK(FontOpen(&f, (const uint8_t *)"not a font", 10, 0) == FONT_INVALID);
    CHECK(FontOpen(&f, (const uint8_t *)"this is not an sfnt font header", 31, 0) == FONT_INVALID);
    CHECK(FontOpen(&f, ff, sizeof ff, 0) == FONT_INVALID);
    TestFontPut32(dir, 0, 0x00010000);
    CHECK(FontOpen(&f, dir, sizeof dir, 0) == FONT_INVALID);
    TestFontPut16(dir, 4, 1);
    CHECK(FontOpen(&f, dir, sizeof dir, 0) == FONT_INVALID);
}

static arena test_glyphs;

static void
TestFontSbix(void)
{
    static uint8_t valid[TEST_SBIX_USED], bytes[TEST_SBIX_USED], collection[16 + TEST_SBIX_USED];
    static const float sizes[3] = { 20, 32, 40 };
    sbix_font sf;
    glyph_bitmap b, d;

    TestSbixFont(valid);
    CHECK(TestSbixOpen(valid, sizeof valid, &sf));
    CHECK(FontSbixGlyphIndex(&sf, 0x1f600) == 1 && FontSbixGlyphIndex(&sf, 0x1f601) == 2);
    CHECK(!FontSbixGlyphIndex(&sf, 'A'));
    CHECK(FontSbixHasBitmap(&sf, 1) && FontSbixHasBitmap(&sf, 2) && FontSbixHasBitmap(&sf, 3));
    CHECK(!FontSbixHasBitmap(&sf, 0) && !FontSbixHasBitmap(&sf, 4));
    CHECK(!FontSbixRasterize(&sf, 1, 16, &test_glyphs, &b));
    CHECK(b.color && b.width == 2 && b.height == 2 && b.bearing_x == -2 && b.bearing_y == 1 && b.advance == 10);
    for (int i = 0; i < 4; i++) {
        CHECK(TestPixelIs(b.pixels + i * 4, 200, 20, 10, 128));
    }
    CHECK(!FontSbixRasterize(&sf, 2, 16, &test_glyphs, &d));
    CHECK(!memcmp(b.pixels, d.pixels, 16) && d.bearing_x == 3 && d.bearing_y == 6 && d.advance == 11);

    memcpy(bytes, valid, sizeof bytes);
    for (int reorder = 0; reorder < 2; reorder++) {
        if (reorder) {
            TestFontPut32(bytes, TEST_SBIX_AT + 8, (uint32_t)(16 + TEST_SBIX_SMALL_LEN));
            TestFontPut32(bytes, TEST_SBIX_AT + 12, 16);
        }
        CHECK(TestSbixOpen(bytes, sizeof bytes, &sf));
        for (int i = 0; i < 3; i++) {
            CHECK(!FontSbixRasterize(&sf, 1, sizes[i], &test_glyphs, &b));
            CHECK(TestPixelIs(b.pixels, 0, 200, 60, 255));
        }
        CHECK(!FontSbixRasterize(&sf, 1, 8, &test_glyphs, &b));
        CHECK(b.width == 1 && TestPixelIs(b.pixels, 200, 20, 10, 128));
        CHECK(!FontSbixRasterize(&sf, 3, 8, &test_glyphs, &b));
        CHECK(TestPixelIs(b.pixels, 0, 200, 60, 255));
    }

    for (size_t len = 0; len < sizeof valid; len++) {
        CHECK(!TestSbixOpen(valid, len, &sf));
    }
    memcpy(bytes, valid, sizeof bytes);
    TestFontPut32(bytes, TEST_SBIX_AT + 4, 0xffffffff);
    CHECK(!TestSbixOpen(bytes, sizeof bytes, &sf));
    memcpy(bytes, valid, sizeof bytes);
    TestFontPut32(bytes, TEST_SBIX_AT + 8, 0xffffffff);
    CHECK(!TestSbixOpen(bytes, sizeof bytes, &sf));
    memcpy(bytes, valid, sizeof bytes);
    for (int k = 0; k < 2; k++) {
        size_t strike_at = TEST_SBIX_AT + 16 + (k ? TEST_SBIX_SMALL_LEN : 0);

        TestFontPut16(bytes, strike_at + TestFontGet32(bytes, strike_at + 12) + 8, 2);
    }
    CHECK(TestSbixOpen(bytes, sizeof bytes, &sf));
    CHECK(!FontSbixHasBitmap(&sf, 2) && FontSbixRasterize(&sf, 2, 16, &test_glyphs, &b) == FONT_GLYPH_NOT_FOUND);
    memcpy(bytes, valid, sizeof bytes);
    for (int k = 0; k < 2; k++) {
        TestFontPut32(bytes, TEST_SBIX_AT + 16 + (k ? TEST_SBIX_SMALL_LEN : 0) + 24 + 8 + 16, 0xffffffff);
    }
    CHECK(TestSbixOpen(bytes, sizeof bytes, &sf));
    CHECK(!FontSbixHasBitmap(&sf, 1) && FontSbixRasterize(&sf, 1, 16, &test_glyphs, &b) == FONT_GLYPH_NOT_FOUND);
    memcpy(bytes, valid, sizeof bytes);
    TestFontPut32(bytes, TEST_SBIX_CMAP_AT + 24, 0xffffffff);
    CHECK(TestSbixOpen(bytes, sizeof bytes, &sf) && !FontSbixGlyphIndex(&sf, 0x1f600));

    CHECK(TestSbixOpen(valid, sizeof valid, &sf));
    ArenaRelease(&test_glyphs);
    for (size_t reserve = 0;; reserve += ARENA_COMMIT) {
        size_t open = TestArenasOpen();
        arena small = { 0 };
        int rc;

        TestArenaReserve(reserve);
        rc = FontSbixRasterize(&sf, 1, 16, &small, &b);
        ArenaRelease(&small);
        TestArenaReserve((size_t)64 << 30);
        CHECK(TestArenasOpen() == open);
        if (!rc) {
            break;
        }
        CHECK(rc == FONT_GLYPH_NOT_FOUND);
        if (reserve > 64 * ARENA_COMMIT) {
            CHECK(!"sbix rasterize never succeeded");
            break;
        }
    }

    memset(collection, 0, sizeof collection);
    memcpy(collection, "ttcf", 4);
    TestFontPut32(collection, 4, 0x00010000);
    TestFontPut32(collection, 8, 1);
    TestFontPut32(collection, 12, 16);
    memcpy(collection + 16, valid, sizeof valid);
    for (size_t i = 0; i < 6; i++) {
        size_t at = 16 + 20 + i * 16;

        TestFontPut32(collection, at, TestFontGet32(collection, at) + 16);
    }
    for (int k = 0; k < 2; k++) {
        const uint8_t *src = k ? collection : valid;
        size_t len = k ? sizeof collection : sizeof valid;
        font_metrics m;
        uint16_t gid, adv;
        font f;

        CHECK(!FontOpen(&f, src, len, 0));
        CHECK(!f.outline && f.has_sbix);
        gid = FontGlyphIndex(&f, 0x1f600);
        CHECK(gid && FontHasDrawable(&f, gid) && !FontHasDrawable(&f, 0));
        CHECK(!FontAdvanceWidth(&f, gid, &adv) && adv == 600);
        m = FontMetrics(&f, 16);
        CHECK(m.units_per_em == 1000 && m.ascender > 12.799f && m.ascender < 12.801f);
        CHECK(!FontRasterize(&f, gid, 16, &test_glyphs, &b));
        CHECK(b.color && b.width == 2 && TestPixelIs(b.pixels, 200, 20, 10, 128));
    }
}

static void
TestFontSbixContours(void)
{
    static const char *tags[8] = { "sbix", "cmap", "head", "hhea", "hmtx", "maxp", "glyf", "loca" };
    static const int16_t coords[6] = { 100, 200, -200, 200, 0, 200 };
    static uint8_t fixture[TEST_SBIX_USED];
    uint8_t data[1024] = { 0 };
    size_t at = 12 + 8 * 16, glyf_at = 0;

    TestSbixFont(fixture);
    TestFontPut32(data, 0, 0x00010000);
    TestFontPut16(data, 4, 8);
    for (size_t i = 0; i < 8; i++) {
        sfnt_table src;
        bool have = FontSfntFindTable(fixture, sizeof fixture, 0, tags[i], &src);
        size_t len = !strcmp(tags[i], "head") ? 54 : have ? src.len : !strcmp(tags[i], "glyf") ? 30 : 10;

        memcpy(data + 12 + i * 16, tags[i], 4);
        TestFontPut32(data, 20 + i * 16, (uint32_t)at);
        TestFontPut32(data, 24 + i * 16, (uint32_t)len);
        if (have) {
            memcpy(data + at, src.ptr, src.len);
        }
        if (!strcmp(tags[i], "glyf")) {
            glyf_at = at;
            TestFontPut16(data, at, 1);
            TestFontPut16(data, at + 2, 100);
            TestFontPut16(data, at + 4, 200);
            TestFontPut16(data, at + 6, 300);
            TestFontPut16(data, at + 8, 400);
            TestFontPut16(data, at + 10, 2);
            memset(data + at + 14, 1, 3);
            for (size_t j = 0; j < 6; j++) {
                TestFontPut16(data, at + 17 + j * 2, (uint16_t)coords[j]);
            }
        }
        if (!strcmp(tags[i], "loca")) {
            for (size_t j = 2; j < 5; j++) {
                TestFontPut16(data, at + j * 2, 15);
            }
        }
        at = (at + len + 3) & ~(size_t)3;
    }
    for (int contours = 1; contours >= 0; contours--) {
        glyph_bitmap b;
        font f;

        TestFontPut16(data, glyf_at, (uint16_t)contours);
        CHECK(!FontOpen(&f, data, at, 0));
        CHECK(f.outline && f.has_sbix);
        CHECK(!FontRasterize(&f, 1, 16, &test_glyphs, &b));
        CHECK(b.color);
        CHECK(b.bearing_x == (contours ? 0 : -2));
        CHECK(b.bearing_y == (contours ? 4 : 1));
    }
}

static void
TestFontCollections(void)
{
    uint8_t base[528], bytes[528];
    font a, b;

    TestFontCollection(base);
    CHECK(!FontOpen(&a, base, sizeof base, 0) && !FontOpen(&b, base, sizeof base, 1));
    CHECK(a.index == 0 && b.index == 1);
    CHECK(FontMetrics(&a, 16).units_per_em == 1000 && FontMetrics(&b, 16).units_per_em == 2000);
    CHECK(FontOpen(&a, base, sizeof base, 2) == FONT_INVALID);
    memcpy(bytes, base, sizeof bytes);
    TestFontPut32(bytes, 8, 200);
    CHECK(FontOpen(&a, bytes, sizeof bytes, 1) == FONT_INVALID);
    memcpy(bytes, base, sizeof bytes);
    TestFontPut32(bytes, 16, sizeof bytes);
    CHECK(FontOpen(&a, bytes, sizeof bytes, 1) == FONT_INVALID);
    memcpy(bytes, base, sizeof bytes);
    TestFontPut32(bytes, 4, 0x00030000);
    CHECK(FontOpen(&a, bytes, sizeof bytes, 1) == FONT_INVALID);
    memcpy(bytes, base, sizeof bytes);
    memcpy(bytes + 144, "junk", 4);
    CHECK(FontOpen(&a, bytes, sizeof bytes, 1) == FONT_INVALID);
    memcpy(bytes, base, sizeof bytes);
    TestFontPut16(bytes, 148, 65535);
    CHECK(FontOpen(&a, bytes, sizeof bytes, 1) == FONT_INVALID);
    memcpy(bytes, base, sizeof bytes);
    TestFontPut32(bytes, 164, sizeof bytes);
    CHECK(FontOpen(&a, bytes, sizeof bytes, 1) == FONT_INVALID);
}

static void
TestFontColr(void)
{
    static const uint8_t neutral[4] = { 0, 0, 0, 255 }, fg[4] = { 1, 2, 3, 255 }, red[4] = { 255, 0, 0, 255 };
    static const uint8_t colors[8] = { 0, 0, 255, 255, 30, 20, 10, 128 }, half_cover[1] = { 128 };
    uint8_t colr[28] = { 0 }, cpal[22] = { 0 }, sfnt[12 + 32 + 28 + 22] = { 0 }, rgba[4];
    uint8_t dst[8] = { 0, 0, 255, 255, 0, 0, 0, 0 }, half[4] = { 0, 0, 255, 255 }, cover[2] = { 255, 255 };
    colr_layers ls;
    colr_font cf;
    uint16_t g, pal;

    TestFontPut16(colr, 2, 1);
    TestFontPut32(colr, 4, 14);
    TestFontPut32(colr, 8, 20);
    TestFontPut16(colr, 12, 2);
    TestFontPut16(colr, 14, 7);
    TestFontPut16(colr, 18, 2);
    TestFontPut16(colr, 20, 3);
    TestFontPut16(colr, 22, 1);
    TestFontPut16(colr, 24, 4);
    TestFontPut16(colr, 26, FONT_COLR_FOREGROUND);
    TestFontPut16(cpal, 2, 2);
    TestFontPut16(cpal, 4, 1);
    TestFontPut16(cpal, 6, 2);
    TestFontPut32(cpal, 8, 14);
    memcpy(cpal + 14, colors, 8);
    TestFontPut32(sfnt, 0, 0x00010000);
    TestFontPut16(sfnt, 4, 2);
    memcpy(sfnt + 12, "COLR", 4);
    TestFontPut32(sfnt, 20, 44);
    TestFontPut32(sfnt, 24, sizeof colr);
    memcpy(sfnt + 28, "CPAL", 4);
    TestFontPut32(sfnt, 36, 44 + sizeof colr);
    TestFontPut32(sfnt, 40, sizeof cpal);
    memcpy(sfnt + 44, colr, sizeof colr);
    memcpy(sfnt + 44 + sizeof colr, cpal, sizeof cpal);

    CHECK(FontColrParse(sfnt, sizeof sfnt, 0, &cf));
    CHECK(!FontColrLayers(&cf, 6, &ls));
    CHECK(FontColrLayers(&cf, 7, &ls) && FontColrLayerCount(&ls) == 2);
    FontColrLayer(&ls, 0, &g, &pal);
    CHECK(g == 3 && pal == 1);
    FontColrColor(&ls, pal, neutral, rgba);
    CHECK(TestPixelIs(rgba, 10, 20, 30, 128));
    FontColrColor(&ls, 0, neutral, rgba);
    CHECK(TestPixelIs(rgba, 255, 0, 0, 255));
    FontColrLayer(&ls, 1, &g, &pal);
    FontColrColor(&ls, pal, fg, rgba);
    CHECK(g == 4 && TestPixelIs(rgba, 1, 2, 3, 255));
    FontColrColor(&ls, 9, fg, rgba);
    CHECK(TestPixelIs(rgba, 0, 0, 0, 0));

    FontColrComposite(dst, 2, cover, 2, 1, 0, 0, red);
    CHECK(TestPixelIs(dst, 255, 0, 0, 255) && TestPixelIs(dst + 4, 255, 0, 0, 255));
    FontColrComposite(half, 1, half_cover, 1, 1, 0, 0, red);
    CHECK(half[0] > 120 && half[0] < 136 && half[2] > 120 && half[2] < 136 && half[3] == 255);
}

static arena test_files, test_fonts;

static bool
TestFontsNew(type_context **t, type_options options)
{
    bool ok = !test_fonts.base;

    *t = FontTypePlaceInMemory(options, &test_fonts);
    return ok && !(*t)->faces_len && !(*t)->lazy_len;
}

static void
TestFontsDel(type_context *t)
{
    CHECK((uint8_t *)t == test_fonts.base);
    ArenaRelease(&test_fonts);
}

/* Whether it is there now, once. */
static bool
TestFontAddLazy(type_context *t, str name, face_options options, bool exact, font_loader loader)
{
    int found = 0;

    FontTypeAddLazyFont(t, name, options, exact, loader);
    for (size_t i = 0; i < t->lazy_len; i++) {
        found += StrEq(StrCstr(t->lazy_fonts[i].name), name) && t->lazy_fonts[i].options.style == options.style;
    }
    return found == 1;
}

static bool
TestFontSystem(const char *family, font_style style, loaded_font *out)
{
    str name = StrCstr(family);

    return !FontFileNative(&name, style, true, &test_files, out);
}

static const uint8_t *test_loader_bytes;
static size_t test_loader_len;
static uint32_t test_loader_index;
static int test_loader_calls[2];

static int
TestFontLoader(str name, font_style style, bool exact, arena *files, loaded_font *out)
{
    (void)style;
    (void)exact;
    if (StrEq(name, STR("missing"))) {
        test_loader_calls[0]++;
        return FONT_NOT_FOUND;
    }
    test_loader_calls[1]++;
    out->bytes = memcpy(ArenaPush(files, test_loader_len), test_loader_bytes, test_loader_len);
    out->len = test_loader_len;
    out->index = test_loader_index;
    return FONT_OK;
}

static bool
TestSameBitmap(const type_context *t, const glyph *a, const glyph *b)
{
    if (a->width != b->width || a->height != b->height) {
        return false;
    }
    for (uint32_t y = 0; y < a->height; y++) {
        if (memcmp(t->atlas->pixels + (size_t)(a->atlas_y + y) * t->atlas->width + a->atlas_x,
                   t->atlas->pixels + (size_t)(b->atlas_y + y) * t->atlas->width + b->atlas_x, a->width)) {
            return false;
        }
    }
    return true;
}

static void
TestFontType(void)
{
    static uint8_t sbix[TEST_SBIX_USED];
    uint8_t dir[12] = { 0 }, collection[528];
    type_context *t;
    cell_metrics cm;
    font_metrics m;
    font_id primary, second, again;
    glyph g;
    uint32_t at, px;

    CHECK(TestFontsNew(&t, (type_options){ 64, 64, 8 }));
    TestFontPut32(dir, 0, 0x00010000);
    CHECK(FontTypeAddFont(t, dir, sizeof dir, (face_options){ 0 }, NULL) == FONT_INVALID);
    CHECK(!FontTypeCellMetrics(t, 16, &cm));
    TestFontsDel(t);

    TestFontCollection(collection);
    CHECK(TestFontsNew(&t, FontTypeDefaultOptions()));
    CHECK(!FontTypeAddFont(t, collection, sizeof collection, (face_options){ .index = 1 }, NULL));
    CHECK(!FontTypeMetrics(t, 16, &m) && m.units_per_em == 2000);
    TestFontsDel(t);

    /* A glyph that fails takes the place of another in the cache, but not its looks. */
    TestFontPut16(collection, 388, 600); /* The advance of glyph 0. */
    CHECK(TestFontsNew(&t, (type_options){ 16, 16, 1 }));
    CHECK(!FontTypeAddFont(t, collection, sizeof collection, (face_options){ 0 }, &primary));
    CHECK(!FontTypeLayout(t, 16) && !FontTypeRasterizeAt(t, primary, 0, 16, 0, -1, &g) && g.advance > 0);
    CHECK(FontTypeRasterizeAt(t, primary, UINT16_MAX, 16, 0, -1, &g));
    CHECK(FontTypeCached(t, FontTypeCacheKey(primary, UINT16_MAX, 16, 0), &g) && g.glyph_id == UINT16_MAX && !g.advance);
    TestFontsDel(t);
    TestFontPut16(collection, 388, 0);

    test_loader_bytes = collection;
    test_loader_len = sizeof collection;
    test_loader_index = 1;
    CHECK(TestFontsNew(&t, (type_options){ 16, 16, 4 }));
    CHECK(!FontTypeAddFont(t, collection, sizeof collection, (face_options){ 0 }, &primary));
    CHECK(TestFontAddLazy(t, STR("second member"), (face_options){ 0 }, true, TestFontLoader));
    CHECK(TestFontAddLazy(t, STR("same second member"), (face_options){ 0 }, true, TestFontLoader));
    CHECK(FontTypeLoadLazy(t, 0, &second) && second != primary);
    CHECK(t->faces_len == 2);
    CHECK(FontMetrics(&t->faces[primary].font, 16).units_per_em == 1000);
    CHECK(FontMetrics(&t->faces[second].font, 16).units_per_em == 2000);
    CHECK(FontTypeLoadLazy(t, 1, &again) && again == second);
    CHECK(t->faces_len == 2 && t->files.used == sizeof collection);
    TestFontsDel(t);

    TestSbixFont(sbix);
    CHECK(TestFontsNew(&t, FontTypeDefaultOptions()));
    CHECK(!FontTypeAddFont(t, sbix, sizeof sbix, (face_options){ 0 }, &primary));
    CHECK(!FontTypeGlyph(t, 0x1f600, 16, 0, &g));
    CHECK(g.font_id == primary && g.color && g.width == 2);
    at = (uint32_t)g.atlas_y * t->color_atlas->width + g.atlas_x;
    memcpy(&px, t->color_atlas->pixels + (size_t)at * 4, 4);
    CHECK(px == 0x80c8140a);
    CHECK(FontTypePeekGlyph(t, 0x1f600, 16, 0, &g) && g.color);
    TestFontsDel(t);
}

static void
TestFontTypeSystem(void)
{
    static const font_style styles[2] = { FONT_STYLE_BOLD, FONT_STYLE_ITALIC };
    loaded_font regular, styled[2], emoji;
    uint32_t top = 0, bot = 0, cover;
    uint64_t hits;
    type_context *t;
    glyph g, again, a, b;
    bool checked = false;
    font f;
    glyph_bitmap bmp;
    size_t filled = 0;

    if (!TestFontSystem("Consolas", 0, &regular)) {
        printf("skip: Consolas is not installed\n");
        ArenaRelease(&test_files);
        ArenaRelease(&test_glyphs);
        return;
    }
    CHECK(!FontOpen(&f, regular.bytes, regular.len, regular.index));
    CHECK(FontGlyphIndex(&f, 'A') && FontMetrics(&f, 16).ascender > 0);
    CHECK(!FontRasterize(&f, FontGlyphIndex(&f, 'A'), 16, &test_glyphs, &bmp) && bmp.width && bmp.height);
    for (size_t i = 0; i < (size_t)bmp.width * bmp.height; i++) {
        filled += bmp.pixels[i] != 0;
    }
    CHECK(filled > 10);

    CHECK(TestFontsNew(&t, (type_options){ 256, 256, 32 }));
    CHECK(!FontTypeAddFont(t, regular.bytes, regular.len, (face_options){ .index = regular.index }, NULL));
    CHECK(!FontTypeGlyph(t, 'A', 16, 0, &g));
    CHECK(g.advance > 0 && g.width > 0 && g.height > 0);
    for (uint32_t row = 0; row < g.height; row++) {
        for (uint32_t col = 0; col < g.width; col++) {
            cover = t->atlas->pixels[(size_t)(g.atlas_y + row) * t->atlas->width + g.atlas_x + col];
            if (cover >= 80) {
                *(row < g.height / 2u ? &top : &bot) += 1;
            }
        }
    }
    CHECK(bot > top);
    CHECK(!FontTypeGlyph(t, 'A', 16, 0, &again) && again.atlas_x == g.atlas_x && again.atlas_y == g.atlas_y);
    FontTypeClearAtlas(t);
    hits = t->stats.hits;
    CHECK(!FontTypeGlyph(t, 'A', 16, 0, &g) && t->stats.hits == hits + 1 && g.width > 0);
    CHECK(!FontTypeGlyph(t, 0x2500, 16, 0, &g));
    CHECK(FontTypePeekGlyph(t, 0x2500, 16, 0, &again) && again.atlas_x == g.atlas_x && again.atlas_y == g.atlas_y);

    CHECK(!FontTypeGlyph(t, 'A', 16, 0, &a));
    for (int i = 0; i < 2; i++) {
        if (!TestFontSystem("Consolas", styles[i], &styled[i])) {
            continue;
        }
        if (styled[i].len == regular.len && !memcmp(styled[i].bytes, regular.bytes, regular.len)) {
            continue;
        }
        CHECK(!FontTypeAddFont(t, styled[i].bytes, styled[i].len, (face_options){ .style = styles[i], .index = styled[i].index }, NULL));
        CHECK(!FontTypeGlyph(t, 'A', 16, styles[i], &b));
        CHECK(b.width > 0 && !TestSameBitmap(t, &a, &b));
        checked = true;
    }
    if (!checked) {
        printf("skip: Consolas has no bold or italic face\n");
    }
    TestFontsDel(t);

    test_loader_bytes = regular.bytes;
    test_loader_len = regular.len;
    test_loader_index = regular.index;
    memset(test_loader_calls, 0, sizeof test_loader_calls);
    CHECK(TestFontsNew(&t, (type_options){ 256, 256, 16 }));
    CHECK(!FontTypeAddFont(t, regular.bytes, regular.len, (face_options){ .index = regular.index }, NULL));
    CHECK(TestFontAddLazy(t, STR("missing"), (face_options){ 0 }, true, TestFontLoader));
    CHECK(TestFontAddLazy(t, STR("missing"), (face_options){ 0 }, true, TestFontLoader));
    CHECK(TestFontAddLazy(t, STR("style"), (face_options){ .style = FONT_STYLE_BOLD }, false, TestFontLoader));
    CHECK(t->lazy_len == 2);
    CHECK(!FontTypeGlyph(t, 'A', 16, 0, &g));
    CHECK(test_loader_calls[0] == 0 && test_loader_calls[1] == 0);
    CHECK(!FontTypeGlyph(t, 0x10FFFF, 16, 0, &g));
    CHECK(!FontTypeGlyph(t, 0x10FFFE, 16, 0, &g));
    CHECK(test_loader_calls[0] == 1 && test_loader_calls[1] == 0);
    CHECK(!FontTypeGlyph(t, 'A', 16, FONT_STYLE_BOLD, &g));
    CHECK(!FontTypeGlyph(t, 'B', 16, FONT_STYLE_BOLD, &g));
    CHECK(test_loader_calls[0] == 1 && test_loader_calls[1] == 1);
    CHECK(t->faces_len == 1);
    FontTypeClearFonts(t);
    CHECK(t->lazy_len == 0);
    CHECK(!FontTypeAddFont(t, regular.bytes, regular.len, (face_options){ .index = regular.index }, NULL));
    CHECK(TestFontAddLazy(t, STR("missing"), (face_options){ 0 }, true, TestFontLoader));
    CHECK(!FontTypeGlyph(t, 0x10FFFF, 16, 0, &g));
    CHECK(test_loader_calls[0] == 2);
    TestFontsDel(t);

    if (TestFontSystem("Segoe UI Emoji", 0, &emoji)) {
        uint32_t colored = 0;

        CHECK(TestFontsNew(&t, (type_options){ 256, 256, 8 }));
        CHECK(!FontTypeAddFont(t, emoji.bytes, emoji.len, (face_options){ .index = emoji.index }, NULL));
        CHECK(!FontTypeGlyph(t, 0x1F600, 16, 0, &g));
        CHECK(g.color && g.width > 4 && g.height > 4);
        for (uint32_t row = 0; row < g.height; row++) {
            for (uint32_t col = 0; col < g.width; col++) {
                uint8_t *p = t->color_atlas->pixels + ((size_t)(g.atlas_y + row) * t->color_atlas->width + g.atlas_x + col) * 4;

                colored += p[3] >= 32 && (p[0] != p[1] || p[1] != p[2]);
            }
        }
        CHECK(colored > 8);
        TestFontsDel(t);
    } else {
        printf("skip: Segoe UI Emoji is not installed\n");
    }
    ArenaRelease(&test_files);
    ArenaRelease(&test_glyphs);
}

#if defined(_WIN32)
static void
TestFontCollectionMember(void)
{
    static const uint8_t dir[12] = { 0, 1, 0, 0, 0, 3, 0, 0, 0, 0, 0, 0 };
    uint8_t ttc[64] = { 0 };
    uint32_t index = 9;

    memcpy(ttc, "ttcf", 4);
    TestFontPut32(ttc, 8, 2);
    TestFontPut32(ttc, 12, 20);
    TestFontPut32(ttc, 16, 40);
    memcpy(ttc + 40, dir, sizeof dir);
    CHECK(Win32FontCollectionMember(ttc, sizeof ttc, dir, sizeof dir, &index) && index == 1);
    memcpy(ttc + 20, dir, sizeof dir);
    CHECK(Win32FontCollectionMember(ttc, sizeof ttc, dir, sizeof dir, &index) && index == 0);
    TestFontPut32(ttc, 8, 200);
    CHECK(!Win32FontCollectionMember(ttc, sizeof ttc, dir, sizeof dir, &index));
}
#endif

static void
TestFontSource(void)
{
    str fallback = STR("Cascadia Mono"), fake = STR("Velocitty No Such Font");
    font_request req = { .fallbacks = &fallback, .fallbacks_len = 1 };
    size_t builtin;
    type_context *t;
    loaded_font f;
    glyph g;

    FontSourceFallbacks(&builtin);
    CHECK(FontFileNative(&fake, 0, true, &test_files, &f) == FONT_NOT_FOUND && !test_files.used);
    CHECK(TestFontsNew(&t, FontTypeDefaultOptions()));
    if (!FontSourceBind(t, req)) {
        CHECK(t->faces_len == 1 && t->lazy_len == 3 + 1 + builtin);
        CHECK(!FontTypeGlyph(t, 'A', 16, 0, &g) && g.width);
        CHECK(t->faces_len == 1);
    } else {
        printf("skip: no default monospace font\n");
    }
    TestFontsDel(t);
    ArenaRelease(&test_files);
}

static void
TestDiagnostics(void)
{
    static const char filler[] = "filler filler filler filler filler filler";
    str got;

    platform_diag_visible = 0;
    PlatformDiagnosticsTake();
    PlatformDiagnosticsReport("invalid config %s line %d", "x.toml", 3);
    got = PlatformDiagnosticsTake();
    CHECK(StrFindStr(got, STR("x.toml line 3")) != STR_NPOS);
    CHECK(PlatformDiagnosticsTake().len == 0);
    for (int i = 0; i < 100; i++) {
        PlatformDiagnosticsReport("%s", filler);
    }
    got = PlatformDiagnosticsTake();
    CHECK(got.len > sizeof platform_diag_store / 2);
    CHECK(StrEndsWith(got, STR("filler filler filler filler filler filler\r\n")));
    platform_diag_visible = -1;
}

static bool
TestConfigParse(const char *src, config *out)
{
    return !ConfigParse(StrCstr(src), NULL, out, NULL);
}

static bool
TestConfigOver(const char *src, const config *base, config *out)
{
    return !ConfigParse(StrCstr(src), base, out, NULL);
}

static bool
TestConfigFamilyIs(const config *c, const char *want)
{
    str f;

    return ConfigFamily(c, &f) && StrEq(f, StrCstr(want));
}

static const char *test_config_present[4];

static bool
TestConfigPresent(const char *path)
{
    for (size_t i = 0; i < 4; i++) {
        if (test_config_present[i] && !strcmp(test_config_present[i], path)) {
            return true;
        }
    }
    return false;
}

static void
TestConfig(void)
{
    static const char *bad_ints[] = { "4294967296", "4294967295.0", "9999999999999999999999999999999999999999999999999",
                                      "-1", "1.5", "1__0", "_10", "10_" };
    static const char *bad_escapes[] = { "\\uD800", "\\U00110000", "\\u123", "\\q", "\\u0000" };
    static const char *bad_fallbacks[] = { "'not an array'", "[1]", "['']", "['   ']",
                                           "[['Nested']]", "['First' 'Second']", "['First',,]", "[, 'First']", "['First'" };
    char src[4096];
    config c, base, kept, replaced, cleared, unrelated;
    color_scheme def;
    config_error err;
    config_paths paths;
    str family;
    size_t n;

    GridColorSchemeDefault(&def);
    CHECK(TestConfigParse("", &c));
    CHECK(!memcmp(&c.scheme, &def, sizeof def) && c.scheme.palette[1].r == vga_palette[1].r);
    CHECK(!ConfigFamily(&c, &family) && c.pad_px == 14 && c.font_size == 0);

    CHECK(TestConfigParse("[general]\npad = 16_777_217\n", &c) && c.pad_px == 16777217);
    CHECK(TestConfigParse("[general]\npad = +4_294_967_295\n", &c) && c.pad_px == UINT32_MAX);
    for (size_t i = 0; i < sizeof bad_ints / sizeof bad_ints[0]; i++) {
        stbsp_snprintf(src, sizeof src, "[general]\npad = %s\n", bad_ints[i]);
        CHECK(!TestConfigParse(src, &c));
    }
    CHECK(!TestConfigParse("[font]\nsize = 1e1000\n", &c));

    CHECK(TestConfigParse("foreground = \"#123456\"\n"
                          "scientific = 1e2\n"
                          "negative = -1.5\n"
                          "separated = 1_000\n"
                          "timestamp = 1979-05-27 07:32:00Z\n"
                          "escaped = \"a \\\"quote\\\" and \\u0041\"\n"
                          "multiline = \"\"\"\n"
                          "not a [table] # still a string\n"
                          "\"\"\"\n"
                          "items = [\n"
                          "  # ] } are inside a comment\n"
                          "  { nested = [1e2, ']', { literal = '''multi\n"
                          "line ] }''' }] },\n"
                          "]\n"
                          "[font]\n"
                          "unknown = { family = \"Wrong Family\" }\n"
                          "size = 1_0.5e0\n"
                          "[[keyboard.bindings]]\n"
                          "key = \"Return\"\n"
                          "chars = \"\\u001B[13;2u\"\n"
                          "[\"unrelated\".settings]\n"
                          "\"quoted.key\" = \"\\u0041\"\n"
                          "[general]\n"
                          "pad = 3\n",
                          &c));
    CHECK(c.scheme.fg.r == 0x12 && c.font_size == 10.5f && c.pad_px == 3 && !ConfigFamily(&c, &family));
    CHECK(TestConfigParse("[[font]]\nsize = 99\nfamily = 'Wrong Family'\n", &c) && c.font_size == 0 && !ConfigFamily(&c, &family));
    CHECK(!TestConfigParse("[font]\nsize = 12\nunknown = [1, {a = 2]\n", &c));
    CHECK(!TestConfigParse("unknown = \"unterminated\n", &c));

    CHECK(TestConfigParse("[font]\n"
                          "family = \"Example \\\"Mono\\\"\"\n"
                          "fallbacks = [\"Noto Sans Symbols \\u0032\", \"\\U0001f600\", 'literal\\t']\n",
                          &c));
    CHECK(TestConfigFamilyIs(&c, "Example \"Mono\"") && c.font_fallbacks_len == 3);
    CHECK(StrEq(ConfigFontFamilyName(&c.font_fallbacks[0]), STR("Noto Sans Symbols 2")));
    CHECK(StrEq(ConfigFontFamilyName(&c.font_fallbacks[1]), STR("\xF0\x9F\x98\x80")));
    CHECK(StrEq(ConfigFontFamilyName(&c.font_fallbacks[2]), STR("literal\\t")));
    for (size_t i = 0; i < sizeof bad_escapes / sizeof bad_escapes[0]; i++) {
        stbsp_snprintf(src, sizeof src, "[font]\nfamily = \"%s\"\n", bad_escapes[i]);
        CHECK(!TestConfigParse(src, &c));
    }

    CHECK(TestConfigParse("# comment\n[colors]\nforeground = \"#fefefe\"\nbackground = \"#010203\"\ncursor = \"#aabbcc\"\n\n"
                          "[colors.normal]\nred = \"#ff0000\"\nblack = \"#111111\"\n\n[colors.bright]\nwhite = \"#f0f0f0\"\n",
                          &c));
    CHECK(c.scheme.fg.r == 0xfe && TestColorIs(c.scheme.bg, 1, 2, 3) && c.scheme.cursor.r == 0xaa);
    CHECK(c.scheme.palette[1].r == 0xff && c.scheme.palette[0].r == 0x11 && c.scheme.palette[15].r == 0xf0);

    CHECK(TestConfigParse("[colors.primary]\nbackground = \"#010203\"\nforeground = \"#fefefe\"\n\n[colors.cursor]\n"
                          "text = \"#010203\"\ncursor = \"#aabbcc\"\n\n[colors.normal]\nblack = \"#111111\"\nwhite = \"#eeeeee\"\n",
                          &c));
    CHECK(c.scheme.fg.r == 0xfe && c.scheme.bg.r == 0x01 && c.scheme.cursor.r == 0xaa);
    CHECK(c.scheme.palette[0].r == 0x11 && c.scheme.palette[7].r == 0xee);

    CHECK(TestConfigParse("mode = \"dark\"\naccent = \"#89b4fa\"\nmuted = \"#585b70\"\nbackground = \"#1e1e2e\"\n"
                          "foreground = \"#cdd6f4\"\nbright_foreground = \"#ffffff\"\nred = \"#f38ba8\"\nbright_red = \"#f38ba8\"\n",
                          &c));
    CHECK(c.scheme.bg.r == 0x1e && c.scheme.fg.r == 0xcd && c.scheme.cursor.r == 0xff);
    CHECK(c.scheme.palette[0].r == 0x1e && c.scheme.palette[7].r == 0xcd && c.scheme.palette[8].r == 0x58);
    CHECK(c.scheme.palette[15].r == 0xff && c.scheme.palette[1].r == 0xf3 && c.scheme.palette[9].r == 0xf3);

    CHECK(TestConfigParse("[font]\nfamily = \"Terminess Nerd Font Mono\"\nsize = 8.5\n", &c));
    CHECK(TestConfigFamilyIs(&c, "Terminess Nerd Font Mono") && c.font_size == 8.5f);

    strcpy(src, "[font]\nfamily = 'Primary'\nfallbacks = [\n  'Symbols', # first choice\n  \"Emoji\",\n]\n");
    CHECK(TestConfigParse(src, &c));
    memset(src, 0, sizeof src);
    CHECK(TestConfigFamilyIs(&c, "Primary") && c.font_fallbacks_len == 2);
    CHECK(StrEq(ConfigFontFamilyName(&c.font_fallbacks[0]), STR("Symbols")));
    CHECK(StrEq(ConfigFontFamilyName(&c.font_fallbacks[1]), STR("Emoji")));

    CHECK(TestConfigParse("[font]\nfallbacks = ['First', 'Second']\n", &base));
    CHECK(TestConfigOver("[font]\nsize = 12\n", &base, &kept));
    CHECK(StrEq(ConfigFontFamilyName(&kept.font_fallbacks[1]), STR("Second")));
    CHECK(TestConfigOver("[fonts]\nfallbacks = ['Other']\n", &kept, &replaced));
    CHECK(replaced.font_fallbacks_len == 1 && StrEq(ConfigFontFamilyName(&replaced.font_fallbacks[0]), STR("Other")));
    CHECK(TestConfigOver("[font]\nfallbacks = []\n", &replaced, &cleared) && cleared.font_fallbacks_len == 0);
    CHECK(TestConfigOver("[other]\nfallbacks = ['Ignored']\n", &base, &unrelated) && unrelated.font_fallbacks_len == 2);

    for (size_t i = 0; i < sizeof bad_fallbacks / sizeof bad_fallbacks[0]; i++) {
        stbsp_snprintf(src, sizeof src, "[font]\nfallbacks = %s\n", bad_fallbacks[i]);
        CHECK(!TestConfigParse(src, &c));
    }
    CHECK(ConfigParse((str){ "[font]\nfallbacks = ['nul\0name']\n", 31 }, NULL, &c, NULL) != 0);

    n = (size_t)stbsp_snprintf(src, sizeof src, "[font]\nfallbacks = [");
    for (size_t i = 0; i < CONFIG_MAX_FONT_FALLBACKS; i++) {
        src[n++] = '\'';
        memset(src + n, 'a', CONFIG_MAX_FONT_FAMILY);
        n += CONFIG_MAX_FONT_FAMILY;
        src[n++] = '\'';
        src[n++] = ',';
    }
    src[n++] = ']';
    CHECK(!ConfigParse((str){ src, n }, NULL, &c, NULL));
    CHECK(c.font_fallbacks_len == CONFIG_MAX_FONT_FALLBACKS && c.font_fallbacks[0].len == CONFIG_MAX_FONT_FAMILY);
    n--;
    memcpy(src + n, "'Extra']", 8);
    CHECK(ConfigParse((str){ src, n + 8 }, NULL, &c, NULL) != 0);
    n = (size_t)stbsp_snprintf(src, sizeof src, "[font]\nfallbacks = ['");
    memset(src + n, 'a', CONFIG_MAX_FONT_FAMILY + 1);
    n += CONFIG_MAX_FONT_FAMILY + 1;
    memcpy(src + n, "']", 2);
    CHECK(ConfigParse((str){ src, n + 2 }, NULL, &c, NULL) != 0);

    CHECK(TestConfigParse("general.import = [ \"~/.local/state/omarchy/current/theme/alacritty.toml\" ]\n\n[font]\n"
                          "normal = { family = \"Terminess Nerd Font Mono\", style = \"Regular\" }\n"
                          "bold = { family = \"Other\", style = \"Bold\" }\nsize = 8\n\n[window]\npadding.x = 14\n"
                          "decorations = \"None\"\n\n[keyboard]\nbindings = [\n{ key = \"Return\", chars = \"\\u001B[13;2u\" }\n]\n",
                          &c));
    CHECK(TestConfigFamilyIs(&c, "Terminess Nerd Font Mono") && c.font_size == 8);

    CHECK(TestConfigParse("fg = '#abc'\nbg = \"#123\"\nbright_red = \"#f00\"\n\n[normal]\ngreen = \"#0f0\"\n", &c));
    CHECK(TestColorIs(c.scheme.fg, 0xaa, 0xbb, 0xcc) && c.scheme.bg.r == 0x11 && c.scheme.palette[9].r == 0xff);
    CHECK(c.scheme.palette[2].r == 0 && c.scheme.palette[2].g == 0xff);
    CHECK(TestConfigParse("fg = '#11223380'\n", &c) && c.scheme.fg.a == 0x80);

    CHECK(TestConfigParse("[general]\nrefreshrate = 144\nforeground = \"#ffffff\"\n", &c) && c.scheme.fg.r == 0xff);
    CHECK(TestConfigParse("[general]\npad = 8\n", &c) && c.pad_px == 8);
    CHECK(TestConfigParse("[general]\npadding = 0\n", &c) && c.pad_px == 0);

    CHECK(TestConfigParse("[font]\nfamily = \"Iosevka\"\nsize = 14\n", &base));
    CHECK(TestConfigOver("foreground = \"#ffffff\"\n", &base, &c));
    CHECK(TestConfigFamilyIs(&c, "Iosevka") && c.font_size == 14 && c.scheme.fg.r == 0xff);

    CHECK(!TestConfigParse("[]\n", &c));
    CHECK(TestConfigParse("foreground = \"#gg0000\"\nmode = \"dark\"\nforeground = 1\n", &c));
    CHECK(!memcmp(&c.scheme.fg, &def.fg, sizeof def.fg));
    CHECK(TestConfigParse("\xef\xbb\xbf[general]\npad = 5\n", &c) && c.pad_px == 5);
    CHECK(TestConfigParse("[general]\r\npad = 6\r\n", &c) && c.pad_px == 6);

    CHECK(ConfigParse(STR("[font]\nsize = 12\n\nbad line here\n"), NULL, &c, &err) != 0);
    CHECK(err.line == 4 && err.col >= 1 && err.pos >= 16);
    CHECK(!ConfigParse(STR("[font]\nsize = 12\n"), NULL, &c, &err));
    err = ConfigErrorAt(STR("ab\ncd"), 4);
    CHECK(err.line == 2 && err.col == 2);
    CHECK(ConfigErrorAt(STR("x"), 99).line == 1);

    CHECK(ConfigFontSizeFallback(NULL) == CONFIG_DEFAULT_FONT_SIZE);

    memset(&paths, 0, sizeof paths);
    strcpy(paths.path[0], "xdg");
    strcpy(paths.path[2], "native");
    strcpy(paths.path[3], "home");
    paths.set[0] = paths.set[2] = paths.set[3] = true;
    test_config_present[0] = "xdg";
    test_config_present[1] = "native";
    test_config_present[2] = "home";
    CHECK(!strcmp(ConfigPick(&paths, TestConfigPresent), "xdg"));
    test_config_present[0] = NULL;
    CHECK(!strcmp(ConfigPick(&paths, TestConfigPresent), "native"));
    test_config_present[1] = NULL;
    CHECK(!strcmp(ConfigPick(&paths, TestConfigPresent), "home"));
    test_config_present[2] = NULL;
    CHECK(!strcmp(ConfigPick(&paths, TestConfigPresent), "xdg"));
    memset(paths.set, 0, sizeof paths.set);
    CHECK(!ConfigPick(&paths, TestConfigPresent));

    {
        str names[CONFIG_MAX_FONT_FALLBACKS + 1];
        font_request r;

        CHECK(TestConfigParse("[font]\nfamily = 'Main'\nfallbacks = ['A', 'B']\n", &c));
        r = ConfigFonts(&c, names);
        CHECK(r.family && StrEq(*r.family, STR("Main")) && r.fallbacks_len == 2 && StrEq(r.fallbacks[1], STR("B")));
        CHECK(TestConfigParse("", &c));
        r = ConfigFonts(&c, names);
        CHECK(!r.family && !r.fallbacks_len);
    }
}

/* Whether src, changed to say what over does on top of it, turns into want. */
static bool
TestConfigEditIs(const char *src, const char *over, const char *want)
{
    str_buf text = { 0 };
    config c, now;
    bool ok = StrBufAppend(&text, StrCstr(src)) && TestConfigParse(src, &c) && TestConfigOver(over, &c, &c) && ConfigEdit(&text, &c) &&
              !ConfigParse(StrBufView(&text), NULL, &now, NULL);

    for (int i = 0; i < CONFIG_SLOTS; i++) {
        ok = ok && ConfigSlotSame(ConfigSlotNth(i), &c, &now);
    }
    if (!ok || !StrEq(StrBufView(&text), StrCstr(want))) {
        fprintf(stderr, "edited to:\n%.*s\n", (int)text.len, StrBufView(&text).ptr);
        ok = false;
    }
    ArenaRelease(&text.memory);
    return ok;
}

static void
TestConfigEdit(void)
{
    static const char *files[] = {
        "",
        "# only a comment",
        "[general]\npad = 3",
        "fg = '#abc'\r\n[normal]\r\nwhite = '#111111'\r\n",
        "white = '#010101'\nforeground = '#020202'\nbright_foreground = '#030303'\n",
        "[normal]\nwhite = '#111111'\n[colors.primary]\nforeground = '#222222'\nbackground = '#33333380'\n",
        "[font]\nnormal = { family = 'A', size = 3 }\n[[font]]\nsize = 4\n",
        "\xef\xbb\xbf[fonts]\nfallbacks = [ 'A', # one\n 'B' ]\nfamily = \"C\\\"D\"\n",
    };
    static const char *all = "foreground = '#a1a2a3'\nbackground = '#b1b2b3c0'\ncursor = '#c1c2c3'\n[normal]\nblack = '#d00000'\n"
                             "red = '#d10000'\nwhite = '#d70000'\n[bright]\nblack = '#e00000'\nwhite = '#e70000'\n[general]\npad = 77\n"
                             "scrollback = 5000\nshell = 'x -y'\n[font]\nfamily = 'Q\"\\'\nsize = 8.1\nfallbacks = ['X', 'Y Z']\n";
    config base, want, now;

    CHECK(TestConfigEditIs("[general]\nshell = 'cmd' # here\n", "[general]\nscrollback = 5\nshell = '\"C:\\a b\\x.exe\" -i'\n",
                           "[general]\nshell = \"\\\"C:\\\\a b\\\\x.exe\\\" -i\" # here\nscrollback = 5\n"));
    CHECK(TestConfigEditIs("a = 1\n", "", "a = 1\n"));
    CHECK(TestConfigEditIs("", "[general]\npad = 3\n", "[general]\npad = 3\n"));
    CHECK(TestConfigEditIs("", "[font]\nsize = 8.1\n", "[font]\nsize = 8.1\n"));
    /* What a key brings along keeps what it had. */
    CHECK(TestConfigEditIs("", "cursor = '#010203'\n", "cursor = \"#010203\"\n"));
    CHECK(TestConfigEditIs("", "background = '#010203'\n[normal]\nblack = '#000000'\n",
                           "background = \"#010203\"\nblack = \"#000000\"\n"));
    /* In place, with the comments and the rest of the line. */
    CHECK(TestConfigEditIs("# top\n[general]\n  pad = 14   # px\nother = [1,\n2]\n", "[general]\npad = 9\n",
                           "# top\n[general]\n  pad = 9   # px\nother = [1,\n2]\n"));
    CHECK(TestConfigEditIs("[font]\r\nfamily = 'A'\r\n\r\n[other]\r\nx = 1\r\n", "[font]\nsize = 9\n",
                           "[font]\r\nfamily = 'A'\r\nsize = 9\r\n\r\n[other]\r\nx = 1\r\n"));
    CHECK(TestConfigEditIs("[colors.bright]\n# none yet", "[bright]\nred = '#010203'\n",
                           "[colors.bright]\nred = \"#010203\"\n# none yet"));
    CHECK(TestConfigEditIs("[x]\ny = 1", "[general]\npad = 9\n", "[x]\ny = 1\n\n[general]\npad = 9\n"));
    CHECK(TestConfigEditIs("[x]\ny = 1\n", "cursor = '#010203'\n", "cursor = \"#010203\"\n\n[x]\ny = 1\n"));
    /* The last one counts, and one that is brought along has to come after. */
    CHECK(TestConfigEditIs("[general]\npad = 1\npadding = 2\n", "[general]\npad = 9\n", "[general]\npad = 1\npadding = 9\n"));
    CHECK(TestConfigEditIs("bright_foreground = '#aaaaaa'\n", "[bright]\nwhite = '#010203'\n",
                           "bright_foreground = '#aaaaaa'\nbright_white = \"#010203\"\n"));
    CHECK(TestConfigEditIs("[font]\nnormal = { family = 'A' }\n", "[font]\nfamily = 'B'\n",
                           "[font]\nnormal = { family = 'A' }\nfamily = \"B\"\n"));
    CHECK(TestConfigEditIs("[font]\nfallbacks = ['A']\n", "[font]\nfallbacks = []\n", "[font]\nfallbacks = []\n"));

    for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
        str_buf text = { 0 };
        size_t once;

        CHECK(StrBufAppend(&text, StrCstr(files[i])) && TestConfigParse(files[i], &want) && TestConfigOver(all, &want, &want));
        CHECK(ConfigEdit(&text, &want) && !ConfigParse(StrBufView(&text), NULL, &now, NULL));
        for (int k = 0; k < CONFIG_SLOTS; k++) {
            CHECK(ConfigSlotSame(ConfigSlotNth(k), &want, &now));
        }
        once = text.len;
        CHECK(ConfigEdit(&text, &want) && text.len == once);
        ArenaRelease(&text.memory);
    }
    {
        str_buf text = { 0 };

        CHECK(StrBufAppend(&text, STR("[general]\npad = 1\n")) && TestConfigParse(all, &want));
        TestArenaReserve(0);
        CHECK(!ConfigEdit(&text, &want));
        TestArenaReserve((size_t)64 << 30);
        CHECK(StrEq(StrBufView(&text), STR("[general]\npad = 1\n")));
        CHECK(StrBufAppend(&text, STR("bad line\n")) && !ConfigEdit(&text, &want));
        ArenaRelease(&text.memory);
    }

    {
        settings *s = malloc(sizeof *s);

        CHECK(TestConfigParse(all, &base));
        ConfigToSettings(&base, s);
        CHECK(s->len == CONFIG_SETTINGS && s->len <= SETTINGS_MAX && !strcmp(s->list[CONFIG_SETTING_FALLBACKS].text, "X, Y Z"));
        CHECK(s->list[CONFIG_SETTING_OPACITY].number == 75 && s->list[CONFIG_SETTING_BG].colors[0] == 0xB1B2B3);
        ConfigFromSettings(&base, s, &now);
        CHECK(!memcmp(&base.scheme, &now.scheme, sizeof now.scheme) && now.pad_px == 77 && now.font_size == base.font_size);
        strcpy(s->list[CONFIG_SETTING_FONT].text, " New ");
        strcpy(s->list[CONFIG_SETTING_FALLBACKS].text, " One,, Two ,");
        s->list[CONFIG_SETTING_OPACITY].number = 50;
        s->list[CONFIG_SETTING_BRIGHT].colors[7] = 0x010203;
        ConfigFromSettings(&base, s, &now);
        CHECK(TestConfigFamilyIs(&now, "New") && now.font_fallbacks_len == 2 && now.scheme.bg.a == 128);
        CHECK(StrEq(ConfigFontFamilyName(&now.font_fallbacks[1]), STR("Two")) && TestColorIs(now.scheme.palette[15], 1, 2, 3));
        CHECK(TestColorIs(now.scheme.bg, 0xb1, 0xb2, 0xb3) && now.scheme.palette[14].r == base.scheme.palette[14].r);

        /* A number out of reach stays, for as long as it is left alone. */
        CHECK(TestConfigParse("[general]\npad = 4294967295\n", &base));
        ConfigToSettings(&base, s);
        ConfigFromSettings(&base, s, &now);
        CHECK(now.pad_px == UINT32_MAX && s->list[CONFIG_SETTING_PAD].max > 200 && !strcmp(s->list[CONFIG_SETTING_FONT].text, "monospace"));

        base.font_fallbacks_len = CONFIG_MAX_FONT_FALLBACKS;
        for (int i = 0; i < CONFIG_MAX_FONT_FALLBACKS; i++) {
            memset(base.font_fallbacks[i].name, 'a', CONFIG_MAX_FONT_FAMILY);
            base.font_fallbacks[i].len = CONFIG_MAX_FONT_FAMILY;
        }
        ConfigToSettings(&base, s);
        CHECK(strlen(s->list[CONFIG_SETTING_FALLBACKS].text) == CONFIG_MAX_FONT_FALLBACKS * (CONFIG_MAX_FONT_FAMILY + 2) - 2);
        free(s);
    }
}

static bool
TestShellIs(const char *line, const char *a, const char *b, const char *c)
{
    const char *want[] = { a, b, c, NULL };
    config_shell *s = malloc(sizeof *s);
    config conf;
    bool ok;
    int i = 0;

    ConfigDefault(&conf);
    strcpy(conf.shell, line);
    ok = ConfigShell(&conf, s) == (a != NULL);
    for (; ok && a && want[i]; i++) {
        ok = s->argv[i] && !strcmp(s->argv[i], want[i]);
    }
    ok = ok && (!a || !s->argv[i]);
    free(s);
    return ok;
}

static void
TestConfigShell(void)
{
    char src[1200], line[CONFIG_MAX_SHELL + 1];
    config_shell *s = malloc(sizeof *s);
    config c;
    int n = 0;

    CHECK(TestShellIs("", NULL, NULL, NULL) && TestShellIs("  ", NULL, NULL, NULL));
    CHECK(TestShellIs("pwsh", "pwsh", NULL, NULL) && TestShellIs("  wsl  -d\tUbuntu ", "wsl", "-d", "Ubuntu"));
    CHECK(TestShellIs("\"C:\\a b\\x.exe\" -i 'c \"d'", "C:\\a b\\x.exe", "-i", "c \"d"));
    CHECK(TestShellIs("a\"b c\"d '' \"open end", "ab cd", "", "open end"));

    /* As long, and in as many pieces, as it gets. */
    for (size_t i = 0; i < CONFIG_MAX_SHELL; i++) {
        line[i] = i % 2 ? ' ' : 'a';
    }
    line[CONFIG_MAX_SHELL] = 0;
    stbsp_snprintf(src, sizeof src, "[general]\nshell = '%s'\n", line);
    CHECK(TestConfigParse(src, &c) && ConfigShell(&c, s));
    while (s->argv[n]) {
        n++;
    }
    CHECK(n == CONFIG_MAX_SHELL / 2 && !strcmp(s->argv[n - 1], "a"));
    stbsp_snprintf(src, sizeof src, "[general]\nshell = '%sa'\n", line);
    CHECK(!TestConfigParse(src, &c) && !TestConfigParse("[general]\nshell = 1\n", &c));

    CHECK(TestConfigParse("", &c) && c.scrollback == VT_DEFAULT_SCROLLBACK && !c.shell[0]);
    CHECK(TestConfigParse("[general]\nscrollback = 0\n", &c) && !c.scrollback);
    CHECK(TestConfigParse("[general]\nscrollback = 4_000_000_000\n", &c) && c.scrollback == CONFIG_MAX_SCROLLBACK);
    free(s);
}

static void
TestStrParseFloat(void)
{
    float f;

    CHECK(StrParseFloat(STR("8.5"), &f) && f == 8.5f);
    CHECK(StrParseFloat(STR("1_0.5e0"), &f) && f == 10.5f);
    CHECK(StrParseFloat(STR("-1.5"), &f) && f == -1.5f);
    CHECK(StrParseFloat(STR("+2"), &f) && f == 2);
    CHECK(StrParseFloat(STR("0x1_0"), &f) && f == 16);
    CHECK(!StrParseFloat(STR(""), &f) && !StrParseFloat(STR("1__0"), &f) && !StrParseFloat(STR("_1"), &f));
    CHECK(!StrParseFloat(STR("1_"), &f) && !StrParseFloat(STR("1.5x"), &f) && !StrParseFloat(STR(" 1"), &f));
    CHECK(!StrParseFloat(STR("1979-05-27"), &f) && !StrParseFloat(STR("1_.5"), &f));
    CHECK(StrParseFloat(STR("1e1000"), &f) && isinf(f));
}


static bool
TestFrameResize(frame *f, uint32_t width, uint32_t height)
{
    DrawFrameResize(f, width, height);
    return f->width == width && f->height == height && f->dirty_full && f->pixels_memory.used >= (size_t)width * height * 4;
}

static bool
TestFrameNew(frame *f, uint32_t width, uint32_t height)
{
    *f = (frame){ 0 };
    return TestFrameResize(f, width, height) && !f->pixels[0] && !f->pixels[(size_t)width * height - 1];
}

static void
TestFrameDel(frame *f)
{
    ArenaRelease(&f->pixels_memory);
    ArenaRelease(&f->prev_memory);
}

static test_term *
TestDrawTerm(uint16_t cols, uint16_t rows, uint32_t scrollback)
{
    return TestTermNewWith(cols, rows, scrollback);
}

static void
TestDrawFeed(test_term *t, const char *s)
{
    TestTermFeedN(t, s, strlen(s));
}

static void
TestDrawDrain(test_term *t, const char *s)
{
    RingAppend(t->ring, StrCstr(s));
    RingDrain(t->ring, VtSink(t->vt), DRAIN_PRESSURE);
}

static void
TestDrawGraphics(test_term *t, uint16_t row, uint16_t col, const char *apc)
{
    char buf[32];

    stbsp_snprintf(buf, sizeof buf, "\x1b" "7\x1b[%u;%uH", row + 1u, col + 1u);
    TestDrawFeed(t, buf);
    TestDrawFeed(t, apc);
    TestDrawFeed(t, "\x1b" "8");
}

static void
TestDrawRender(frame *f, test_term *t)
{
    DrawFrame(f, t->vt, DrawGlyphsOf(NULL, 8), (selection){ 0 });
}

static bool
TestDrawFresh(frame *fresh, frame *f, test_term *t, selection sel)
{
    DrawFrameInvalidate(fresh);
    DrawFrameForgetPrev(fresh);
    DrawFrame(fresh, t->vt, DrawGlyphsOf(NULL, 8), sel);
    return memcmp(fresh->pixels, f->pixels, (size_t)f->width * f->height * sizeof *f->pixels) == 0;
}

static uint32_t
TestDrawAt(const frame *f, uint32_t x, uint32_t y)
{
    return f->pixels[(size_t)y * f->width + x];
}

static void
TestDrawBox(void)
{
    uint32_t px[64];
    clip c = { 0, 0, 8, 8 };
    size_t fg = 0;

    memset(px, 0, sizeof px);
    CHECK(DrawBoxPaint(px, 8, 8, 0, 0, 8, 8, 0xffffffffu, 0xff000000u, c, 0x2500, false));
    for (size_t i = 0; i < 64; i++) {
        fg += px[i] == 0xffffffffu;
    }
    CHECK(fg >= 8 && px[0] == 0);
    memset(px, 0, sizeof px);
    CHECK(DrawBoxPaint(px, 8, 8, 0, 0, 8, 8, 0xffffffffu, 0, c, 0x251C, false));
    CHECK(DrawBoxPaint(px, 8, 8, 0, 0, 8, 8, 0xffffffffu, 0, c, 0x2588, false));
    CHECK(px[0] == 0xffffffffu && px[63] == 0xffffffffu);
    CHECK(!DrawBoxPaint(px, 8, 8, 0, 0, 8, 8, 0xffffffffu, 0, c, 'A', false));
}

static bool
TestDrawCopyIs(test_term *t, const selection *sel, const char *want)
{
    str_buf text = { 0 };
    bool ok = DrawSelCopy(t->vt, sel, &text) && StrEq(StrBufView(&text), StrCstr(want));

    ArenaRelease(&text.memory);
    return ok;
}

static void
TestDrawSelect(void)
{
    selection sel = { 0 };
    test_term *t;

    DrawSelBegin(&sel, 2, 1);
    DrawSelExtend(&sel, 5, 2);
    CHECK(DrawSelContains(&sel, 2, 1, 8) && DrawSelContains(&sel, 0, 2, 8) && DrawSelContains(&sel, 5, 2, 8));
    CHECK(!DrawSelContains(&sel, 1, 1, 8) && !DrawSelContains(&sel, 6, 2, 8));
    CHECK(DrawSelCoversRow(&sel, 1, 8) && DrawSelCoversRow(&sel, 2, 8) && !DrawSelCoversRow(&sel, 0, 8));

    t = TestDrawTerm(8, 2, 4);
    VtFeedText(t->vt, STR("hello   \r\nwo rld  "));
    DrawSelBegin(&sel, 0, 0);
    DrawSelExtend(&sel, 7, 1);
    CHECK(TestDrawCopyIs(t, &sel, "hello\nwo rld"));
    TestTermDel(t);

    t = TestDrawTerm(12, 1, 2);
    VtFeedText(t->vt, STR("ab_cd ef!"));
    DrawSelGrab(&sel, t->vt, 3, 0, SEL_WORD);
    CHECK(sel.a.col == 0 && sel.b.col == 4);
    DrawSelDrag(&sel, t->vt, 7, 0);
    CHECK(TestDrawCopyIs(t, &sel, "ab_cd ef"));
    DrawSelGrab(&sel, t->vt, 2, 0, SEL_LINE);
    CHECK(sel.a.col == 0 && sel.b.col == 11);
    TestTermDel(t);

    t = TestDrawTerm(12, 1, 2);
    VtFeedText(t->vt, STR("ae\u0301b \U0001F468\u200D\U0001F469!"));
    DrawSelGrab(&sel, t->vt, 1, 0, SEL_WORD);
    CHECK(sel.a.col == 0 && sel.b.col == 2);
    DrawSelDrag(&sel, t->vt, 11, 0);
    CHECK(TestDrawCopyIs(t, &sel, "ae\u0301b \U0001F468\u200D\U0001F469!"));
    DrawSelClear(&sel);
    CHECK(TestDrawCopyIs(t, &sel, ""));
    TestTermDel(t);
}

static bool
TestDrawUrlIs(test_term *t, uint16_t col, uint16_t row, const char *want)
{
    char buf[512];
    link_span span;
    str got;

    if (!DrawLinkFind(t->vt, col, row, &span)) {
        if (want) {
            printf("no URL at %u,%u; want %s\n", col, row, want);
        }
        return want == NULL;
    }
    return want && DrawLinkText(t->vt, span, buf, sizeof buf, &got) && StrEq(got, StrCstr(want));
}

static bool
TestDrawLinkIs(test_term *t, uint16_t col, uint16_t row, const char *want)
{
    str got;

    if (!DrawLinkHyperlinkAt(t->vt, col, row, &got)) {
        return want == NULL;
    }
    return want && StrEq(got, StrCstr(want));
}

static void
TestDrawLinkUpdates(void)
{
    enum { cols = 16, rows = 6 };
    static const char *const pieces[] = {
        "http://a.b/c ", "www.ex.com ", "https://long.example/path/x ", "xx ", ")", "\r\n", "\r\n", "\r\n",
        "https://r.e/?to=", "www.in.side ", "abcdefgh", "\x1b[H", "\x1b[3;5H", "\x1b[K", "\x1b[2J",
        "\x1b[L", "\x1b[M", "\x1b[2S", "\x1b[T", "\x1b[@", "\x1b[P", "www.", "http", "://q.r ",
        "\x1b[?1049h", "\x1b[?1049l",
    };
    test_term *t = TestDrawTerm(cols, rows, 32);
    cell snap[cols * rows];
    bool snap_wraps[rows];
    link_set prev, got, want;
    bool ok = true;

    DrawLinkScan(t->vt, &prev);
    for (int r = 0; r < rows; r++) {
        memcpy(snap + r * cols, VtRowCells(t->vt, r), sizeof(cell) * cols);
        snap_wraps[r] = GridViewRowWrapped(VtGridConst(t->vt), r);
    }
    for (int step = 0; step < 20000 && ok; step++) {
        int32_t scroll = 0;
        int best = 0;
        bool dirty[rows], old_wraps[rows];

        for (uint32_t k = 1 + TestRandom(3); k > 0; k--) {
            TestDrawFeed(t, pieces[TestRandom(sizeof pieces / sizeof pieces[0])]);
        }
        if (TestRandom(6) == 0) {
            VtViewScroll(t->vt, (int32_t)TestRandom(7) - 3);
        }
        for (int32_t s = -(rows - 1); s < rows; s++) {
            int hits = 0;

            for (int r = 0; r < rows; r++) {
                int32_t from = r + s;

                if (from >= 0 && from < rows && !memcmp(VtRowCells(t->vt, r), snap + from * cols, sizeof(cell) * cols)) {
                    hits++;
                }
            }
            if (hits > best || (hits == best && abs(s) < abs(scroll))) {
                best = hits;
                scroll = s;
            }
        }
        if (TestRandom(5) == 0) {
            scroll = (int32_t)TestRandom(5) - 2;
        }
        for (int r = 0; r < rows; r++) {
            int32_t from = r + scroll;
            bool in = from >= 0 && from < rows;
            const cell *was = snap + (in ? from : r) * cols;

            old_wraps[r] = in ? snap_wraps[from] : false;
            dirty[r] = memcmp(VtRowCells(t->vt, r), was, sizeof(cell) * cols) != 0;
        }
        DrawLinkUpdate(t->vt, &prev, scroll, dirty, old_wraps, &got);
        DrawLinkScan(t->vt, &want);
        ok = got.n == want.n && !memcmp(got.spans, want.spans, want.n * sizeof want.spans[0]);
        prev = got;
        for (int r = 0; r < rows; r++) {
            memcpy(snap + r * cols, VtRowCells(t->vt, r), sizeof(cell) * cols);
            snap_wraps[r] = GridViewRowWrapped(VtGridConst(t->vt), r);
        }
    }
    CHECK(ok);
    TestTermDel(t);
}

static void
TestDrawLinks(void)
{
    test_term *t = TestDrawTerm(60, 3, 4);
    link_set set;
    link_span span;
    uint32_t sigs[4];
    char buf[64];
    str url;
    bool ok;

    VtFeedText(t->vt, STR("see https://example.com/a?b=1. ok\r\n"));
    VtFeedText(t->vt, STR("(http://x.org/wiki/Foo_(bar)) xhttp://no\r\n"));
    VtFeedText(t->vt, STR("ftp://nope http:// https://"));
    CHECK(TestDrawUrlIs(t, 4, 0, "https://example.com/a?b=1"));
    CHECK(TestDrawUrlIs(t, 28, 0, "https://example.com/a?b=1"));
    CHECK(TestDrawUrlIs(t, 29, 0, NULL) && TestDrawUrlIs(t, 0, 0, NULL));
    CHECK(TestDrawUrlIs(t, 1, 1, "http://x.org/wiki/Foo_(bar)"));
    CHECK(TestDrawUrlIs(t, 0, 1, NULL) && TestDrawUrlIs(t, 28, 1, NULL) && TestDrawUrlIs(t, 32, 1, NULL));
    CHECK(TestDrawUrlIs(t, 0, 2, NULL) && TestDrawUrlIs(t, 11, 2, NULL) && TestDrawUrlIs(t, 19, 2, NULL));
    TestTermDel(t);

    t = TestDrawTerm(20, 4, 4);
    VtFeedText(t->vt, STR("go: https://login.tailscale.com/a/1 x\r\n"));
    VtFeedText(t->vt, STR("http://a.b\r\nc"));
    CHECK(TestDrawUrlIs(t, 4, 0, "https://login.tailscale.com/a/1"));
    CHECK(TestDrawUrlIs(t, 10, 1, "https://login.tailscale.com/a/1"));
    CHECK(TestDrawUrlIs(t, 14, 1, "https://login.tailscale.com/a/1"));
    CHECK(TestDrawUrlIs(t, 16, 1, NULL) && TestDrawUrlIs(t, 0, 2, "http://a.b") && TestDrawUrlIs(t, 0, 3, NULL));
    DrawLinkScan(t->vt, &set);
    CHECK(set.n == 2 && set.spans[0].lo == 4 && set.spans[0].hi == 20 + 14);
    DrawLinkSetRowSigs(&set, 20, sigs, 4);
    CHECK(sigs[0] && sigs[1] && sigs[2] && !sigs[3] && sigs[0] != sigs[1]);
    CHECK(DrawLinkSetAt(&set, 21, &span) && DrawLinkSpanContains(span, 34) && !DrawLinkSetAt(&set, 3, &span));
    TestTermDel(t);

    t = TestDrawTerm(30, 2, 4);
    TestDrawFeed(t, "\x1b]8;id=a;https://one.example/\x1b\\one\x1b]8;;\x1b\\ two "
                    "\x1b]8;;file://box/tmp/x\x07three\x1b]8;;\x07");
    CHECK(TestDrawLinkIs(t, 0, 0, "https://one.example/") && TestDrawLinkIs(t, 2, 0, "https://one.example/"));
    CHECK(TestDrawLinkIs(t, 3, 0, NULL) && TestDrawLinkIs(t, 5, 0, NULL));
    CHECK(TestDrawLinkIs(t, 8, 0, "file://box/tmp/x"));
    CHECK((VtStyleOf(t->vt, VtCell(t->vt, 0, 0)).attrs & ATTR_LINK) && !(VtStyleOf(t->vt, VtCell(t->vt, 0, 3)).attrs & ATTR_LINK));
    CHECK(DrawLinkTargetAt(t->vt, 8, 0, buf, sizeof buf, &url) && StrEq(url, STR("file://box/tmp/x")));
    TestTermDel(t);

    t = TestDrawTerm(20, 2, 8);
    TestDrawFeed(t, "http://a))]])\r\nhttp://(b)]");
    CHECK(TestDrawUrlIs(t, 0, 0, "http://a") && TestDrawUrlIs(t, 0, 1, "http://(b)"));
    TestDrawFeed(t, "\r\nhttps://example.org/xxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\r\n");
    VtViewScroll(t->vt, 2);
    CHECK(GridViewRowWrapped(VtGridConst(t->vt), 1));
    CHECK(TestDrawUrlIs(t, 0, 0, NULL));
    DrawLinkScan(t->vt, &set);
    CHECK(set.n == 1);
    TestTermDel(t);

    t = TestDrawTerm(60, 3, 4);
    VtFeedText(t->vt, STR("see www.example.com/a. and (www.x.org) ok\r\n"));
    VtFeedText(t->vt, STR("www.nodot x.www.y.com a/www.b.com www. http://www.z.io\r\n"));
    CHECK(TestDrawUrlIs(t, 4, 0, "www.example.com/a") && TestDrawUrlIs(t, 28, 0, "www.x.org"));
    CHECK(TestDrawUrlIs(t, 0, 1, NULL) && TestDrawUrlIs(t, 14, 1, NULL) && TestDrawUrlIs(t, 24, 1, NULL));
    CHECK(TestDrawUrlIs(t, 34, 1, NULL) && TestDrawUrlIs(t, 39, 1, "http://www.z.io"));
    CHECK(DrawLinkFind(t->vt, 4, 0, &span) && DrawLinkUrl(t->vt, span, buf, sizeof buf, &url) &&
          StrEq(url, STR("http://www.example.com/a")));
    CHECK(DrawLinkFind(t->vt, 39, 1, &span) && DrawLinkUrl(t->vt, span, buf, sizeof buf, &url) && StrEq(url, STR("http://www.z.io")));
    CHECK(DrawLinkTargetAt(t->vt, 30, 0, buf, sizeof buf, &url) && StrEq(url, STR("http://www.x.org")));
    CHECK(!DrawLinkUrl(t->vt, span, buf, 4, &url));
    TestTermDel(t);

    TestDrawLinkUpdates();

    t = TestDrawTerm(30, 2, 4);
    for (int i = 0; i < HYPERLINKS_MIN_ENTRIES; i++) {
        char seq[64];

        stbsp_snprintf(seq, sizeof seq, "\x1b]8;;http://%d\x1b\\x\x1b]8;;\x1b\\", i);
        TestDrawFeed(t, seq);
    }
    CHECK(t->vt->hyperlinks->live == HYPERLINKS_MIN_ENTRIES);
    TestDrawFeed(t, "\x1b[2J\x1b[3J\x1b[H\x1b]8;;http://fresh\x1b\\y\x1b]8;;\x1b\\");
    CHECK(TestDrawLinkIs(t, 0, 0, "http://fresh"));
    CHECK(t->vt->hyperlinks->live < HYPERLINKS_MIN_ENTRIES / 8);
    ok = true;
    for (int i = 0; i < 3 * HYPERLINKS_MIN_ENTRIES; i++) {
        char seq[96], want[32];

        stbsp_snprintf(want, sizeof want, "http://again/%d", i);
        stbsp_snprintf(seq, sizeof seq, "\r\x1b]8;;%s\x1b\\x\x1b]8;;\x1b\\", want);
        TestDrawFeed(t, "\x1b[H");
        TestDrawFeed(t, seq);
        ok = ok && TestDrawLinkIs(t, 0, 0, want) && t->vt->hyperlinks->live <= HYPERLINKS_MIN_ENTRIES;
        if (i == 0) {
            TestDrawFeed(t, "\r\n\x1b]8;;http://kept\x1b\\k\x1b]8;;\x1b\\");
        }
    }
    CHECK(ok && TestDrawLinkIs(t, 0, 1, "http://kept"));
    TestTermDel(t);
}

/* A frame stays in place, and gives memory back once it is much smaller. */
static void
TestDrawFrameMemory(void)
{
    frame f;
    const uint32_t *pixels;
    size_t used;

    CHECK(TestFrameNew(&f, 1000, 1000));
    pixels = f.pixels;
    used = f.pixels_memory.used;
    CHECK(TestFrameResize(&f, 900, 1000) && f.pixels == pixels && f.pixels_memory.used == used);
    CHECK(TestFrameResize(&f, 1100, 1000) && f.pixels == pixels && f.pixels_memory.used >= 4400000);
    CHECK(TestFrameResize(&f, 100, 100) && f.pixels_memory.used == 40000 && f.pixels_memory.committed == ARENA_COMMIT);
    f.dirty_full = false;
    DrawFrameResize(&f, 100, 100);
    CHECK(!f.dirty_full);
    TestFrameDel(&f);
}

static void
TestDrawPresent(void)
{
    static const uint32_t want[16] = { 1, 1, 1, 1, 1, 7, 7, 1, 1, 7, 7, 1, 1, 1, 1, 1 };
    uint32_t buf[16] = { 0 };
    present_target dst = { buf, 4, 4, 4 };
    presenter p = { .force = true };
    frame f;
    shown s;

    CHECK(TestFrameNew(&f, 2, 2));
    for (int i = 0; i < 4; i++) {
        f.pixels[i] = 7;
    }
    CHECK(DrawPresenterUpdate(&p, dst, &f, 1).kind == SHOWN_ALL);
    CHECK(!memcmp(buf, want, sizeof want));
    f.pixels[2] = 9;
    f.dirty_full = false;
    f.dirty_y = 1;
    f.dirty_h = 1;
    s = DrawPresenterUpdate(&p, dst, &f, 1);
    CHECK(s.kind == SHOWN_ROWS && s.y == 2 && s.h == 1 && buf[2 * 4 + 1] == 9);
    f.dirty_h = 0;
    CHECK(DrawPresenterUpdate(&p, dst, &f, 1).kind == SHOWN_NONE);
    CHECK(DrawPresentOrigin(dst, &f).x == 1 && DrawPresentOrigin(dst, &f).w == 2);
    dst.pixels = NULL; /* The window shows the frame itself. */
    CHECK(DrawPresenterUpdate(&p, dst, &f, 1).kind == SHOWN_ALL);
    f.dirty_h = 1;
    s = DrawPresenterUpdate(&p, dst, &f, 1);
    CHECK(s.kind == SHOWN_ROWS && s.y == 2 && s.h == 1);
    TestFrameDel(&f);
}

#define TEST_RED_1X1 "\x1b_Ga=T,f=32,s=1,v=1,i=8,C=1,c=1,r=1;/wAA/w==\x1b\\"

static void
TestDrawImageAnchors(void)
{
    static const struct {
        uint16_t cols, rows;
        int64_t  row;
        int32_t  col;
    } sizes[] = { { 4, 6, 1, 1 }, { 8, 4, 0, 5 } };
    test_term *t = TestDrawTerm(8, 4, 20);
    frame f;

    t->vt->flags.cursor_visible = 0;
    VtSetPixelSize(t->vt, 4, 4, 0, 0);
    VtFeedText(t->vt, STR("abcdefghijklmnop"));
    TestDrawGraphics(t, 0, 5, TEST_RED_1X1);
    CHECK(TestFrameNew(&f, 32, 16));
    for (int n = 0; n < 3; n++) {
        for (size_t i = 0; i < 2; i++) {
            const kitty_placement *p;

            VtResize(t->vt, sizes[i].cols, sizes[i].rows);
            CHECK(TestFrameResize(&f, sizes[i].cols * 4u, sizes[i].rows * 4u));
            TestDrawRender(&f, t);
            CHECK(t->vt->kitty.placements_len == 1);
            p = &t->vt->kitty.placements[0];
            CHECK(p->row - VtImageBase(t->vt) == sizes[i].row && p->col == sizes[i].col);
            CHECK(f.pixels[sizes[i].row * 4 * f.width + sizes[i].col * 4] == 0xffff0000u);
        }
    }
    TestFrameDel(&f);
    TestTermDel(t);

    t = TestDrawTerm(4, 4, 20);
    t->vt->flags.cursor_visible = 0;
    VtSetPixelSize(t->vt, 4, 4, 0, 0);
    VtFeedText(t->vt, STR("abcdefgh"));
    TestDrawGraphics(t, 1, 1, TEST_RED_1X1);
    VtRegionScrollUp(t->vt, 2);
    VtViewScroll(t->vt, 2);
    VtResize(t->vt, 8, 4);
    CHECK(TestFrameNew(&f, 32, 16));
    TestDrawRender(&f, t);
    CHECK(GraphicsKittyStoreFind(&t->vt->kitty, 8) != NULL && t->vt->kitty.placements_len == 1);
    CHECK(t->vt->kitty.placements[0].row - VtImageBase(t->vt) == 0 && t->vt->kitty.placements[0].col == 5);
    CHECK(f.pixels[20] == 0xffff0000u);
    TestFrameDel(&f);
    TestTermDel(t);

    t = TestDrawTerm(4, 4, 50);
    t->vt->flags.cursor_visible = 0;
    VtSetPixelSize(t->vt, 4, 4, 0, 0);
    TestDrawGraphics(t, 1, 1, TEST_RED_1X1);
    VtFeedText(t->vt, STR("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
    VtViewScroll(t->vt, 1000);
    VtResize(t->vt, 8, 4);
    CHECK(VtScrollOffset(t->vt) > 0);
    CHECK(TestFrameNew(&f, 32, 16));
    TestDrawRender(&f, t);
    CHECK(f.pixels[20] == 0xffff0000u);
    TestFrameDel(&f);
    TestTermDel(t);

    t = TestDrawTerm(8, 4, 20);
    t->vt->flags.cursor_visible = 0;
    VtSetPixelSize(t->vt, 4, 4, 0, 0);
    TestDrawGraphics(t, 2, 5, TEST_RED_1X1);
    CHECK(GraphicsKittyStoreFind(&t->vt->kitty, 8)->pending.memory.base);
    VtResize(t->vt, 4, 4);
    CHECK(TestFrameNew(&f, 16, 16));
    TestDrawRender(&f, t);
    CHECK(f.pixels[12 * 16 + 4] == 0xffff0000u && !GraphicsKittyStoreFind(&t->vt->kitty, 8)->pending.memory.base);
    DrawFrameInvalidate(&f);
    TestDrawRender(&f, t);
    CHECK(f.pixels[12 * 16 + 4] == 0xffff0000u);
    VtSetPixelSize(t->vt, 8, 8, 0, 0);
    CHECK(TestFrameResize(&f, 32, 32));
    DrawFrame(&f, t->vt, DrawGlyphsOf(NULL, 16), (selection){ 0 });
    CHECK(f.pixels[24 * 32 + 8] == 0xffff0000u);
    VtResize(t->vt, 8, 4);
    CHECK(TestFrameResize(&f, 64, 32));
    DrawFrame(&f, t->vt, DrawGlyphsOf(NULL, 16), (selection){ 0 });
    CHECK(f.pixels[16 * 64 + 40] == 0xffff0000u);
    TestFrameDel(&f);
    TestTermDel(t);

    t = TestDrawTerm(4, 4, 20);
    t->vt->flags.cursor_visible = 0;
    VtSetPixelSize(t->vt, 4, 4, 0, 0);
    TestDrawGraphics(t, 0, 0, "\x1b_Ga=T,f=32,s=1,v=1,i=8,C=1,c=1,r=1,q=2;/wAA/w==\x1b\\");
    CHECK(TestFrameNew(&f, 16, 16));
    TestDrawRender(&f, t);
    CHECK(f.pixels[0] == 0xffff0000u);
    VtEd(t->vt, 2);
    TestDrawRender(&f, t);
    CHECK(f.pixels[0] == 0xff000000u && t->vt->kitty.placements_len == 0 && GraphicsKittyStoreFind(&t->vt->kitty, 8));
    for (int n = 0; n < 2; n++) {
        TestDrawGraphics(t, 0, 0, "\x1b_Ga=p,i=8,C=1,c=1,r=1,q=2;\x1b\\");
        VtMarkDirtyAll(t->vt);
        TestDrawRender(&f, t);
        CHECK(f.pixels[0] == 0xffff0000u);
        TestDrawGraphics(t, 0, 0, "\x1b_Ga=d,d=i,i=8,q=2;\x1b\\");
        TestDrawRender(&f, t);
        CHECK(f.pixels[0] == 0xff000000u);
    }
    TestFrameDel(&f);
    TestTermDel(t);

    t = TestDrawTerm(4, 4, 20);
    t->vt->flags.cursor_visible = 0;
    VtSetPixelSize(t->vt, 4, 4, 0, 0);
    VtFeedText(t->vt, STR("ab\u4e2dX"));
    TestDrawGraphics(t, 0, 2, TEST_RED_1X1);
    VtResize(t->vt, 3, 6);
    CHECK(TestFrameNew(&f, 12, 24));
    TestDrawRender(&f, t);
    CHECK(t->vt->kitty.placements[0].row - VtImageBase(t->vt) == 1 && t->vt->kitty.placements[0].col == 0);
    CHECK(f.pixels[4 * 12] == 0xffff0000u);
    TestFrameDel(&f);
    TestTermDel(t);

    t = TestDrawTerm(2, 2, 8);
    VtSetPixelSize(t->vt, 4, 4, 0, 0);
    t->vt->flags.cursor_visible = 0;
    CHECK(TestFrameNew(&f, 8, 8));
    TestDrawGraphics(t, 0, 0, "\x1b_Ga=T,f=32,s=1,v=1,i=4,C=1,c=1073741824,r=1;/wAA/w==\x1b\\");
    TestDrawRender(&f, t);
    CHECK(f.pixels[0] == 0xffff0000u);
    TestDrawGraphics(t, 0, 0, "\x1b_Ga=d,d=a,q=2\x1b\\");
    VtMarkDirtyAll(t->vt);
    TestDrawRender(&f, t);
    CHECK(f.pixels[0] == 0xff000000u);
    TestFrameDel(&f);
    TestTermDel(t);

    t = TestDrawTerm(4, 4, 8);
    t->vt->flags.cursor_visible = 0;
    VtSetPixelSize(t->vt, 4, 4, 0, 0);
    CHECK(TestFrameNew(&f, 16, 16));
    TestDrawGraphics(t, 1, 0, "\x1b_Ga=T,f=32,s=1,v=1,i=4,C=1,c=1,r=1;/wAA/w==\x1b\\");
    TestDrawRender(&f, t);
    CHECK(f.pixels[4 * 16] == 0xffff0000u);
    VtRegionScrollUp(t->vt, 1);
    TestDrawRender(&f, t);
    CHECK(f.pixels[0] == 0xffff0000u && f.pixels[4 * 16] == 0xff000000u);
    VtRegionScrollUp(t->vt, 1);
    TestDrawRender(&f, t);
    CHECK(f.pixels[0] == 0xff000000u);
    VtGrid(t->vt)->scroll = 2;
    VtMarkDirtyAll(t->vt);
    TestDrawRender(&f, t);
    CHECK(f.pixels[4 * 16] == 0xffff0000u && f.pixels[0] == 0xff000000u);
    TestFrameDel(&f);
    TestTermDel(t);

    t = TestDrawTerm(4, 4, 16);
    VtSetPixelSize(t->vt, 4, 4, 0, 0);
    t->vt->flags.cursor_visible = 0;
    VtFeedText(t->vt, STR("AAAABBBBCCCCDDDD"));
    {
        kitty_image img = TestImage(1, 1);

        memcpy(img.rgba, (uint8_t[]){ 255, 0, 0, 255 }, 4);
        CHECK(GraphicsKittyStorePlaceImage(&t->vt->kitty, img, (kitty_cursor){ .row = 3 }, 0));
    }
    VtResize(t->vt, 4, 2);
    CHECK(t->vt->kitty.placements[0].row == 3 && VtImageBase(t->vt) == 2);
    CHECK(TestFrameNew(&f, 16, 8));
    TestDrawRender(&f, t);
    CHECK(f.pixels[4 * f.width] == 0xffff0000u);
    TestFrameDel(&f);
    TestTermDel(t);
}

static void
TestDrawLines(test_term *t, uint8_t *n, int count, bool text)
{
    for (int k = 0; k < count; k++) {
        grid *g = VtGrid(t->vt);

        g->cursor.row = 5;
        g->cursor.col = 0;
        if (text) {
            for (int c = 0; c < 4; c++) {
                VtPrintCodepoint(t->vt, 'A' + (uint8_t)(*n + c) % 26);
            }
            (*n)++;
        }
        VtCarriageReturn(t->vt);
        VtIndex(t->vt);
    }
}

static void
TestDrawPut(test_term *t, uint16_t row, uint16_t col, uint32_t cp)
{
    grid *g = VtGrid(t->vt);

    g->cursor.row = row;
    g->cursor.col = col;
    g->wrap_pending = false;
    VtPrintCodepoint(t->vt, cp);
}

/* Whatever changes, what is drawn over the last frame is what a new one has. */
static void
TestDrawPartial(type_context *fonts)
{
    enum { COLS = 24, ROWS = 7, W = 10, H = 30 };
    static const uint32_t cps[] = { 'a', 'W', 'j', '_', '|', ' ', 0xE9, 0x301, 0x2500, 0x2588, 0x2592, 0x4E2D, 0x1F600 };
    static const char *const seqs[] = { "\x1b[4m", "\x1b[4:3m", "\x1b[9m", "\x1b[3m", "\x1b[7m", "\x1b[0m", "\x1b[41m", "\x1b[31;1m",
                                        "\x1b[2 q", "\x1b[3 q", "\x1b[5 q", "\x1b[?25l", "\x1b[?25h", "\x1b[K", "\x1b[2J", "http://a.bc/d ",
                                        "\x1b[L", "\x1b[M", "\x1b[3P", "\x1b[2@" };
    test_term *t = TestDrawTerm(COLS, ROWS, 30);
    glyphs g = DrawGlyphsOf(fonts, 16);
    frame f, fresh;
    selection sel = { 0 };
    bool moved = false;

    g.baseline += 4; /* No glyph gets to another row: what does stays there until that is drawn too. */
    VtSetPixelSize(t->vt, W, H, 0, 0);
    CHECK(TestFrameNew(&f, COLS * W, ROWS * H) && TestFrameNew(&fresh, COLS * W, ROWS * H));
    for (int step = 0; step < 600; step++) {
        switch (TestRandom(8)) {
        case 0:
            TestDrawFeed(t, "\r\n");
            break;
        case 1:
            VtViewScroll(t->vt, (int32_t)TestRandom(7) - 3);
            break;
        case 2:
            sel = (selection){ 0 };
            if (!TestRandom(3)) {
                DrawSelBegin(&sel, (uint16_t)TestRandom(COLS), (uint16_t)TestRandom(ROWS));
                DrawSelExtend(&sel, (uint16_t)TestRandom(COLS), (uint16_t)TestRandom(ROWS));
            }
            break;
        case 3:
            TestDrawFeed(t, seqs[TestRandom(sizeof seqs / sizeof *seqs)]);
            break;
        case 4:
            VtCup(t->vt, (uint16_t)(1 + TestRandom(ROWS)), (uint16_t)(1 + TestRandom(COLS)));
            break;
        default:
            for (uint32_t n = 1 + TestRandom(3); n; n--) {
                VtPrintCodepoint(t->vt, cps[TestRandom(sizeof cps / sizeof *cps)]);
            }
            break;
        }
        DrawFrame(&f, t->vt, g, sel);
        moved |= f.pixels != (uint32_t *)f.pixels_memory.base;
        DrawFrameInvalidate(&fresh);
        DrawFrameForgetPrev(&fresh);
        DrawFrame(&fresh, t->vt, g, sel);
        CHECK(!memcmp(f.pixels, fresh.pixels, (size_t)f.width * f.height * sizeof *f.pixels));
    }
    CHECK(moved && f.pixels_memory.used <= (size_t)f.width * f.height * 6 + ARENA_ALIGN);

    /* Far from what changed, not even the same row is drawn. */
    TestDrawFeed(t, "\x1b[0m\x1b[2J\x1b[?25h\x1b[3;1H");
    VtViewBottom(t->vt);
    DrawFrame(&f, t->vt, g, (selection){ 0 });
    f.pixels[(size_t)(2 * H + 1) * f.width + (COLS - 1) * W] = 0x123456;
    TestDrawFeed(t, "a");
    DrawFrame(&f, t->vt, g, (selection){ 0 });
    CHECK(f.dirty_y == 2 * H && f.dirty_h == H && f.pixels[(size_t)(2 * H + 1) * f.width + (COLS - 1) * W] == 0x123456);
    TestFrameDel(&f);
    TestFrameDel(&fresh);
    TestTermDel(t);
}

static void
TestDrawIncremental(void)
{
    static const char img_a[] = "\x1b_Ga=T,f=32,s=2,v=2,i=4,C=1,c=3,r=3,q=2;/wAA/wD/AIAAAAAAAAD//w==\x1b\\";
    static const char img_b[] = "\x1b_Ga=T,f=32,s=2,v=2,i=4,C=1,c=3,r=3,q=2;CQkJ/8hkAEAAAAAAMjxG/w==\x1b\\";
    static const struct {
        int lines;
        int image;
    } steps[] = { { 8, 0 }, { 3, 0 }, { 1, 1 }, { 2, 0 }, { 0, 2 }, { 4, 0 } };
    enum { PLACE, EDIT, LINES, BLANK, IDLE };
    static const struct {
        int         kind;
        const char *seq;
        uint16_t    row, col;
        uint32_t    cp;
    } actions[] = {
        { EDIT, NULL, 2, 2, 'x' }, { PLACE, img_a, 1, 0, 0 }, { IDLE, NULL, 0, 0, 0 }, { EDIT, NULL, 2, 2, 'y' },
        { EDIT, NULL, 3, 3, 'z' }, { EDIT, NULL, 0, 0, 'q' }, { PLACE, img_b, 1, 0, 0 }, { LINES, NULL, 1, 0, 0 },
        { BLANK, NULL, 1, 0, 0 },  { LINES, NULL, 2, 0, 0 },  { EDIT, NULL, 1, 2, 'w' }, { PLACE, img_a, 3, 0, 0 },
        { BLANK, NULL, 1, 0, 0 },  { LINES, NULL, 1, 0, 0 },  { BLANK, NULL, 2, 0, 0 },
    };
    test_term *t = TestDrawTerm(6, 6, 32);
    frame f, fresh;
    uint8_t n = 0;
    int compactions = 0;
    selection sel = { 0 };

    VtSetPixelSize(t->vt, 4, 4, 0, 0);
    t->vt->flags.cursor_visible = 0;
    CHECK(TestFrameNew(&f, 24, 24) && TestFrameNew(&fresh, 24, 24));
    for (size_t i = 0; i < sizeof steps / sizeof steps[0]; i++) {
        TestDrawLines(t, &n, steps[i].lines, true);
        if (steps[i].image == 1) {
            TestDrawGraphics(t, 2, 1, "\x1b_Ga=T,f=32,s=1,v=1,i=4,C=1,c=2,r=2;/wAA/w==\x1b\\");
        } else if (steps[i].image == 2) {
            TestDrawGraphics(t, 0, 0, "\x1b_Ga=d,d=a,q=2\x1b\\");
        }
        if (steps[i].lines > 0 && steps[i].lines <= 3 && f.prev_len) {
            CHECK(DrawScrollDelta(t->vt, f.prev, f.prev_len, 6, 6) == steps[i].lines);
        }
        TestDrawRender(&f, t);
        CHECK(TestDrawFresh(&fresh, &f, t, sel));
    }
    TestFrameDel(&f);
    TestFrameDel(&fresh);
    TestTermDel(t);

    t = TestDrawTerm(6, 6, 32);
    VtSetPixelSize(t->vt, 4, 4, 0, 0);
    t->vt->flags.cursor_visible = 0;
    CHECK(TestFrameNew(&f, 24, 24) && TestFrameNew(&fresh, 24, 24));
    TestDrawRender(&f, t);
    n = 0;
    for (size_t i = 0; i < sizeof actions / sizeof actions[0]; i++) {
        int expect = -1;

        switch (actions[i].kind) {
        case PLACE:
            VtGrid(t->vt)->cursor = (cursor){ actions[i].row, 1 };
            TestDrawGraphics(t, actions[i].row, 1, actions[i].seq);
            break;
        case EDIT:
            TestDrawPut(t, actions[i].row, actions[i].col, actions[i].cp);
            expect = 1;
            break;
        case LINES:
        case BLANK:
            TestDrawLines(t, &n, actions[i].row, actions[i].kind == LINES);
            break;
        default:
            expect = 0;
            break;
        }
        TestDrawRender(&f, t);
        if (expect >= 0 && f.dirty_h != (uint32_t)expect * 4) {
            printf("static images: step %zu repainted %u rows of pixels\n", i, f.dirty_h);
            CHECK(false);
        }
        CHECK(TestDrawFresh(&fresh, &f, t, sel));
    }
    TestFrameDel(&f);
    TestFrameDel(&fresh);
    TestTermDel(t);

    t = TestDrawTerm(6, 6, 32);
    VtSetPixelSize(t->vt, 4, 4, 0, 0);
    CHECK(TestFrameNew(&f, 24, 24) && TestFrameNew(&fresh, 24, 24));
    for (uint16_t r = 0; r < 6; r++) {
        VtGrid(t->vt)->cursor = (cursor){ r, 0 };
        for (int c = 0; c < 5; c++) {
            VtPrintCodepoint(t->vt, 'a' + (r * 5 + c) % 26);
        }
    }
    TestDrawGraphics(t, 2, 0, "\x1b_Ga=T,f=32,s=1,v=1,i=4,C=1,c=3,r=1,q=2;/wAA/w==\x1b\\");
    VtGrid(t->vt)->cursor = (cursor){ 2, 1 };
    VtGrid(t->vt)->wrap_pending = false;
    for (int step = 0; step < 3; step++) {
        if (step) {
            VtRegionScrollUp(t->vt, 1);
        }
        TestDrawRender(&f, t);
        CHECK(TestDrawFresh(&fresh, &f, t, sel));
    }
    TestFrameDel(&f);
    TestFrameDel(&fresh);
    TestTermDel(t);

    t = TestDrawTerm(6, 4, 8);
    VtSetPixelSize(t->vt, 4, 4, 0, 0);
    t->vt->flags.cursor_visible = 0;
    t->vt->styles->limit = 8;
    CHECK(TestFrameNew(&f, 24, 16) && TestFrameNew(&fresh, 24, 16));
    for (int step = 0; step < 300; step++) {
        for (int k = 0; k < 3; k++) {
            grid *g = VtGrid(t->vt);
            uint32_t gen;

            g->cursor = (cursor){ (uint16_t)TestRandom(4), (uint16_t)TestRandom(6) };
            g->wrap_pending = false;
            g->pen.fg = (color){ (uint8_t)TestRandom(256), (uint8_t)TestRandom(256), (uint8_t)TestRandom(256), 255 };
            g->pen.attrs = TestRandom(2) ? g->pen.attrs | ATTR_FG_EXPLICIT : g->pen.attrs & ~ATTR_FG_EXPLICIT;
            g->pen.bg = (color){ (uint8_t)TestRandom(4), 0, 0, 255 };
            g->pen.attrs = TestRandom(2) ? g->pen.attrs | ATTR_BG_EXPLICIT : g->pen.attrs & ~ATTR_BG_EXPLICIT;
            gen = t->vt->styles->gen;
            VtPrintCodepoint(t->vt, 'a' + TestRandom(3));
            compactions += t->vt->styles->gen != gen;
        }
        if (step % 25 == 24) {
            VtSetDefaultColor(t->vt, step % 50 == 24, (color){ 9, 9, (uint8_t)(step % 256), 255 });
        }
        TestDrawRender(&f, t);
        CHECK(TestDrawFresh(&fresh, &f, t, sel));
    }
    CHECK(compactions > 10);
    TestFrameDel(&f);
    TestFrameDel(&fresh);
    TestTermDel(t);

    t = TestDrawTerm(2, 1, 1);
    VtSetPixelSize(t->vt, 4, 4, 0, 0);
    t->vt->flags.cursor_visible = 0;
    CHECK(TestFrameNew(&f, 8, 4) && TestFrameNew(&fresh, 8, 4));
    {
        grid *g = VtGrid(t->vt);
        cell first;

        g->pen.bg = (color){ 200, 0, 0, 255 };
        VtPrintCodepoint(t->vt, 'a');
        first = GridCellAt(VtGrid(t->vt), 0, 0);
        TestDrawRender(&f, t);
        g->cursor.col = 0;
        g->wrap_pending = false;
        g->pen.bg = (color){ 0, 0, 200, 255 };
        VtPrintCodepoint(t->vt, 'a');
        GridStylesCompact(t->vt->styles);
        CHECK(first.codepoint == GridCellAt(VtGrid(t->vt), 0, 0).codepoint && first.style == GridCellAt(VtGrid(t->vt), 0, 0).style);
        TestDrawRender(&f, t);
        TestDrawRender(&fresh, t);
        CHECK(!memcmp(fresh.pixels, f.pixels, sizeof(uint32_t) * 8 * 4));
    }
    TestFrameDel(&f);
    TestFrameDel(&fresh);
    TestTermDel(t);

    t = TestDrawTerm(4, 2, 4);
    VtSetPixelSize(t->vt, 4, 4, 0, 0);
    t->vt->flags.cursor_visible = 0;
    VtFeedText(t->vt, STR("hello"));
    CHECK(TestFrameNew(&f, 16, 8) && TestFrameNew(&fresh, 16, 8));
    TestDrawRender(&f, t);
    for (int e = 1; e >= 0; e--) {
        VtSetPrivate(t->vt, (uint32_t[]){ 5 }, 1, e);
        TestDrawRender(&f, t);
        DrawFrameInvalidate(&fresh);
        TestDrawRender(&fresh, t);
        CHECK(!memcmp(fresh.pixels, f.pixels, sizeof(uint32_t) * 16 * 8));
    }
    TestFrameDel(&f);
    TestFrameDel(&fresh);
    TestTermDel(t);

    t = TestDrawTerm(4, 4, 16);
    VtSetPixelSize(t->vt, 4, 4, 0, 0);
    t->vt->flags.cursor_visible = 0;
    VtFeedText(t->vt, STR("AAAABBBBCCCCDDDD"));
    CHECK(TestFrameNew(&f, 16, 16) && TestFrameNew(&fresh, 16, 16));
    DrawSelBegin(&sel, 1, 2);
    DrawFrame(&f, t->vt, DrawGlyphsOf(NULL, 8), sel);
    VtRegionScrollUp(t->vt, 1);
    DrawFrame(&f, t->vt, DrawGlyphsOf(NULL, 8), sel);
    DrawFrame(&fresh, t->vt, DrawGlyphsOf(NULL, 8), sel);
    CHECK(!memcmp(fresh.pixels, f.pixels, sizeof(uint32_t) * 16 * 16));
    TestFrameDel(&f);
    TestFrameDel(&fresh);
    TestTermDel(t);
}

static void
TestDrawPlaceholders(void)
{
    test_term *t = TestDrawTerm(4, 3, 20);
    const uint32_t red = 0xffff0000u, blue = 0xff0000ffu;
    uint32_t bg;
    frame f;

    t->vt->flags.cursor_visible = 0;
    VtSetPixelSize(t->vt, 4, 4, 0, 0);
    TestDrawDrain(t, "\x1b_Ga=T,U=1,q=2,f=32,s=2,v=1,i=42,c=2,r=1;/wAA/wAA//8=\x1b\\");
    TestDrawDrain(t, "\x1b_Ga=T,U=1,q=2,f=32,s=2,v=1,i=7,c=1,r=1;/wAA/wAA//8=\x1b\\");
    TestDrawDrain(t, "\x1b[38;5;42m\U0010EEEE\u0305\u0305\U0010EEEE\u0305\u030D\r\n");
    TestDrawDrain(t, "\U0010EEEE\u0305\u0305\U0010EEEE\u0305\r\n");
    TestDrawDrain(t, "\x1b[38;5;7m\U0010EEEE\u0305\u0305\x1b[39m");
    CHECK(TestFrameNew(&f, 16, 12));
    VtDecodeImagesInBackground(t->vt);
    TestDrawRender(&f, t);
    bg = TestDrawAt(&f, 1, 1);
    CHECK(bg != red && bg != blue);
    TestFinishDecodes(&t->vt->kitty);
    TestDrawRender(&f, t);
    CHECK(TestDrawAt(&f, 1, 1) == red && TestDrawAt(&f, 5, 2) == blue);
    CHECK(TestDrawAt(&f, 3, 5) == red && TestDrawAt(&f, 6, 6) == blue);
    CHECK(TestDrawAt(&f, 1, 8) == bg && TestDrawAt(&f, 1, 9) == red);
    CHECK(TestDrawAt(&f, 3, 10) == blue && TestDrawAt(&f, 1, 11) == bg);
    CHECK(TestDrawAt(&f, 9, 1) == bg);
    TestFrameDel(&f);
    TestTermDel(t);
}

static void
TestDrawText(void)
{
    test_term *t = TestDrawTerm(12, 3, 20);
    frame f;
    uint32_t bg;

    VtSetPixelSize(t->vt, 4, 8, 0, 0);
    t->vt->flags.cursor_visible = 0;
    CHECK(TestFrameNew(&f, 48, 24));
    TestDrawDrain(t, "abcdefghijklmnop");
    TestDrawRender(&f, t);
    bg = TestDrawAt(&f, 0, 0);
    CHECK(TestDrawAt(&f, 0, 8 + 6) == bg);
    TestDrawDrain(t, "\x1b[1;1Hzzz http://a");
    TestDrawRender(&f, t);
    CHECK(TestDrawAt(&f, 0, 6) == bg && TestDrawAt(&f, 16, 6) != bg);
    CHECK(TestDrawAt(&f, 0, 8 + 6) != bg && TestDrawAt(&f, 12, 8 + 6) != bg && TestDrawAt(&f, 16, 8 + 6) == bg);
    TestFrameDel(&f);
    TestTermDel(t);

    t = TestDrawTerm(4, 1, 20);
    VtSetPixelSize(t->vt, 4, 8, 0, 0);
    t->vt->flags.cursor_visible = 0;
    TestDrawFeed(t, "\x1b[9m  \x1b[29m  ");
    CHECK(TestFrameNew(&f, 16, 8));
    TestDrawRender(&f, t);
    bg = TestDrawAt(&f, 0, 0);
    CHECK(TestDrawAt(&f, 0, 4) != bg && TestDrawAt(&f, 7, 4) != bg);
    CHECK(TestDrawAt(&f, 0, 3) == bg && TestDrawAt(&f, 0, 5) == bg && TestDrawAt(&f, 8, 4) == bg);
    TestFrameDel(&f);
    TestTermDel(t);

    if (DEBUG_LIVE) {
        bool found = false;

        t = TestDrawTerm(4, 2, 2);
        VtSetPixelSize(t->vt, 8, 8, 0, 0);
        t->vt->debug.overlay = (debug_overlay){ .grid = true, .hud = true, .cursor = true };
        CHECK(TestFrameNew(&f, 32, 16));
        TestDrawRender(&f, t);
        for (size_t i = 0; i < 32 * 16; i++) {
            found |= f.pixels[i] == HUD_GRID;
        }
        CHECK(found && f.dirty_full);
        TestFrameDel(&f);
        TestTermDel(t);
    }
}

static void
TestDrawFonts(void)
{
    loaded_font regular;
    type_context *ctx;
    test_term *t;
    frame f;
    uint32_t bg, ink[2] = { 0, 0 };

    if (!TestFontSystem("Consolas", 0, &regular)) {
        printf("skip: Consolas is not installed\n");
        ArenaRelease(&test_files);
        ArenaRelease(&test_glyphs);
        return;
    }
    CHECK(TestFontsNew(&ctx, (type_options){ 256, 256, 64 }));
    CHECK(!FontTypeAddFont(ctx, regular.bytes, regular.len, (face_options){ .index = regular.index }, NULL));
    t = TestDrawTerm(4, 1, 1);
    VtSetPixelSize(t->vt, 10, 22, 0, 0);
    t->vt->flags.cursor_visible = 0;
    CHECK(TestFrameNew(&f, 40, 22));
    VtFeedText(t->vt, STR("ee\u0301"));
    CHECK(GridCellIsCluster(VtCell(t->vt, 0, 1)));
    DrawFrame(&f, t->vt, DrawGlyphsOf(ctx, 16), (selection){ 0 });
    bg = ColorPack(t->vt->scheme.bg);
    for (uint32_t c = 0; c < 2; c++) {
        for (uint32_t y = 0; y < 22; y++) {
            for (uint32_t x = 0; x < 10; x++) {
                ink[c] += TestDrawAt(&f, c * 10 + x, y) != bg;
            }
        }
    }
    CHECK(ink[0] > 0 && ink[1] > ink[0]);
    TestFrameDel(&f);
    TestTermDel(t);
    TestDrawPartial(ctx);
    TestFontsDel(ctx);
    ArenaRelease(&test_files);
    ArenaRelease(&test_glyphs);
}

typedef struct {
    char   bytes[16384];
    size_t len;
    int    writes;
} test_capture;

static void
TestCaptureWrite(void *ctx, str bytes)
{
    test_capture *c = ctx;

    memcpy(c->bytes + c->len, bytes.ptr, bytes.len);
    c->len += bytes.len;
    c->writes++;
}

static bool
TestCaptureIs(const test_capture *c, str want)
{
    return c->len == want.len && !memcmp(c->bytes, want.ptr, want.len);
}

static bool
TestKeyIs(key_code code, key_mod mods, uint16_t kitty, uint8_t mok, uint32_t cp, str want)
{
    char buf[INPUT_BUF];
    input_modes modes = { .kitty = kitty, .modify_other_keys = mok, .cols = 80, .rows = 24 };
    str got = InputKey(code, mods, modes, cp, buf);

    if (!StrEq(got, want)) {
        printf("key %d mods %d%d%d%d kitty %u mok %u cp %u: got %zu bytes\n", code, mods.shift, mods.ctrl, mods.alt, mods.super, kitty,
               mok, cp, got.len);
        return false;
    }
    return true;
}

static void
TestInputKeys(void)
{
    const key_mod none = { 0 }, shift = { .shift = 1 }, ctrl = { .ctrl = 1 }, alt = { .alt = 1 }, ctrl_alt = { .ctrl = 1, .alt = 1 },
                  super = { .super = 1 };
    char buf[INPUT_BUF];

    CHECK(TestKeyIs(KEY_TAB, shift, 0, 1, 0, STR("\x1b[Z")));
    CHECK(TestKeyIs(KEY_TAB, none, 0, 1, 0, STR("\t")));
    CHECK(TestKeyIs(KEY_TAB, shift, 1, 1, 0, STR("\x1b[9;2u")));
    CHECK(TestKeyIs(KEY_ENTER, shift, 0, 1, 0, STR("\x1b[27;2;13~")));
    CHECK(TestKeyIs(KEY_ENTER, shift, 1, 1, 0, STR("\x1b[13;2u")));
    CHECK(TestKeyIs(KEY_ENTER, none, 0, 1, 0, STR("\r")));
    CHECK(TestKeyIs(KEY_ENTER, alt, 0, 1, 0, STR("\x1b\r")));
    CHECK(TestKeyIs(KEY_ENTER, shift, 0, 0, 0, STR("\r")));
    CHECK(TestKeyIs(KEY_UNKNOWN, ctrl, 0, 1, '.', STR("\x1b[27;5;46~")));
    CHECK(TestKeyIs(KEY_UNKNOWN, ctrl, 1, 1, '.', STR("\x1b[46;5u")));
    CHECK(TestKeyIs(KEY_UNKNOWN, ctrl, 0, 0, '.', STR("")));
    CHECK(TestKeyIs(KEY_UNKNOWN, ctrl, 0, 1, 'a', STR("\x01")));
    CHECK(TestKeyIs(KEY_UNKNOWN, ctrl, 1, 1, 'a', STR("\x1b[97;5u")));
    CHECK(TestKeyIs(KEY_UNKNOWN, ctrl, 0, 2, 'a', STR("\x1b[27;5;97~")));
    CHECK(TestKeyIs(KEY_UNKNOWN, ctrl, 0, 1, ' ', (str){ "\0", 1 }));
    CHECK(TestKeyIs(KEY_UNKNOWN, ctrl, 0, 1, '?', STR("\x7f")));
    CHECK(TestKeyIs(KEY_UNKNOWN, alt, 0, 1, 'a', STR("\x1b" "a")));
    CHECK(TestKeyIs(KEY_UNKNOWN, (key_mod){ .alt = 1, .shift = 1 }, 0, 0, 'a', STR("\x1b" "A")));
    CHECK(TestKeyIs(KEY_UNKNOWN, ctrl_alt, 0, 1, 'a', STR("\x1b[27;7;97~")));
    CHECK(TestKeyIs(KEY_UNKNOWN, super, 0, 1, 'a', STR("\x1b[27;9;97~")));
    CHECK(TestKeyIs(KEY_UNKNOWN, none, 0, 1, 'a', STR("a")));
    CHECK(TestKeyIs(KEY_UNKNOWN, shift, 0, 1, 'a', STR("\x1b[27;2;97~")));
    CHECK(TestKeyIs(KEY_UNKNOWN, shift, 0, 0, 'a', STR("A")));
    CHECK(TestKeyIs(KEY_UNKNOWN, none, 0, 1, 0x3B1, STR("")));
    CHECK(TestKeyIs(KEY_UNKNOWN, ctrl, 0, 1, 0x3B1, STR("\x1b[27;5;945~")));
    CHECK(TestKeyIs(KEY_UNKNOWN, ctrl, 1, 1, 0x3B1, STR("\x1b[945;5u")));
    CHECK(TestKeyIs(KEY_UNKNOWN, ctrl, 1, 1, 0x1F600, STR("")));
    CHECK(TestKeyIs(KEY_UNKNOWN, none, 0, 1, 0, STR("")));
    CHECK(TestKeyIs(KEY_ARROW_UP, none, 0, 1, 0, STR("\x1b[A")));
    CHECK(TestKeyIs(KEY_ARROW_UP, ctrl, 0, 1, 0, STR("\x1b[1;5A")));
    CHECK(TestKeyIs(KEY_ARROW_UP, shift, 0, 1, 0, STR("\x1b[1;2A")));
    CHECK(TestKeyIs(KEY_ARROW_UP, none, 1, 1, 0, STR("\x1b[A")));
    CHECK(TestKeyIs(KEY_ARROW_UP, none, 8, 1, 0, STR("\x1b[A")));
    CHECK(TestKeyIs(KEY_ARROW_LEFT, ctrl, 1, 1, 0, STR("\x1b[1;5D")));
    CHECK(TestKeyIs(KEY_BACKSPACE, shift, 0, 1, 0, STR("\x7f")));
    CHECK(TestKeyIs(KEY_BACKSPACE, shift, 0, 2, 0, STR("\x1b[27;2;127~")));
    CHECK(TestKeyIs(KEY_BACKSPACE, ctrl, 0, 1, 0, STR("\x08")));
    CHECK(TestKeyIs(KEY_BACKSPACE, alt, 0, 1, 0, STR("\x1b\x7f")));
    CHECK(TestKeyIs(KEY_BACKSPACE, none, 8, 1, 0, STR("\x1b[127u")));
    CHECK(TestKeyIs(KEY_ESCAPE, none, 0, 1, 0, STR("\x1b")));
    CHECK(TestKeyIs(KEY_ESCAPE, none, 1, 1, 0, STR("\x1b[27u")));
    CHECK(TestKeyIs(KEY_ESCAPE, ctrl, 0, 1, 0, STR("\x1b[27;5;27~")));
    CHECK(TestKeyIs(KEY_SPACE, ctrl, 0, 1, 0, (str){ "\0", 1 }));
    CHECK(TestKeyIs(KEY_SPACE, alt, 0, 1, 0, STR("\x1b ")));
    CHECK(TestKeyIs(KEY_SPACE, shift, 0, 1, 0, STR("\x1b[27;2;32~")));
    CHECK(TestKeyIs(KEY_HOME, none, 0, 1, 0, STR("\x1b[H")));
    CHECK(TestKeyIs(KEY_END, shift, 1, 1, 0, STR("\x1b[1;2F")));
    CHECK(TestKeyIs(KEY_DELETE, none, 0, 1, 0, STR("\x1b[3~")));
    CHECK(TestKeyIs(KEY_PAGE_UP, ctrl, 0, 1, 0, STR("\x1b[5;5~")));
    CHECK(TestKeyIs(KEY_PAGE_DOWN, ctrl, 1, 1, 0, STR("\x1b[6;5~")));
    CHECK(TestKeyIs(KEY_INSERT, none, 8, 1, 0, STR("\x1b[2~")));
    CHECK(TestKeyIs(KEY_F1, none, 0, 1, 0, STR("\x1bOP")));
    CHECK(TestKeyIs(KEY_F4, alt, 0, 1, 0, STR("\x1b[1;3S")));
    CHECK(TestKeyIs(KEY_F2, none, 8, 1, 0, STR("\x1b[Q")));
    CHECK(TestKeyIs(KEY_F5, none, 0, 1, 0, STR("\x1b[15~")));
    CHECK(TestKeyIs(KEY_F12, shift, 0, 1, 0, STR("\x1b[24;2~")));
    CHECK(TestKeyIs(KEY_F11, none, 8, 1, 0, STR("\x1b[23~")));
    CHECK(TestKeyIs(KEY_UNKNOWN, shift, 8, 1, 'A', STR("\x1b[97;2u")));
    CHECK(StrEq(InputKey(KEY_ARROW_UP, none, (input_modes){ .app_cursor = true }, 0, buf), STR("\x1bOA")));
    CHECK(StrEq(InputKey(KEY_HOME, none, (input_modes){ .app_cursor = true }, 0, buf), STR("\x1bOH")));
}

static void
TestInputEvents(void)
{
    const key_mod ctrl = { .ctrl = 1 }, alt = { .alt = 1 }, ctrl_shift = { .ctrl = 1, .shift = 1 }, ctrl_alt = { .ctrl = 1, .alt = 1 };
    key_event enter = { .key = KEY_ENTER, .mods = { .shift = 1 }, .vk = 13, .scan = 28, .unit = 13, .state = 0x10 };
    key_event letter = { .key = KEY_UNKNOWN, .mods = { .super = 1 }, .cp = 'q', .vk = 'Q' };
    input_modes win32 = { .win32 = true, .modify_other_keys = 1 };
    test_capture *c = malloc(sizeof *c);
    char buf[INPUT_BUF];
    event ev = { 0 };

    CHECK(TestKeyIs(KEY_UNKNOWN, ctrl, 0, 1, '/', STR("\x1f")));
    CHECK(TestKeyIs(KEY_UNKNOWN, ctrl, 0, 1, '2', (str){ "\0", 1 }));
    CHECK(TestKeyIs(KEY_UNKNOWN, ctrl, 0, 1, '3', STR("\x1b")));
    CHECK(TestKeyIs(KEY_UNKNOWN, ctrl, 0, 1, '8', STR("\x7f")));
    CHECK(TestKeyIs(KEY_UNKNOWN, ctrl_alt, 0, 0, 'a', STR("\x1b\x01")));
    CHECK(TestKeyIs(KEY_UNKNOWN, alt, 0, 1, 0xE7, STR("\x1b\u00e7")));
    CHECK(TestKeyIs(KEY_F3, ctrl, 1, 1, 0, STR("\x1b[13;5~")));

    CHECK(StrEq(InputKeyEvent(&enter, win32, buf), STR("\x1b[13;28;13;1;16;1_\x1b[13;28;13;0;16;1_")));
    CHECK(StrEq(InputKeyEvent(&letter, win32, buf), STR("")));
    win32.kitty = 1;
    CHECK(StrEq(InputKeyEvent(&enter, win32, buf), STR("\x1b[13;2u")));
    enter.mods.shift = 0;
    win32.kitty = 0;
    CHECK(StrEq(InputKeyEvent(&enter, win32, buf), STR("\r")));

    CHECK(InputShortcut(KEY_UNKNOWN, ctrl_shift, 'v', &ev) && ev.kind == EVENT_PASTE_REQUEST);
    CHECK(InputShortcut(KEY_INSERT, (key_mod){ .shift = 1 }, 0, &ev) && ev.kind == EVENT_PASTE_REQUEST);
    CHECK(InputShortcut(KEY_UNKNOWN, ctrl_shift, 'c', &ev) && ev.kind == EVENT_COPY_REQUEST);
    CHECK(!InputShortcut(KEY_UNKNOWN, ctrl, 'v', &ev) && !InputShortcut(KEY_UNKNOWN, alt, 'v', &ev));
#if PLATFORM_HAS_SETTINGS
    CHECK(InputShortcut(KEY_UNKNOWN, ctrl, ',', &ev) && ev.kind == EVENT_SETTINGS_OPEN);
    CHECK(!InputShortcut(KEY_UNKNOWN, ctrl_shift, ',', &ev) && !InputShortcut(KEY_UNKNOWN, alt, ',', &ev));
#endif

#if PLATFORM_HAS_TABS
    CHECK(InputTabShortcut(KEY_UNKNOWN, ctrl_shift, 't', &ev) && ev.kind == EVENT_TAB_NEW);
    CHECK(InputTabShortcut(KEY_UNKNOWN, ctrl_shift, 'w', &ev) && ev.kind == EVENT_TAB_CLOSE && ev.tab.at == -1);
    CHECK(InputTabShortcut(KEY_SPACE, ctrl_shift, 0, &ev) && ev.kind == EVENT_TAB_PICK);
    CHECK(InputTabShortcut(KEY_TAB, ctrl, 0, &ev) && ev.kind == EVENT_TAB_CYCLE && ev.tab.step == 1);
    CHECK(InputTabShortcut(KEY_TAB, ctrl_shift, 0, &ev) && ev.kind == EVENT_TAB_CYCLE && ev.tab.step == -1);
    CHECK(InputTabShortcut(KEY_UNKNOWN, ctrl_alt, '3', &ev) && ev.kind == EVENT_TAB_SELECT && ev.tab.at == 2);
    CHECK(InputTabShortcut(KEY_UNKNOWN, ctrl_alt, '9', &ev) && ev.tab.at == -1);
    CHECK(!InputTabShortcut(KEY_UNKNOWN, ctrl, 't', &ev) && !InputTabShortcut(KEY_TAB, alt, 0, &ev));
    CHECK(!InputTabShortcut(KEY_UNKNOWN, ctrl_alt, '0', &ev));
#endif

    c->len = 0;
    InputPaste(c, TestCaptureWrite, STR("a\n\nb\r\n\r\nc"), (input_modes){ 0 });
    CHECK(TestCaptureIs(c, STR("a\r\rb\r\rc")));
    free(c);
}

static bool
TestMouseIs(input_modes modes, mouse_report r, uint32_t ox, uint32_t oy, str want)
{
    char buf[INPUT_BUF];

    return StrEq(InputMouse(modes, r, ox, oy, 8, 16, buf), want);
}

static void
TestInputMouse(void)
{
    input_modes sgr = { .mouse_sgr = true, .cols = 8, .rows = 2 }, urxvt = { .mouse_urxvt = true, .cols = 8, .rows = 2 };
    input_modes legacy = { .cols = 300, .rows = 2 }, pixels = { .mouse_pixels = true, .cols = 8, .rows = 2 };
    mouse_report left = { .button = BUTTON_LEFT, .press = true };

    CHECK(TestMouseIs(sgr, (mouse_report){ .button = BUTTON_NONE, .press = true, .motion = true }, 0, 0, STR("\x1b[<35;1;1M")));
    CHECK(TestMouseIs(urxvt, left, 0, 0, STR("\x1b[32;1;1M")));
    CHECK(TestMouseIs(urxvt, (mouse_report){ .button = BUTTON_LEFT }, 0, 0, STR("\x1b[35;1;1M")));
    CHECK(TestMouseIs(sgr, (mouse_report){ .button = BUTTON_LEFT, .x = 20, .y = 20 }, 0, 0, STR("\x1b[<0;3;2m")));
    CHECK(TestMouseIs(sgr, (mouse_report){ .button = BUTTON_RIGHT, .press = true, .x = 1000, .y = 1000 }, 0, 0, STR("\x1b[<2;8;2M")));
    CHECK(TestMouseIs(sgr, (mouse_report){ .button = BUTTON_WHEEL_UP, .press = true, .mods = { .ctrl = 1, .shift = 1 } }, 0, 0,
                      STR("\x1b[<84;1;1M")));
    CHECK(TestMouseIs(sgr, (mouse_report){ .button = BUTTON_MIDDLE, .press = true, .x = 3, .y = 3, .mods = { .alt = 1 } }, 10, 10,
                      STR("\x1b[<9;1;1M")));
    CHECK(TestMouseIs(pixels, (mouse_report){ .button = BUTTON_LEFT, .press = true, .x = 15, .y = 7 }, 5, 2, STR("\x1b[<0;11;6M")));
    CHECK(TestMouseIs(pixels, (mouse_report){ .button = BUTTON_LEFT, .x = 0, .y = 0 }, 5, 2, STR("\x1b[<0;1;1m")));
    CHECK(TestMouseIs(legacy, left, 0, 0, STR("\x1b[M !!")));
    CHECK(TestMouseIs(legacy, (mouse_report){ .button = BUTTON_LEFT, .x = 16 }, 0, 0, STR("\x1b[M##!")));
    CHECK(TestMouseIs(legacy, (mouse_report){ .button = BUTTON_LEFT, .press = true, .x = 8 * 223 }, 0, 0, STR("")));
    CHECK(InputButtonOf(MOUSE_BUTTON_RIGHT) == BUTTON_RIGHT && InputButtonOf(MOUSE_BUTTON_NONE) == BUTTON_NONE);
}

static void
TestInputTextAndPaste(void)
{
    test_capture *c = malloc(sizeof *c);
    char *big = malloc(10000);
    test_term *t;
    input_modes modes;

    c->len = 0;
    InputPaste(c, TestCaptureWrite, STR("a\x1b[201~echo\n\x00\x03\t\u65e5\u672c\u8a9e\r\n"), (input_modes){ .bracket_paste = true });
    CHECK(TestCaptureIs(c, STR("\x1b[200~a[201~echo\r\t\u65e5\u672c\u8a9e\r\x1b[201~")));
    c->len = 0;
    InputPaste(c, TestCaptureWrite, STR("\n\r\x01\nx\x7f\n"), (input_modes){ 0 });
    CHECK(TestCaptureIs(c, STR("\r\rx\r")));
    c->len = 0;
    InputPaste(c, TestCaptureWrite, STR(""), (input_modes){ 0 });
    CHECK(c->len == 0);
    for (size_t i = 0; i < 10000; i++) {
        big[i] = i % 100 == 99 ? '\n' : (char)('a' + i % 26);
    }
    c->len = 0;
    c->writes = 0;
    InputPaste(c, TestCaptureWrite, (str){ big, 10000 }, (input_modes){ .bracket_paste = true });
    CHECK(c->writes == 5 && c->len == 10000 + 12 && c->bytes[6 + 99] == '\r' && c->bytes[6 + 9999] == '\r');

    c->len = 0;
    InputText(c, TestCaptureWrite, STR("aA\U0001F600"), (input_modes){ .kitty = 8 });
    CHECK(TestCaptureIs(c, STR("\x1b[97u\x1b[97;2u\x1b[128512u")));
    c->len = 0;
    InputText(c, TestCaptureWrite, STR("aA\U0001F600"), (input_modes){ 0 });
    CHECK(TestCaptureIs(c, STR("aA\U0001F600")));
    c->len = 0;
    InputText(c, TestCaptureWrite, STR("a\xff" "b"), (input_modes){ .kitty = 8 });
    CHECK(TestCaptureIs(c, STR("\x1b[97u\x1b[98u")));

    t = TestDrawTerm(10, 3, 4);
    TestDrawFeed(t, "\x1b[?1h\x1b[?2004h\x1b[?1006h\x1b[>1u");
    modes = InputModesOf(t->vt);
    CHECK(modes.app_cursor && modes.bracket_paste && modes.mouse_sgr && !modes.mouse_urxvt && modes.kitty == 1);
    CHECK(modes.cols == 10 && modes.rows == 3 && modes.modify_other_keys == VT_DEFAULT_MODIFY_OTHER_KEYS);
    TestTermDel(t);
    free(big);
    free(c);
}

static void
TestMainClicks(void)
{
    tab_mouse a = { 0 }, b = { 0 };
    sel_point p = { .col = 4, .row = 2 };

    CHECK(MainMouseClick(&a, p, 100) == SEL_CELL);
    CHECK(MainMouseClick(&a, p, 150) == SEL_WORD);
    a.dragging = true;
    a.held = MOUSE_BUTTON_LEFT;
    TabMouseReset(&a);
    CHECK(!a.dragging && a.held == MOUSE_BUTTON_NONE);
    CHECK(MainMouseClick(&b, p, 200) == SEL_CELL);
    CHECK(MainMouseClick(&a, p, 250) == SEL_CELL);
    CHECK(MainMouseClick(&a, p, 300) == SEL_WORD);
    CHECK(MainMouseClick(&a, p, 350) == SEL_LINE);
    CHECK(MainMouseClick(&a, p, 400) == SEL_CELL);
    CHECK(MainMouseClick(&a, p, 900) == SEL_CELL);
    CHECK(MainMouseClick(&a, (sel_point){ 5, 2 }, 910) == SEL_CELL);
}

static void
TestMainSizes(void)
{
    main_metrics m = { .cell_w = 8, .cell_h = 16, .pad_px = 4 };
    dimensions d = MainGridDims(648, 392, &m);
    config c;

    CHECK(d.cols == 80 && d.rows == 24 && d.px_w == 648 && d.px_h == 392);
    d = MainGridDims(3, 3, &m);
    CHECK(d.cols == 1 && d.rows == 1);
    d = MainGridDims(1u << 20, 1u << 20, &(main_metrics){ .cell_w = 1, .cell_h = 1 });
    CHECK(d.cols == UINT16_MAX && d.px_h == UINT16_MAX);
    CHECK(MainClampCell(-1, 8, 80) == 0 && MainClampCell(17, 8, 80) == 2 && MainClampCell(9999, 8, 80) == 79);
    ConfigDefault(&c);
    c.font_size = 12;
    c.pad_px = 3;
    m = MainMetricsOf(&c, 1.5f, NULL);
    CHECK(m.size_px == 24 && m.cell_w == 12 && m.cell_h == 24 && m.pad_px == 5);
    m = MainMetricsOf(&c, 0, NULL);
    CHECK(m.size_px == 16 && m.cell_w == 8 && m.cell_h == 16 && m.pad_px == 3);
}

static void
TestMainCli(void)
{
    char *argv[] = { "velocitty", "--title=a=b", "--class", "k", "--working-directory", "/w", "-e", "sh", "--title=x", NULL };
    main_cli cli = MainParseCli(9, argv);

    CHECK(!strcmp(cli.title, "a=b") && !strcmp(cli.class_name, "k") && !strcmp(cli.cwd, "/w"));
    CHECK(cli.cmd && !strcmp(cli.cmd[0], "sh") && !strcmp(cli.cmd[1], "--title=x") && !cli.cmd[2]);
    cli = MainParseCli(1, argv);
    CHECK(!strcmp(cli.title, "Velocitty") && !strcmp(cli.class_name, "velocitty") && !cli.cwd && !cli.cmd);
}

static void
TestMainMouseAt(main_app *a, event_kind kind, int32_t x, int32_t y, uint32_t time)
{
    event ev = { .kind = kind };

    ev.mouse = (mouse_input){ kind == EVENT_MOUSE_MOVE ? MOUSE_BUTTON_NONE : MOUSE_BUTTON_LEFT, x, y, { 0 }, time };
    MainDispatch(a, &ev);
}

static bool
TestSelIs(main_app *a, const char *want)
{
    test_term t = { .vt = a->tabs.shown->vt };

    return TestDrawCopyIs(&t, &a->tabs.shown->mouse.sel, want);
}

static void
TestMainApp(void)
{
    arena memory = { 0 };
    main_app *a = ArenaPush(&memory, sizeof *a);
    event ev = { .kind = EVENT_MOUSE_WHEEL };

    a->tabs.shown = ArenaPush(&memory, sizeof *a->tabs.shown);
    a->tabs.shown->vt = VtPlaceInMemory((vt_params){ 8, 2, 8 }, &memory);
    CHECK(TestFrameNew(&a->frame, 64, 32));
    a->tabs.shown->pty.fd = PLATFORM_HANDLE_INVALID;
    a->window.fb = (framebuffer){ NULL, 128, 64, 128 };
    a->metrics = (main_metrics){ .scale = 1, .size_px = 16, .cell_w = 8, .cell_h = 16, .baseline = 13 };

    MainSyncGrid(a);
    CHECK(a->tabs.shown->vt->cols == 16 && a->tabs.shown->vt->rows == 4 && a->frame.width == 128 && a->frame.height == 64);

    VtFeedText(a->tabs.shown->vt, STR("ab_cd ef"));
    TestMainMouseAt(a, EVENT_MOUSE_DOWN, 2, 2, 1000);
    TestMainMouseAt(a, EVENT_MOUSE_UP, 2, 2, 1010);
    CHECK(!a->tabs.shown->mouse.sel.on);
    TestMainMouseAt(a, EVENT_MOUSE_DOWN, 2, 2, 1100);
    TestMainMouseAt(a, EVENT_MOUSE_UP, 2, 2, 1110);
    CHECK(TestSelIs(a, "ab_cd"));
    TestMainMouseAt(a, EVENT_MOUSE_DOWN, 10, 2, 5000);
    TestMainMouseAt(a, EVENT_MOUSE_MOVE, 26, 2, 5010);
    TestMainMouseAt(a, EVENT_MOUSE_UP, 26, 2, 5020);
    CHECK(TestSelIs(a, "b_c"));

    VtFeedText(a->tabs.shown->vt, STR("\r\n1\r\n2\r\n3\r\n4\r\n5"));
    ev.wheel = (mouse_wheel){ .up = true, .steps = 1, .lines = 1 };
    MainDispatch(a, &ev);
    CHECK(VtScrollOffset(a->tabs.shown->vt) == 1);
    ev.wheel.lines = 0;
    MainDispatch(a, &ev);
    CHECK(VtScrollOffset(a->tabs.shown->vt) == 1);
    VtViewBottom(a->tabs.shown->vt);
    VtFeedText(a->tabs.shown->vt, STR("\r\n6\r\n7\r\n8"));
    ev.wheel.lines = WHEEL_PAGE;
    MainDispatch(a, &ev);
    CHECK(a->tabs.shown->vt->rows == 4 && VtScrollOffset(a->tabs.shown->vt) == 4);
    ev.wheel = (mouse_wheel){ .up = false, .steps = 1, .lines = 3 };
    MainDispatch(a, &ev);
    CHECK(VtScrollOffset(a->tabs.shown->vt) == 1);
    ev = (event){ .kind = EVENT_TEXT_INPUT, .text = "x" };
    MainDispatch(a, &ev);
    CHECK(VtScrollOffset(a->tabs.shown->vt) == 0 && !a->tabs.shown->mouse.sel.on);
    a->running = true;
    MainDispatch(a, &(event){ .kind = EVENT_QUIT });
    CHECK(!a->running);

    TestFrameDel(&a->frame);
    ArenaRelease(&memory);
}

static bool
TestTitleIs(tab *t, str title, const char *want)
{
    TabSetTitle(t, title);
    return !strcmp(t->title, want);
}

static void
TestTabs(void)
{
    static tab all[4];
    tabs t = { .count = 4 };

    for (int i = 0; i < 4; i++) {
        t.list[i] = &all[i];
    }
    t.shown = &all[1];
    CHECK(TabsIndex(&t, &all[2]) == 2 && TabsAt(&t, 3) == &all[3] && TabsAt(&t, -1) == &all[3] && !TabsAt(&t, 4));
    CHECK(TabsSurvivor(&t) == &all[1]);
    all[1].closing = true;
    CHECK(TabsSurvivor(&t) == &all[2]);
    all[2].closing = all[3].closing = true;
    CHECK(TabsSurvivor(&t) == &all[0]);
    all[0].closing = true;
    CHECK(!TabsSurvivor(&t));

    TabsMove(&t, 0, 2);
    CHECK(t.list[0] == &all[1] && t.list[1] == &all[2] && t.list[2] == &all[0] && t.list[3] == &all[3]);
    TabsMove(&t, 2, 0);
    CHECK(t.list[0] == &all[0] && t.list[1] == &all[1] && t.list[2] == &all[2]);

    CHECK(TestTitleIs(&all[0], STR("vim"), "vim") && TestTitleIs(&all[0], STR(""), ""));
    strcpy(all[0].shell.name, "Tool");
    strcpy(all[0].shell.program, "C:\\x\\Tool.EXE");
    CHECK(TestTitleIs(&all[0], STR("c:\\X\\tool.exe - ping"), "Tool - ping"));
    CHECK(TestTitleIs(&all[0], STR(""), "Tool") && TestTitleIs(&all[0], STR("vim"), "vim"));
}

#if PLATFORM_HAS_TABS
/* The strip without a window behind it: nothing to capture or draw on. */
static void
TestTabStrip(void)
{
    static tab all[3];
    tabs t = { .count = 3, .width = 1200, .scale = 1 };
    window w = { .tabs = &t };
    ui_rect r;

    for (int i = 0; i < 3; i++) {
        t.list[i] = &all[i];
    }
    t.shown = &all[0];
    CHECK(TabsHeight(&w) == 40);
    r = TabsRect(&w, (tab_part){ TAB_PART_TAB, 1 });
    CHECK(r.x0 == 248 && r.x1 == 488 && r.y0 == 8 && r.y1 == 40);
    CHECK(TabsPartEq(TabsHit(&w, 300, 20), (tab_part){ TAB_PART_TAB, 1 }));
    CHECK(TabsPartEq(TabsHit(&w, 470, 24), (tab_part){ TAB_PART_CROSS, 1 }));
    CHECK(TabsHit(&w, 745, 24).kind == TAB_PART_NEW && TabsHit(&w, 900, 24).kind == TAB_PART_GRIP);
    CHECK(TabsHit(&w, 1199, 5).kind == TAB_PART_CLOSE && TabsHit(&w, 1130, 5).kind == TAB_PART_MAXIMIZE);
    CHECK(TabsHit(&w, 1062, 5).kind == TAB_PART_MINIMIZE && TabsHit(&w, 1061, 5).kind == TAB_PART_SETTINGS);
    CHECK(TabsHit(&w, 1016, 39).kind == TAB_PART_SETTINGS && TabsHit(&w, 1015, 39).kind == TAB_PART_GRIP);
    CHECK(TabsHit(&w, 300, 40).kind == TAB_PART_NONE && TabsHit(&w, -1, 5).kind == TAB_PART_NONE);

    TabsPress(&w, 20, 20);
    TabsDrag(&w, 22);
    CHECK(t.captured && !t.dragging);
    TabsDrag(&w, 20 + 130);
    CHECK(t.dragging && t.list[0] == &all[1] && t.list[1] == &all[0] && t.shown == &all[0]);
    TabsDrag(&w, 5000);
    CHECK(t.list[2] == &all[0] && TabsRect(&w, (tab_part){ TAB_PART_TAB, 2 }).x0 == 488);
    TabsLift(&w, 5000, 20);
    CHECK(!t.captured && !t.dragging && !t.down.kind);

    TabsHold(&w, TAB_PART_CLOSE);
    CHECK(!TabsLetGo(&w, TAB_PART_MINIMIZE) && !TabsLetGo(&w, TAB_PART_CLOSE));
    TabsHold(&w, TAB_PART_CLOSE);
    CHECK(TabsLetGo(&w, TAB_PART_CLOSE) && !TabsLetGo(&w, TAB_PART_NONE));

    t.width = 300;
    CHECK(TabsRect(&w, (tab_part){ TAB_PART_TAB, 0 }).x1 > TabsRect(&w, (tab_part){ TAB_PART_TAB, 0 }).x0);
    t.count = 0;
    TabsClose(&t);
}
#endif

#if defined(_WIN32)
/* A second paste must not change the text of one that is still to come. */
static void
TestWin32Paste(void)
{
    arena memory = { 0 };
    win32_window *ww = ArenaPush(&memory, sizeof *ww);
    window w = { .native = ww };
    event ev;

    ww->owner = &w;
    Win32Push(ww, (event){ .kind = EVENT_PASTE_REQUEST });
    Win32Push(ww, (event){ .kind = EVENT_KEY_PRESS });
    for (int i = 0; i < 2; i++) {
        CHECK(PlatformWindowPollEvent(&w, &ev) && ev.kind == (i ? EVENT_KEY_PRESS : EVENT_PASTE_REQUEST));
        CHECK(StrBufSet(&w.paste, i ? STR("two") : STR("one")));
        Win32PushPaste(ww);
        CHECK(PlatformWindowPollEvent(&w, &ev) && ev.kind == EVENT_PASTE && StrEq(ev.paste, i ? STR("two") : STR("one")));
    }
    CHECK(!ww->len);
    ArenaRelease(&w.paste.memory);
    ArenaRelease(&memory);
}
#endif

#if defined(_WIN32)
static void
TestShells(void)
{
    const char *const other[] = { "C:\\x\\Tool.EXE", "-a", NULL };
    tab_shell *s = malloc(sizeof *s);

    PlatformShellAbout(NULL, s);
    CHECK(!strcmp(s->name, "Command Prompt"));
    PlatformShellAbout(other, s);
    CHECK(!strcmp(s->name, "Tool") && !strcmp(s->program, other[0]));

    /* Written as a command line, each comes back as it was. */
    for (int i = 0; i < win32_shells_len; i++) {
        config_shell *split = malloc(sizeof *split);
        config c;
        int k = 0;

        ConfigDefault(&c);
        Win32ShellCommand(&win32_shells[i], c.shell, sizeof c.shell);
        CHECK(ConfigShell(&c, split));
        while (split->argv[k] && win32_shells[i].argv[k] && !strcmp(split->argv[k], win32_shells[i].argv[k])) {
            k++;
        }
        CHECK(k && !split->argv[k] && !win32_shells[i].argv[k]);
        CHECK(Win32SettingsShell(c.shell, false) == &win32_shells[i]);
        CHECK(Win32SettingsShell(win32_shells[i].about.name, true) == &win32_shells[i]);
        free(split);
    }
    CHECK(win32_shells_len >= 2 && !PlatformShellArgv(-1) && !PlatformShellArgv(win32_shells_len));
    for (int i = 0; i < win32_shells_len; i++) {
        PlatformShellAbout(PlatformShellArgv(i), s);
        CHECK(!strcmp(s->name, win32_shells[i].about.name));
    }
    free(s);
}

static void
TestImagePaste(void)
{
    static const uint8_t magic[] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    uint32_t pixels[4] = { 0x00FF0000, 0x0000FF00, 0x000000FF, 0x00FFFFFF };
    HBITMAP bitmap = CreateBitmap(2, 2, 1, 32, pixels);
    WCHAR path[WIN32_FILE_PATH];
    str_buf text = { 0 };
    arena memory = { 0 };
    char name[1024] = "";
    uint8_t *bytes;
    size_t len = 0;

    CHECK(Win32AppendPath(&text, L"C:\\a\\b.png") && StrEq(StrBufView(&text), STR("C:\\a\\b.png")));
    CHECK(Win32AppendPath(&text, L"C:\\Ol\u00e1 1.png"));
    CHECK(StrEq(StrBufView(&text), STR("C:\\a\\b.png \"C:\\Ol\xc3\xa1 1.png\"")));
    ArenaRelease(&text.memory);

    CHECK(bitmap && Win32SaveBitmap(bitmap, path));
    CHECK(Win32Utf16To8(path, -1, name, sizeof name));
    bytes = PlatformFileRead(&memory, name, 1 << 20, &len);
    CHECK(bytes && len > 24 && !memcmp(bytes, magic, sizeof magic) && bytes[19] == 2 && bytes[23] == 2);
    ArenaRelease(&memory);
    DeleteFileW(path);
    DeleteObject(bitmap);
}
#endif

#if defined(_WIN32)
static bool
TestFileIs(const char *path, const char *want)
{
    size_t len = SIZE_MAX;
    arena memory = { 0 };
    uint8_t *bytes = PlatformFileRead(&memory, path, 1 << 20, &len);
    bool ok = bytes ? StrEq((str){ (const char *)bytes, len }, StrCstr(want)) : !len && !*want;

    ArenaRelease(&memory);
    return ok;
}

/* In a folder of its own. A file in any other place would be saved to instead,
   so whoever runs this has to have theirs out of sight. */
static void
TestConfigSave(void)
{
    static const char *const vars[] = { "XDG_CONFIG_HOME", "APPDATA", "USERPROFILE", "HOME" };
    enum { VARS = sizeof vars / sizeof *vars };
    WCHAR temp[MAX_PATH + 1], root[MAX_PATH + 64], wide[MAX_PATH + 128];
    char dir[1024], path[1200], was[VARS][SPAWN_PATH_MAX];
    bool had[VARS], alone;
    config_paths paths;
    config old, next;
    str out;

    CHECK(GetTempPathW(MAX_PATH + 1, temp));
    swprintf(root, MAX_PATH + 64, L"%lsvelocitty-test-%lu", temp, GetCurrentProcessId());
    CHECK(Win32Utf16To8(root, -1, dir, sizeof dir));
    stbsp_snprintf(path, sizeof path, "%s/" CONFIG_REL, dir);
    for (int i = 0; i < VARS; i++) {
        had[i] = PlatformEnvGet(vars[i], was[i], sizeof was[i], &out);
        PlatformEnvSet(vars[i], i ? NULL : dir);
    }
    ConfigCandidates(&paths);
    alone = paths.set[0] && !strcmp(paths.path[0], path) && !paths.set[1] && !paths.set[2] && !paths.set[3];
    CHECK(alone);
    if (!alone) {
        goto restore; /* Before it writes to a real one. */
    }

    ConfigDefault(&old);
    next = old;
    CHECK(ConfigSave(&old, &next) && !PlatformFileExists(path));
    next.pad_px = 5;
    CHECK(ConfigSave(&old, &next) && TestFileIs(path, "[general]\npad = 5\n"));
    CHECK(ConfigLoad().pad_px == 5);

    /* Only what is new is written, over what others wrote since. */
    CHECK(PlatformFileWrite(path, STR("[general]\npad = 7 # mine\n")));
    old = next;
    next.font_size = 11;
    CHECK(ConfigSave(&old, &next) && TestFileIs(path, "[general]\npad = 7 # mine\n\n[font]\nsize = 11\n"));

    CHECK(PlatformFileWrite(path, STR("")) && TestFileIs(path, ""));
    old = next;
    next.pad_px = 6;
    CHECK(ConfigSave(&old, &next) && TestFileIs(path, "[general]\npad = 6\n"));

    CHECK(PlatformFileWrite(path, STR("not a config\n")));
    CHECK(!ConfigSave(&old, &next) && TestFileIs(path, "not a config\n"));
    swprintf(wide, MAX_PATH + 128, L"%ls\\velocitty\\config.toml", root);
    CHECK(PlatformFileWrite(path, STR("")) && SetFileAttributesW(wide, FILE_ATTRIBUTE_READONLY));
    CHECK(!ConfigSave(&old, &next) && TestFileIs(path, ""));
    PlatformDiagnosticsTake();
    CHECK(!PlatformFileWrite("relative.toml", STR("x")));

    SetFileAttributesW(wide, FILE_ATTRIBUTE_NORMAL);
    CHECK(DeleteFileW(wide));
    swprintf(wide, MAX_PATH + 128, L"%ls\\velocitty", root);
    CHECK(RemoveDirectoryW(wide) && RemoveDirectoryW(root)); /* Nothing else was left in there. */
restore:
    for (int i = 0; i < VARS; i++) {
        PlatformEnvSet(vars[i], had[i] ? was[i] : NULL);
    }
}

static void
TestSettingsWindow(void)
{
    static tabs t = { .scale = 1 };
    static settings s;
    /* PlatformInit would ask for the lib folder, which is not beside the tests. */
    WNDCLASSW wc = { .lpfnWndProc = Win32WndProc, .hInstance = GetModuleHandleW(NULL), .lpszClassName = WIN32_CLASS };
    window w = { .tabs = &t };
    win32_window *ww;
    HWND hwnd;
    config c;
    event ev;

    CHECK(RegisterClassW(&wc) && !PlatformWindowOpen(&w, "test", "test", 200, 200));
    ww = w.native;

    /* The gear, let go of elsewhere and then on it, and the window's menu. */
    TabsResize(&w, 1200);
    ww->len = 0;
    TabsPress(&w, 1030, 20);
    TabsLift(&w, 900, 20);
    CHECK(!ww->len);
    TabsPress(&w, 1030, 20);
    TabsLift(&w, 1030, 20);
    CHECK(PlatformWindowPollEvent(&w, &ev) && ev.kind == EVENT_SETTINGS_OPEN);
    CHECK(GetMenuState(GetSystemMenu(ww->hwnd, FALSE), FRAME_SC_SETTINGS, MF_BYCOMMAND) != (UINT)-1);
    ww->len = 0;
    SendMessageW(ww->hwnd, WM_SYSCOMMAND, FRAME_SC_SETTINGS | 2, 0);
    CHECK(ww->len == 1 && ww->queue[ww->head].kind == EVENT_SETTINGS_OPEN);
    ww->len = 0;

    ConfigDefault(&c);
    c.font_size = 12;
    ConfigToSettings(&c, &s);
    CHECK(PlatformWindowOpenSettings(&w, &s) && !PlatformWindowOpenSettings(&w, &s));
    hwnd = ww->settings.hwnd;
    CHECK(hwnd && !IsWindowEnabled(GetDlgItem(hwnd, SETTINGS_ID_APPLY)));
    ww->len = 0;

    /* The spin steps, and numbers stay within their limits. */
    SetDlgItemTextA(hwnd, SETTINGS_ID(CONFIG_SETTING_SIZE, SETTINGS_PART_FIELD), "10,5");
    CHECK(IsWindowEnabled(GetDlgItem(hwnd, SETTINGS_ID_APPLY)));
    {
        NMUPDOWN spin = { .hdr = { .code = UDN_DELTAPOS, .idFrom = SETTINGS_ID(CONFIG_SETTING_SIZE, SETTINGS_PART_SPIN) }, .iDelta = 1 };

        SendMessageW(hwnd, WM_NOTIFY, spin.hdr.idFrom, (LPARAM)&spin);
    }
    SetDlgItemTextA(hwnd, SETTINGS_ID(CONFIG_SETTING_PAD, SETTINGS_PART_FIELD), "9999");
    SetDlgItemTextA(hwnd, SETTINGS_ID(CONFIG_SETTING_OPACITY, SETTINGS_PART_FIELD), "what");
    SetDlgItemTextW(hwnd, SETTINGS_ID(CONFIG_SETTING_FALLBACKS, SETTINGS_PART_FIELD), L"Ol\u00e1");
    SendMessageW(hwnd, WM_COMMAND, SETTINGS_ID_APPLY, 0);
    CHECK(PlatformWindowPollEvent(&w, &ev) && ev.kind == EVENT_SETTINGS_APPLY);
    CHECK(ev.settings->list[CONFIG_SETTING_SIZE].number == 11.5f && ev.settings->list[CONFIG_SETTING_PAD].number == 200);
    CHECK(ev.settings->list[CONFIG_SETTING_OPACITY].number == 100);
    CHECK(!strcmp(ev.settings->list[CONFIG_SETTING_FALLBACKS].text, "Ol\xc3\xa1"));
    CHECK(!strcmp(ev.settings->list[CONFIG_SETTING_FONT].text, "monospace") && !ev.settings->list[CONFIG_SETTING_SHELL].text[0]);
    SetDlgItemTextA(hwnd, SETTINGS_ID(CONFIG_SETTING_SHELL, SETTINGS_PART_FIELD), "Command Prompt");
    SendMessageW(hwnd, WM_COMMAND, SETTINGS_ID_APPLY, 0);
    CHECK(StrEndsWith(StrCstr(ww->settings.values.list[CONFIG_SETTING_SHELL].text), STR("\\cmd.exe")));
    CHECK(ww->settings.hwnd == hwnd && !IsWindowEnabled(GetDlgItem(hwnd, SETTINGS_ID_APPLY)));

    ww->len = 0;
    SendMessageW(hwnd, WM_COMMAND, IDCANCEL, 0);
    CHECK(!ww->settings.hwnd && !IsWindow(hwnd) && !ww->len);
    CHECK(PlatformWindowOpenSettings(&w, &s));
    hwnd = ww->settings.hwnd;
    ww->len = 0;
    SendMessageW(hwnd, WM_COMMAND, IDOK, 0);
    CHECK(!ww->settings.hwnd && ww->len == 1 && ww->queue[ww->head].kind == EVENT_SETTINGS_APPLY);
    CHECK(PlatformWindowOpenSettings(&w, &s));
    hwnd = ww->settings.hwnd;
    PlatformWindowClose(&w);
    CHECK(!IsWindow(hwnd));
    PlatformQuit();
    free(t.pixels);
    free(t.mask);
}

#endif

#if defined(__linux__)
static bool
TestDesktopOpens(const char *uri, const char *host, const char *want)
{
    char buf[64];
    str out;
    bool ok = PlatformDesktopOpenTarget(StrCstr(uri), StrCstr(host), buf, sizeof buf, &out);

    return want ? ok && StrEq(out, StrCstr(want)) : !ok;
}

static bool
TestDesktopFile(const char *target, const char *want)
{
    char buf[64];
    str out;
    bool ok = PlatformDesktopFileTarget(StrCstr(target), buf, sizeof buf, &out);

    return want ? ok && StrEq(out, StrCstr(want)) : !ok;
}

static void
TestWaylandFade(void)
{
    static const uint32_t src[] = { 0x00FFFFFF, 0xFF000000, 0x00FF8001 };
    uint32_t out[3];

    WaylandFade(out, src, 3, 128);
    CHECK(out[0] == 0x80808080 && out[1] == 0x80000000 && out[2] == 0x80804001);
    WaylandFade(out, src, 3, 0);
    CHECK(!out[0] && !out[1] && !out[2]);
    for (uint32_t a = 0; a < 256; a++) {
        bool ok = true;

        for (uint32_t c = 0; c < 256; c++) {
            uint32_t in = c * 0x010101u, want = (c * a + 127) / 255;

            WaylandFade(out, &in, 1, (uint8_t)a);
            ok = ok && out[0] == (a << 24 | want * 0x010101u);
        }
        CHECK(ok);
    }
}

static void
TestDesktop(void)
{
    str json = STR("[{\"scale\": 1.00,\"refreshRate\":60.0,\"w\":{\"id\":1},\"focused\":false},"
                   "{\"scale\": 1.50,\"refreshRate\":143.9,\"w\":{\"id\":2},\"focused\": true},{\"scale\":2}]");
    siginfo_t info;
    float v = 0;
    pid_t pid;

    CHECK(TestDesktopOpens("https://x/a?b=1", "box", "https://x/a?b=1"));
    CHECK(TestDesktopOpens("mailto:a@b?attach=/etc/passwd", "box", "mailto:a@b"));
    CHECK(TestDesktopOpens("file://box/tmp/a", "box", "file:///tmp/a"));
    CHECK(TestDesktopOpens("FILE://BOX/tmp/a", "box", "file:///tmp/a"));
    CHECK(TestDesktopOpens("file:///tmp/a", "box", NULL));
    CHECK(TestDesktopOpens("file://localhost/tmp/a", "box", NULL));
    CHECK(TestDesktopOpens("file://other/tmp/a", "box", NULL));
    CHECK(TestDesktopOpens("file://box/tmp/a", "", NULL));
    CHECK(TestDesktopOpens("javascript:alert(1)", "box", NULL));
    CHECK(TestDesktopOpens("ssh://h", "box", NULL));
    CHECK(TestDesktopOpens("-x", "box", NULL));
    CHECK(TestDesktopOpens("https://x/a b", "box", NULL));
    CHECK(TestDesktopOpens("https://x/\"", "box", NULL));
    CHECK(TestDesktopOpens("https://x/\xc3\xa9", "box", NULL));

    CHECK(TestDesktopFile("file:///tmp/a%20b.txt", "/tmp/a b.txt"));
    CHECK(TestDesktopFile("file:///tmp/a%20", "/tmp/a "));
    CHECK(TestDesktopFile("file:///tmp/dir.d/x", "/tmp/dir.d/x"));
    CHECK(TestDesktopFile("file:///home/u/x.desktop", NULL));
    CHECK(TestDesktopFile("file:///home/u/x.AppImage", NULL));
    CHECK(TestDesktopFile("file:///tmp/a%00b", NULL));
    CHECK(TestDesktopFile("file:///tmp/a%2", NULL));
    CHECK(TestDesktopFile("file:///tmp/a%zz", NULL));
    CHECK(TestDesktopFile("https://x", NULL));

    CHECK(LinuxFocusedFloat(json, STR("\"scale\":"), &v) && v == 1.5f);
    CHECK(LinuxFocusedFloat(json, STR("\"refreshRate\":"), &v) && v > 143 && v < 144);
    CHECK(!LinuxFocusedFloat(json, STR("\"nope\":"), &v));

    pid = fork();
    if (!pid) {
        _exit(0);
    }
    CHECK(pid > 0 && !waitid(P_PID, (id_t)pid, &info, WEXITED | WNOWAIT));
    linux_notify[0] = pid;
    PlatformDesktopReapNotifications();
    CHECK(!linux_notify[0] && waitpid(pid, NULL, WNOHANG) < 0);

    PlatformDesktopInstallReloadSignal();
    CHECK(!PlatformDesktopTakeReloadSignal());
    raise(SIGUSR1);
    CHECK(PlatformDesktopTakeReloadSignal() && !PlatformDesktopTakeReloadSignal());
}
#endif

int
main(void)
{
    TestUnicodeWidths();
    TestUnicodeTableWidths();
    TestUnicodeGraphemeClasses();
    TestUnicodeGraphemeBreakTest();
    TestUnicodeUtf8();
    TestUnicodeScans();
    TestUnicodeTables();
    TestSimdUtf8Random();
    TestSimdUtf8Flips();
    TestSimdScanRandom();
    TestCsiLimits();
    TestCsiParse();
    TestCsiHelpers();
    TestGridWrap();
    TestGridReflow();
    TestGridKeepTopOnGrow();
    TestGridCells();
    TestGridStyles();
    TestGridClusters();
    TestGridSchemes();
    TestPreparser();
    TestPreparserBounded();
    TestRingBasics();
    TestRingMapped();
    TestRingPruning();
    TestRingCsiCache();
    TestRingStreams();
    TestRingReads();
    TestRingPressure();
    TestStr();
    TestBase64();
    TestFormat();
    TestSixel();
    TestSixelResize();
    TestKittyParse();
    TestKittyDecode();
    TestKittyTooLarge();
    TestKittyMemoryFailures();
    TestKittyLazy();
    TestKittyAsync();
    TestKittyPlacements();
    TestKittyCache();
    TestKittyDelete();
    TestKittyReplies();
    TestKittyDonor();
#if defined(_WIN32)
    TestKittyFiles();
#endif
    TestVtSgr();
    TestVtScreens();
    TestVtTabs();
    TestVtDeccraOverlap();
    TestVtHost();
    TestVtColors();
    TestVtReflow();
    TestVtImages();
    TestVtPlaceholders();
    TestVtLargeKitty();
    TestVtPrintPaths();
    TestVtRandomText();
    TestVtStyleCompaction();
    TestVtExtents();
    TestVtPruning();
    TestVtDeadLines();
    TestVtClusters();
    TestVtBreakTestCells();
    TestVtClusterCompaction();
    TestArena();
    TestArenaLimits();
    TestVtTitles();
    TestVtCopies();
    TestTabMemory();
    TestGridResizeText();
    TestGridMemory();
#if !defined(_WIN32)
    TestFatal();
    TestLinuxPaste();
#endif
    TestHashMap();
    TestNum();
    TestColorMix();
    TestGlyphCache();
    TestGlyphAtlas();
    TestFontJunk();
    TestFontSbix();
    TestFontSbixContours();
    TestFontCollections();
    TestFontColr();
    TestFontType();
    TestFontTypeSystem();
#if defined(_WIN32)
    TestFontCollectionMember();
    TestImagePaste();
    TestWin32Paste();
    TestShells();
    TestConfigSave();
    TestSettingsWindow();
#endif
    TestFontSource();
    TestDiagnostics();
    TestStrParseFloat();
    TestConfig();
    TestConfigEdit();
    TestConfigShell();
    TestDrawBox();
    TestDrawSelect();
    TestDrawLinks();
    TestDrawFrameMemory();
    TestDrawPresent();
    TestDrawImageAnchors();
    TestDrawIncremental();
    TestDrawPartial(NULL);
    TestDrawPlaceholders();
    TestDrawText();
    TestDrawFonts();
    TestInputKeys();
    TestInputEvents();
    TestInputMouse();
    TestInputTextAndPaste();
    TestMainClicks();
    TestMainSizes();
    TestMainCli();
    TestMainApp();
    TestTabs();
#if PLATFORM_HAS_TABS
    TestTabStrip();
#endif
#if defined(__linux__)
    TestDesktop();
    TestWaylandFade();
#endif
    CHECK(!TestArenasOpen());
    printf("%d passed, %d failed\n", test_passed, test_failed);
    return test_failed != 0;
}
