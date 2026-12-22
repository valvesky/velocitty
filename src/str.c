#include "str.h"

#include <limits.h>
#include <stdlib.h>
#include <string.h>

static inline __attribute__((always_inline)) str
Str(const char *ptr, size_t len)
{
    return (str){ ptr, len };
}

static inline str
StrCstr(const char *s)
{
    return (str){ s, strlen(s) };
}

static inline __attribute__((always_inline)) str
StrSlice(str s, size_t start, size_t end)
{
    end = end < s.len ? end : s.len;
    start = start < end ? start : end;
    return (str){ s.ptr + start, end - start };
}

static inline __attribute__((always_inline)) str
StrDrop(str s, size_t n)
{
    n = n < s.len ? n : s.len;
    return (str){ s.ptr + n, s.len - n };
}

static inline __attribute__((always_inline)) str
StrTake(str s, size_t n)
{
    return (str){ s.ptr, n < s.len ? n : s.len };
}

static inline __attribute__((always_inline)) str
StrDropLast(str s, size_t n)
{
    return (str){ s.ptr, n < s.len ? s.len - n : 0 };
}

static inline bool
StrEq(str a, str b)
{
    return a.len == b.len && (!a.len || !memcmp(a.ptr, b.ptr, a.len));
}

static inline char
StrLower(char c)
{
    return c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
}

static bool
StrEqNoCase(str a, str b)
{
    if (a.len != b.len) {
        return false;
    }
    for (size_t i = 0; i < a.len; i++) {
        if (StrLower(a.ptr[i]) != StrLower(b.ptr[i])) {
            return false;
        }
    }
    return true;
}

static inline bool
StrStartsWith(str s, str prefix)
{
    return s.len >= prefix.len && (!prefix.len || !memcmp(s.ptr, prefix.ptr, prefix.len));
}

static inline bool
StrEndsWith(str s, str suffix)
{
    return s.len >= suffix.len && (!suffix.len || !memcmp(s.ptr + s.len - suffix.len, suffix.ptr, suffix.len));
}

static inline size_t
StrFind(str s, char c)
{
    const char *p = s.len ? memchr(s.ptr, c, s.len) : NULL;

    return p ? (size_t)(p - s.ptr) : STR_NPOS;
}

static size_t
StrFindLast(str s, char c)
{
    for (size_t i = s.len; i > 0; i--) {
        if (s.ptr[i - 1] == c) {
            return i - 1;
        }
    }
    return STR_NPOS;
}

static size_t
StrFindAny(str s, str set)
{
    for (size_t i = 0; i < s.len; i++) {
        if (memchr(set.ptr, s.ptr[i], set.len)) {
            return i;
        }
    }
    return STR_NPOS;
}

static size_t
StrFindStr(str s, str needle)
{
    size_t at = 0;

    if (!needle.len) {
        return 0;
    }
    while (at + needle.len <= s.len) {
        const char *p = memchr(s.ptr + at, needle.ptr[0], s.len - at - needle.len + 1);

        if (!p) {
            break;
        }
        at = (size_t)(p - s.ptr);
        if (!memcmp(p + 1, needle.ptr + 1, needle.len - 1)) {
            return at;
        }
        at++;
    }
    return STR_NPOS;
}

static inline bool
StrContains(str s, char c)
{
    return StrFind(s, c) != STR_NPOS;
}

static str
StrTrimLeftSet(str s, str set)
{
    while (s.len && memchr(set.ptr, s.ptr[0], set.len)) {
        s.ptr++;
        s.len--;
    }
    return s;
}

static str
StrTrimRightSet(str s, str set)
{
    while (s.len && memchr(set.ptr, s.ptr[s.len - 1], set.len)) {
        s.len--;
    }
    return s;
}

static str
StrTrimSet(str s, str set)
{
    return StrTrimRightSet(StrTrimLeftSet(s, set), set);
}

static str
StrTrimLeft(str s)
{
    return StrTrimLeftSet(s, STR(STR_SPACE));
}

static str
StrTrimRight(str s)
{
    return StrTrimRightSet(s, STR(STR_SPACE));
}

static str
StrTrim(str s)
{
    return StrTrimSet(s, STR(STR_SPACE));
}

static str
StrChop(str *s, char delim)
{
    size_t at = StrFind(*s, delim);
    str piece;

    if (at == STR_NPOS) {
        piece = *s;
        *s = (str){ s->ptr + s->len, 0 };
        return piece;
    }
    piece = (str){ s->ptr, at };
    *s = (str){ s->ptr + at + 1, s->len - at - 1 };
    return piece;
}

static bool
StrSplit(str *rest, char delim, str *piece)
{
    size_t at;

    if (!rest->ptr) {
        return false;
    }
    at = StrFind(*rest, delim);
    if (at == STR_NPOS) {
        *piece = *rest;
        *rest = (str){ NULL, 0 };
        return true;
    }
    *piece = (str){ rest->ptr, at };
    *rest = (str){ rest->ptr + at + 1, rest->len - at - 1 };
    return true;
}

static inline bool
StrCut(str s, char delim, str *before, str *after)
{
    size_t at = StrFind(s, delim);

    if (at == STR_NPOS) {
        *before = s;
        *after = (str){ s.ptr + s.len, 0 };
        return false;
    }
    *before = (str){ s.ptr, at };
    *after = (str){ s.ptr + at + 1, s.len - at - 1 };
    return true;
}

static bool
StrCutLast(str s, char delim, str *before, str *after)
{
    size_t at = StrFindLast(s, delim);

    if (at == STR_NPOS) {
        *before = s;
        *after = (str){ s.ptr + s.len, 0 };
        return false;
    }
    *before = (str){ s.ptr, at };
    *after = (str){ s.ptr + at + 1, s.len - at - 1 };
    return true;
}

static inline int
StrDigit(char c, unsigned base)
{
    int d;

    if (c >= '0' && c <= '9') {
        d = c - '0';
    } else if (c >= 'a' && c <= 'z') {
        d = c - 'a' + 10;
    } else if (c >= 'A' && c <= 'Z') {
        d = c - 'A' + 10;
    } else {
        return -1;
    }
    return d < (int)base ? d : -1;
}

static bool
StrParseInt(str s, unsigned base, uint64_t max, uint64_t *out)
{
    bool neg = false;
    uint64_t v = 0;

    if (s.len && (s.ptr[0] == '+' || s.ptr[0] == '-')) {
        neg = s.ptr[0] == '-';
        s = StrDrop(s, 1);
    }
    if (!s.len) {
        return false;
    }
    for (size_t i = 0; i < s.len; i++) {
        int d;

        if (s.ptr[i] == '_') {
            if (i == 0 || i == s.len - 1) {
                return false;
            }
            continue;
        }
        d = StrDigit(s.ptr[i], base);
        if (d < 0) {
            return false;
        }
        if (neg) {
            if (d) {
                return false;
            }
            continue;
        }
        if (v > (max - (uint64_t)d) / base) {
            return false;
        }
        v = v * base + (uint64_t)d;
    }
    *out = v;
    return true;
}

static bool
StrParseDigits(str s, uint64_t max, uint64_t *out)
{
    uint64_t v = 0;

    if (!s.len) {
        return false;
    }
    for (size_t i = 0; i < s.len; i++) {
        unsigned d = (unsigned)(uint8_t)s.ptr[i] - '0';

        if (d > 9 || v > (max - d) / 10) {
            return false;
        }
        v = v * 10 + d;
    }
    *out = v;
    return true;
}

static bool
StrParseFloat(str s, float *out)
{
    char buf[128], *end;
    size_t n = 0;
    bool hex = s.len > 2 && s.ptr[s.ptr[0] == '+' || s.ptr[0] == '-'] == '0' &&
               (s.ptr[(s.ptr[0] == '+' || s.ptr[0] == '-') + 1] | 0x20) == 'x';
    float v;

    if (!s.len || s.len >= sizeof buf) {
        return false;
    }
    for (size_t i = 0; i < s.len; i++) {
        if (s.ptr[i] == '_') {
            if (!i || i + 1 == s.len || StrDigit(s.ptr[i - 1], hex ? 16 : 10) < 0 || StrDigit(s.ptr[i + 1], hex ? 16 : 10) < 0) {
                return false;
            }
            continue;
        }
        if ((unsigned char)s.ptr[i] <= ' ') {
            return false;
        }
        buf[n++] = s.ptr[i];
    }
    buf[n] = 0;
    v = strtof(buf, &end);
    if (end != buf + n) {
        return false;
    }
    *out = v;
    return true;
}

static inline uint64_t
StrHash(str s)
{
    uint64_t h = 0xcbf29ce484222325ull;

    for (size_t i = 0; i < s.len; i++) {
        h = (h ^ (uint8_t)s.ptr[i]) * 1099511628211ull;
    }
    return h;
}

static bool
StrToCstr(str s, char *buf, size_t cap)
{
    if (s.len >= cap || (s.len && memchr(s.ptr, 0, s.len))) {
        return false;
    }
    if (s.len) {
        memcpy(buf, s.ptr, s.len);
    }
    buf[s.len] = 0;
    return true;
}

static char *
StrDup(str s)
{
    char *p = malloc(s.len + 1);

    if (!p) {
        return NULL;
    }
    if (s.len) {
        memcpy(p, s.ptr, s.len);
    }
    p[s.len] = 0;
    return p;
}

static void
StrBufFree(str_buf *b)
{
    free(b->ptr);
    *b = (str_buf){ 0 };
}

static inline void
StrBufClear(str_buf *b)
{
    b->len = 0;
}

static __attribute__((noinline)) bool
StrBufGrow(str_buf *b, size_t need)
{
    size_t cap = b->cap ? b->cap : 64;
    char *p;

    while (cap < need) {
        if (cap > SIZE_MAX / 2) {
            return false;
        }
        cap *= 2;
    }
    p = realloc(b->ptr, cap);
    if (!p) {
        return false;
    }
    b->ptr = p;
    b->cap = cap;
    return true;
}

static inline bool
StrBufReserve(str_buf *b, size_t extra)
{
    if (extra > SIZE_MAX - b->len) {
        return false;
    }
    return b->len + extra <= b->cap || StrBufGrow(b, b->len + extra);
}

static inline char *
StrBufExtend(str_buf *b, size_t n)
{
    static char empty[1];
    char *at;

    if (!StrBufReserve(b, n)) {
        return NULL;
    }
    at = b->ptr ? b->ptr + b->len : empty;
    b->len += n;
    return at;
}

static inline bool
StrBufAppend(str_buf *b, str s)
{
    if (!StrBufReserve(b, s.len)) {
        return false;
    }
    if (s.len) {
        memcpy(b->ptr + b->len, s.ptr, s.len);
        b->len += s.len;
    }
    return true;
}

static inline bool
StrBufAppendByte(str_buf *b, char c)
{
    char *at = StrBufExtend(b, 1);

    if (!at) {
        return false;
    }
    *at = c;
    return true;
}

static bool
StrBufAppendFmtV(str_buf *b, const char *fmt, va_list ap)
{
    va_list again;
    size_t left = b->ptr ? b->cap - b->len : 0;
    int room = left < INT_MAX ? (int)left : INT_MAX;
    int n;

    va_copy(again, ap);
    /* With no room but a buffer, it would put the terminator before it. */
    n = stbsp_vsnprintf(room ? b->ptr + b->len : NULL, room, fmt, ap);
    if (n < 0) {
        va_end(again);
        return false;
    }
    if (n >= room) {
        if (!StrBufReserve(b, (size_t)n + 1)) {
            va_end(again);
            return false;
        }
        stbsp_vsnprintf(b->ptr + b->len, n + 1, fmt, again);
    }
    va_end(again);
    b->len += (size_t)n;
    return true;
}

static bool
StrBufAppendFmt(str_buf *b, const char *fmt, ...)
{
    va_list ap;
    bool ok;

    va_start(ap, fmt);
    ok = StrBufAppendFmtV(b, fmt, ap);
    va_end(ap);
    return ok;
}

static bool
StrBufSet(str_buf *b, str s)
{
    b->len = 0;
    return StrBufAppend(b, s);
}

static bool
StrBufAdopt(str_buf *b, char *ptr, size_t len)
{
    if (!ptr) {
        return false;
    }
    free(b->ptr);
    *b = (str_buf){ ptr, len, len };
    return true;
}

static inline str
StrBufView(const str_buf *b)
{
    return (str){ b->ptr ? b->ptr : "", b->len };
}
