#pragma once
/*
CSI is probably the most common escape sequence
across any workload. It controls things like color,
style and cursor position.  
*/
#include "platform.h"

#define CSI_MAX_PARAMS      32
#define CSI_PARAM_SLOTS     (CSI_MAX_PARAMS + 1)
#define CSI_MAX_SUBS        128
#define CSI_MAX_PARAM_SUBS  8
#define CSI_PRIVATES2(a, b) ((uint32_t)(a) | (uint32_t)(b) << 8)

struct vt_state;

typedef enum {
    CSI_CHAR_INVALID,
    CSI_CHAR_DIGIT,
    CSI_CHAR_SEMI,
    CSI_CHAR_COLON,
    CSI_CHAR_COLLECT,
    CSI_CHAR_FINAL,
} csi_char;

typedef struct {
    uint32_t value;
    uint8_t  sub_off;
    uint8_t  sub_len;
} csi_param;

typedef struct {
    uint32_t         private_bytes;
    uint8_t          final;
    const csi_param *params;
    size_t           params_len;
    const uint32_t  *subs;
    size_t           subs_len;
} csi_seq;

typedef struct {
    csi_param params[CSI_PARAM_SLOTS];
    uint32_t  subs[CSI_MAX_SUBS];
} csi_bufs;

typedef struct {
    uint16_t top;
    uint16_t bottom;
} csi_region;

typedef struct {
    uint32_t len;
    csi_seq  seq;
} csi_scanned;

static uint32_t CsiSeqValue(const csi_seq *s, size_t i);
static const uint32_t *CsiSeqSubs(const csi_seq *s, csi_param p, size_t *len);
static bool CsiRegionOf(uint16_t top, uint16_t bottom, uint16_t rows, csi_region *out);
static bool CsiRegionFull(csi_region r, uint16_t rows);
static uint32_t CsiParam(const csi_param *params, size_t len, size_t idx, uint32_t def);
static uint16_t CsiSat16(uint32_t v);
static uint32_t CsiPrivates(const char *chars);
static csi_scanned CsiScanTo(str rest, csi_param *params, uint32_t *subs);
static csi_scanned CsiScan(str rest, csi_bufs *bufs);
static csi_seq CsiParse(str seq, csi_bufs *bufs);
static void CsiApply(const csi_seq *s, struct vt_state *vt);
