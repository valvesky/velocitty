#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <stb_sprintf.h>

#include "allocators.h"

#define STR(literal)        ((str){ (literal), sizeof(literal) - 1 })
#define STR_NPOS            SIZE_MAX
#define STR_SPACE           " \t\r\n"

typedef struct {
    const char *ptr;
    size_t      len;
} str;

/* Text that grows, at the base of its memory. */
typedef struct {
    arena  memory;
    size_t len;
} str_buf;

static str Str(const char *ptr, size_t len);
static str StrCstr(const char *s);
static str StrSlice(str s, size_t start, size_t end);
static str StrDrop(str s, size_t n);
static str StrTake(str s, size_t n);
/* The same, but not half a character at the end. */
static str StrTakeUtf8(str s, size_t n);
static str StrDropLast(str s, size_t n);
static bool StrEq(str a, str b);
static bool StrEqNoCase(str a, str b);
static bool StrStartsWith(str s, str prefix);
static bool StrEndsWith(str s, str suffix);
static size_t StrFind(str s, char c);
static size_t StrFindLast(str s, char c);
static size_t StrFindAny(str s, str set);
static size_t StrFindStr(str s, str needle);
static bool StrContains(str s, char c);
static str StrTrimLeftSet(str s, str set);
static str StrTrimRightSet(str s, str set);
static str StrTrimSet(str s, str set);
static str StrTrimLeft(str s);
static str StrTrimRight(str s);
static str StrTrim(str s);
static str StrChop(str *s, char delim);
static bool StrSplit(str *rest, char delim, str *piece);
static bool StrCut(str s, char delim, str *before, str *after);
static bool StrCutLast(str s, char delim, str *before, str *after);
static int StrDigit(char c, unsigned base);
static bool StrParseInt(str s, unsigned base, uint64_t max, uint64_t *out);
static bool StrParseDigits(str s, uint64_t max, uint64_t *out);
static bool StrParseFloat(str s, float *out);
static uint64_t StrHash(str s);
static bool StrToCstr(str s, char *buf, size_t cap);

static void StrBufClear(str_buf *b);
static bool StrBufReserve(str_buf *b, size_t extra);
static char *StrBufExtend(str_buf *b, size_t n);
static bool StrBufAppend(str_buf *b, str s);
static bool StrBufAppendByte(str_buf *b, char c);
static bool StrBufAppendFmt(str_buf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static bool StrBufAppendFmtV(str_buf *b, const char *fmt, va_list ap);
static bool StrBufSet(str_buf *b, str s);

static str StrBufView(const str_buf *b);