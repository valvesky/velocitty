#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct {
    uint32_t lo;
    uint32_t hi;
} range;

static const range unicode_wide[] = {
    { 0x1100, 0x115F },   { 0x2329, 0x232A },   { 0x2E80, 0x303E },   { 0x3040, 0xA4CF },
    { 0xAC00, 0xD7A3 },   { 0xF900, 0xFAFF },   { 0xFE10, 0xFE19 },   { 0xFE30, 0xFE6F },
    { 0xFF00, 0xFF60 },   { 0xFFE0, 0xFFE6 },   { 0x1AFF0, 0x1B122 }, { 0x1B130, 0x1B152 },
    { 0x1B164, 0x1B167 }, { 0x1B170, 0x1B2FF }, { 0x20000, 0x2FFFD }, { 0x30000, 0x3FFFD },
};
static const range unicode_emoji[] = {
    { 0x231A, 0x231B },   { 0x23E9, 0x23EC },   { 0x23F0, 0x23F0 },   { 0x23F3, 0x23F3 },
    { 0x25FD, 0x25FE },   { 0x2614, 0x2615 },   { 0x2648, 0x2653 },   { 0x267F, 0x267F },
    { 0x2693, 0x2693 },   { 0x26A1, 0x26A1 },   { 0x26AA, 0x26AB },   { 0x26BD, 0x26BE },
    { 0x26C4, 0x26C5 },   { 0x26CE, 0x26CE },   { 0x26D4, 0x26D4 },   { 0x26EA, 0x26EA },
    { 0x26F2, 0x26F3 },   { 0x26F5, 0x26F5 },   { 0x26FA, 0x26FA },   { 0x26FD, 0x26FD },
    { 0x2705, 0x2705 },   { 0x270A, 0x270B },   { 0x2728, 0x2728 },   { 0x274C, 0x274C },
    { 0x274E, 0x274E },   { 0x2753, 0x2755 },   { 0x2757, 0x2757 },   { 0x2795, 0x2797 },
    { 0x27B0, 0x27B0 },   { 0x27BF, 0x27BF },   { 0x2B1B, 0x2B1C },   { 0x2B50, 0x2B50 },
    { 0x2B55, 0x2B55 },   { 0x1F004, 0x1F004 }, { 0x1F0CF, 0x1F0CF }, { 0x1F18E, 0x1F18E },
    { 0x1F191, 0x1F19A }, { 0x1F1E6, 0x1F1FF }, { 0x1F201, 0x1F201 }, { 0x1F21A, 0x1F21A },
    { 0x1F22F, 0x1F22F }, { 0x1F232, 0x1F236 }, { 0x1F238, 0x1F23A }, { 0x1F250, 0x1F251 },
    { 0x1F300, 0x1F64F }, { 0x1F680, 0x1F6FF }, { 0x1F7E0, 0x1F7EB }, { 0x1F7F0, 0x1F7F0 },
    { 0x1F900, 0x1F9FF }, { 0x1FA70, 0x1FAFF },
};

#define WIDE_BIT  1
#define EMOJI_BIT 2
#define COUNT(a)  (sizeof(a) / sizeof *(a))

static void
PrintRanges(const char *name, const range *r, size_t n)
{
    printf("static const unicode_range %s[] = {\n", name);
    for (size_t i = 0; i < n; i++) {
        printf("%s{ 0x%X, 0x%X },%s", i % 4 ? " " : "    ", r[i].lo, r[i].hi, i % 4 == 3 || i == n - 1 ? "\n" : "");
    }
    printf("};\n\n");
}

static void
PrintBytes(const char *type, const char *name, const uint8_t *b, size_t n)
{
    printf("static const %s %s[%zu] = {\n", type, name, n);
    for (size_t i = 0; i < n; i++) {
        printf("%s%u,%s", i % 32 ? " " : "    ", b[i], i % 32 == 31 || i == n - 1 ? "\n" : "");
    }
    printf("};\n\n");
}

static void
Plane1(const char *name, const range *a, size_t na, const range *b, size_t nb)
{
    static uint8_t bits[256][32];
    uint8_t pages[256] = { 0 };
    uint8_t next = 1;
    char label[64];

    memset(bits, 0, sizeof bits);
    for (int list = 0; list < 2; list++) {
        const range *r = list ? b : a;
        size_t n = list ? nb : na;

        for (size_t i = 0; i < n; i++) {
            uint32_t lo = r[i].lo < 0x10000 ? 0x10000 : r[i].lo;
            uint32_t hi = r[i].hi > 0x1FFFF ? 0x1FFFF : r[i].hi;

            for (uint32_t cp = lo; cp <= hi; cp++) {
                uint8_t page = (uint8_t)(cp >> 8);

                if (!pages[page]) {
                    pages[page] = next++;
                }
                bits[pages[page] - 1][(cp & 0xFF) >> 3] |= (uint8_t)(1u << (cp & 7));
            }
        }
    }
    snprintf(label, sizeof label, "%s_pages", name);
    PrintBytes("uint8_t", label, pages, 256);
    snprintf(label, sizeof label, "%s_bits", name);
    PrintBytes("uint8_t", label, bits[0], (size_t)(next - 1) * 32);
}

int
main(void)
{
    static uint8_t bmp[0x10000];

    for (size_t i = 0; i < COUNT(unicode_wide); i++) {
        for (uint32_t cp = unicode_wide[i].lo; cp <= unicode_wide[i].hi && cp < 0x10000; cp++) {
            bmp[cp] |= WIDE_BIT;
        }
    }
    for (size_t i = 0; i < COUNT(unicode_emoji); i++) {
        for (uint32_t cp = unicode_emoji[i].lo; cp <= unicode_emoji[i].hi && cp < 0x10000; cp++) {
            bmp[cp] |= EMOJI_BIT;
        }
    }
    printf("#define UNICODE_WIDE_BIT  %d\n#define UNICODE_EMOJI_BIT %d\n\n", WIDE_BIT, EMOJI_BIT);
    PrintRanges("unicode_wide", unicode_wide, COUNT(unicode_wide));
    PrintRanges("unicode_emoji", unicode_emoji, COUNT(unicode_emoji));
    PrintBytes("uint8_t", "unicode_bmp", bmp, sizeof bmp);
    Plane1("unicode_cell", unicode_emoji, COUNT(unicode_emoji), unicode_wide, COUNT(unicode_wide));
    Plane1("unicode_emoji1", unicode_emoji, COUNT(unicode_emoji), NULL, 0);
    return 0;
}
