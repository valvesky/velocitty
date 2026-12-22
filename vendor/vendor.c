#define WUFFS_IMPLEMENTATION
#include "wuffs/wuffs.h"

/* stb_sprintf writes digits in pairs and copies them in fours. */
#pragma GCC optimize("no-strict-aliasing")
#define STB_SPRINTF_IMPLEMENTATION
#include "stb/stb_sprintf.h"
