/*
 * record.c - Measurement record formats and CRC (plain C, no Arduino calls). See record.h.
 * The same file is compiled on a PC for the unit tests in test_pc/.
 */
#include <stdio.h>
#include <string.h>
#include "record.h"

/* text used in the files for each alarm cause (index = CAUSE_ number) */
static const char *cause_names[CAUSE_COUNT] = { "none", "BPM_LOW", "BPM_HIGH", "PNN50_LOW" };

/* ------------------------------------------------------------------------ */
/* CRC-16/CCITT-FALSE: polynomial 0x1021, initial value 0xFFFF, no reflection */
/* ------------------------------------------------------------------------ */
/* bit-by-bit CRC: for each byte, shift 8 times and XOR in the polynomial when the top bit is 1 */
uint16_t crc16_update(uint16_t crc, const void *data, size_t len)
{
    const uint8_t *p = (const uint8_t *)data;
    uint8_t bit;
    while (len--) {
        crc ^= (uint16_t)((uint16_t)*p++ << 8);
        for (bit = 0; bit < 8u; bit++)
            crc = (crc & 0x8000u) ? (uint16_t)((crc << 1) ^ 0x1021u) : (uint16_t)(crc << 1);
    }
    return crc;
}

uint16_t crc16(const void *data, size_t len) { return crc16_update(0xFFFFu, data, len); }

/* number -> text for the alarm cause; unknown numbers give "none" */
const char *record_cause_name(uint8_t cause)
{
    return (cause < CAUSE_COUNT) ? cause_names[cause] : "none";
}

/* number -> text for a format setting */
const char *record_format_name(uint8_t fmt)
{
    switch (fmt) {
    case FMT_JSON: return "JSON";
    case FMT_BOTH: return "BOTH";
    case FMT_TEXT: return "TEXT";
    default:       return "CSV";
    }
}

/* ------------------------------------------------------------------------ */
/* Writing                                                                  */
/* ------------------------------------------------------------------------ */
/* snprintf result -> length, or 0 if the text did not fit in the buffer */
static size_t fit(int n, size_t size) { return (n > 0 && (size_t)n < size) ? (size_t)n : 0u; }

/*
 * The record as CSV without the CRC. This exact text is what the CRC is worked
 * out over, for both the CSV and JSON formats.
 */
size_t record_canonical(const record_t *r, char *out, size_t size)
{
    int n = snprintf(out, size, "%lu,%s,%s,%u,%u.%u,%u,%u.%u,%u,%u,%s,%u",
                     (unsigned long)r->seq, r->time, r->device, (unsigned)r->session,
                     (unsigned)(r->bpm_x10 / 10u), (unsigned)(r->bpm_x10 % 10u),
                     (unsigned)r->bpm_ok,
                     (unsigned)(r->pnn50_x10 / 10u), (unsigned)(r->pnn50_x10 % 10u),
                     (unsigned)r->pnn50_ok, (unsigned)r->alarm,
                     record_cause_name(r->cause), (unsigned)r->clock_ok);
    return fit(n, size);
}

/* CRC of the record (builds the canonical text first) */
uint16_t record_crc(const record_t *r)
{
    char buf[RECORD_LINE_MAX];
    size_t n = record_canonical(r, buf, sizeof buf);
    return crc16(buf, n);
}

/* CSV line = canonical text + "," + CRC in 4 hex digits */
size_t record_to_csv(const record_t *r, char *out, size_t size)
{
    size_t n = record_canonical(r, out, size);
    if (n == 0u) return 0u;
    return n + fit(snprintf(out + n, size - n, ",%04X", (unsigned)crc16(out, n)), size - n);
}

/* JSON line with the same fields and the same CRC as the CSV line */
size_t record_to_json(const record_t *r, char *out, size_t size)
{
    int n = snprintf(out, size,
        "{\"seq\":%lu,\"time\":\"%s\",\"device\":\"%s\",\"session\":%u,"
        "\"bpm\":%u.%u,\"bpm_ok\":%u,\"pnn50\":%u.%u,\"pnn50_ok\":%u,"
        "\"alarm\":%u,\"cause\":\"%s\",\"clock_ok\":%u,\"crc\":\"%04X\"}",
        (unsigned long)r->seq, r->time, r->device, (unsigned)r->session,
        (unsigned)(r->bpm_x10 / 10u), (unsigned)(r->bpm_x10 % 10u), (unsigned)r->bpm_ok,
        (unsigned)(r->pnn50_x10 / 10u), (unsigned)(r->pnn50_x10 % 10u),
        (unsigned)r->pnn50_ok, (unsigned)r->alarm, record_cause_name(r->cause),
        (unsigned)r->clock_ok, (unsigned)record_crc(r));
    return fit(n, size);
}

/* Readable line with fixed-width columns, e.g.
 *   #   12  14:03:22   BPM  72.3   pNN50 23.5 %   OK                 | CMK-1A2B3C4D S3 crc EB89
 *   #   13  14:03:23   BPM  --.-   pNN50 --.- %   NO VALID PULSE     | CMK-1A2B3C4D S3 crc 1C2D
 * Invalid values are shown as --.- instead of 0.0, so nobody mistakes them for readings. */
size_t record_to_readable(const record_t *r, char *out, size_t size)
{
    char bpm[8], pnn[8], state[24];
    const char *hms = (strlen(r->time) >= 19u) ? r->time + 11 : r->time;   /* HH:MM:SS */
    int n;

    if (r->bpm_ok) snprintf(bpm, sizeof bpm, "%3u.%u", (unsigned)(r->bpm_x10 / 10u),
                            (unsigned)(r->bpm_x10 % 10u));
    else           strcpy(bpm, " --.-");
    if (r->pnn50_ok) snprintf(pnn, sizeof pnn, "%3u.%u", (unsigned)(r->pnn50_x10 / 10u),
                              (unsigned)(r->pnn50_x10 % 10u));
    else             strcpy(pnn, " --.-");

    /* state column: alarm, silenced alarm, no pulse, waiting for pNN50 or OK */
    if (r->alarm)              snprintf(state, sizeof state, "ALARM %s", record_cause_name(r->cause));
    else if (r->cause)         snprintf(state, sizeof state, "silenced %s", record_cause_name(r->cause));
    else if (!r->bpm_ok)       strcpy(state, "NO VALID PULSE");
    else if (!r->pnn50_ok)     strcpy(state, "OK (pNN50 pending)");
    else                       strcpy(state, "OK");

    n = snprintf(out, size, "#%5lu  %s%s  BPM %s   pNN50 %s %%   %-18s | %s S%u crc %04X",
                 (unsigned long)r->seq, hms, r->clock_ok ? " " : "?", bpm, pnn, state,
                 r->device, (unsigned)r->session, (unsigned)record_crc(r));
    return fit(n, size);
}

/* pick the right writer for the OUTPUT setting */
size_t record_to_text(const record_t *r, uint8_t fmt, char *out, size_t size)
{
    if (fmt == FMT_JSON) return record_to_json(r, out, size);
    if (fmt == FMT_TEXT) return record_to_readable(r, out, size);
    return record_to_csv(r, out, size);
}

/* ------------------------------------------------------------------------ */
/* Reading back                                                             */
/* ------------------------------------------------------------------------ */
/* field positions and JSON key names used when reading a record back */
#define NFIELDS 12u
enum { F_SEQ, F_TIME, F_DEV, F_SESS, F_BPM, F_BPMOK, F_PNN, F_PNNOK, F_ALARM, F_CAUSE,
       F_CLOCK, F_CRC };
static const char *json_keys[NFIELDS] = { "seq", "time", "device", "session", "bpm",
    "bpm_ok", "pnn50", "pnn50_ok", "alarm", "cause", "clock_ok", "crc" };

/* digits only -> number; anything else is treated as damaged */
static int parse_u32(const char *s, uint32_t *v)
{
    uint32_t x = 0u;
    if (*s == '\0') return 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9' || x > 400000000u) return 0;
        x = x * 10u + (uint32_t)(*s - '0');
    }
    *v = x;
    return 1;
}

static int parse_x10(const char *s, uint16_t *v)       /* "72.3" -> 723 */
{
    char whole[8];
    const char *dot = strchr(s, '.');
    uint32_t w;
    size_t n;
    if (!dot || dot[1] < '0' || dot[1] > '9' || dot[2] != '\0') return 0;
    n = (size_t)(dot - s);
    if (n == 0u || n >= sizeof whole) return 0;
    memcpy(whole, s, n);
    whole[n] = '\0';
    if (!parse_u32(whole, &w) || w > 6000u) return 0;
    *v = (uint16_t)(w * 10u + (uint32_t)(dot[1] - '0'));
    return 1;
}

/* exactly 4 upper-case hex digits -> CRC value */
static int parse_hex16(const char *s, uint16_t *v)
{
    uint16_t x = 0u;
    uint8_t i;
    for (i = 0; i < 4u; i++) {
        char c = s[i];
        uint8_t d;
        if (c >= '0' && c <= '9') d = (uint8_t)(c - '0');
        else if (c >= 'A' && c <= 'F') d = (uint8_t)(c - 'A' + 10);
        else return 0;
        x = (uint16_t)((x << 4) | d);
    }
    if (s[4] != '\0') return 0;
    *v = x;
    return 1;
}

/* copy one field, at most size-1 characters; returns 0 if it does not fit */
static int copy_field(char *dst, size_t size, const char *src, size_t len)
{
    if (len >= size) return 0;
    memcpy(dst, src, len);
    dst[len] = '\0';
    return 1;
}

/* split a CSV line at the commas; must give exactly 12 fields */
static int split_csv(const char *line, char f[NFIELDS][24])
{
    uint8_t i = 0;
    const char *start = line, *p;
    for (p = line; ; p++) {
        if (*p == ',' || *p == '\0') {
            if (i >= NFIELDS || !copy_field(f[i], sizeof f[i], start, (size_t)(p - start)))
                return 0;
            i++;
            if (*p == '\0') break;
            start = p + 1;
        }
    }
    return i == NFIELDS;
}

/* find each "key": in the JSON line and copy its value (quotes removed) */
static int split_json(const char *line, char f[NFIELDS][24])
{
    uint8_t i;
    char key[16];
    for (i = 0; i < NFIELDS; i++) {
        const char *p, *end;
        snprintf(key, sizeof key, "\"%s\":", json_keys[i]);
        p = strstr(line, key);
        if (!p) return 0;
        p += strlen(key);
        if (*p == '"') {
            p++;
            end = strchr(p, '"');
        } else {
            end = p + strcspn(p, ",}");
        }
        if (!end || !copy_field(f[i], sizeof f[i], p, (size_t)(end - p))) return 0;
    }
    return 1;
}

/*
 * Used by READ: turn a stored line back into a record and check it.
 * Every field is parsed and range-checked first, then the CRC is compared.
 */
int record_check_line(const char *line, uint8_t fmt, record_t *r)
{
    char     f[NFIELDS][24];
    char     again[RECORD_LINE_MAX];
    char     clean[RECORD_LINE_MAX];
    uint32_t v;
    uint16_t crc_in;
    uint8_t  c;
    size_t   n = strlen(line);

    /* strip line ending */
    while (n > 0u && (line[n - 1u] == '\r' || line[n - 1u] == '\n')) n--;
    if (n >= sizeof clean) return 0;
    memcpy(clean, line, n);
    clean[n] = '\0';

    /* blank line, info line or header: not a record, but not damaged either */
    if (n == 0u || clean[0] == '#' || strcmp(clean, RECORD_CSV_HEADER) == 0) return -1;

    if (!(fmt == FMT_JSON ? split_json(clean, f) : split_csv(clean, f))) return 0;

    /* parse each field; any bad field means the line is damaged */
    memset(r, 0, sizeof *r);
    if (!parse_u32(f[F_SEQ], &r->seq)) return 0;
    if (!copy_field(r->time, sizeof r->time, f[F_TIME], strlen(f[F_TIME]))) return 0;
    if (!copy_field(r->device, sizeof r->device, f[F_DEV], strlen(f[F_DEV]))) return 0;
    if (!parse_u32(f[F_SESS], &v) || v > 65535u) return 0;
    r->session = (uint16_t)v;
    if (!parse_x10(f[F_BPM], &r->bpm_x10)) return 0;
    if (!parse_u32(f[F_BPMOK], &v) || v > 1u) return 0;
    r->bpm_ok = (uint8_t)v;
    if (!parse_x10(f[F_PNN], &r->pnn50_x10)) return 0;
    if (!parse_u32(f[F_PNNOK], &v) || v > 1u) return 0;
    r->pnn50_ok = (uint8_t)v;
    if (!parse_u32(f[F_ALARM], &v) || v > 1u) return 0;
    r->alarm = (uint8_t)v;
    for (c = 0; c < CAUSE_COUNT; c++)
        if (strcmp(f[F_CAUSE], cause_names[c]) == 0) break;
    if (c == CAUSE_COUNT) return 0;
    r->cause = c;
    if (!parse_u32(f[F_CLOCK], &v) || v > 1u) return 0;
    r->clock_ok = (uint8_t)v;
    if (!parse_hex16(f[F_CRC], &crc_in)) return 0;

    /* 1. the checksum must match the record's canonical text */
    if (crc_in != record_crc(r)) return 0;
    /* 2. rebuilding the line must give exactly the same text (catches anything else) */
    if (record_to_text(r, fmt, again, sizeof again) == 0u || strcmp(again, clean) != 0)
        return 0;
    return 1;
}
