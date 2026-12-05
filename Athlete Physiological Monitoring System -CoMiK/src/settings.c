/*
 * settings.c - User settings with validation and CRC-protected text (plain C).
 * See settings.h.
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "settings.h"
#include "record.h"

/* Default values, used when there is no valid settings file on the SD card. */
void settings_defaults(settings_t *s)
{
    memset(s, 0, sizeof *s);
    s->save_seq     = 0u;
    s->interval_s   = 5u;
    s->max_records  = 0u;
    s->format       = FMT_BOTH;    /* both files: Q2 */
    s->output       = FMT_TEXT;    /* readable terminal output */
    s->bpm_lo       = 70u;     /* testing limits (decision D07) */
    s->bpm_hi       = 130u;
    s->unc_bpm      = 3u;      /* allowance for BPM error; set from the Q1 accuracy test */
    s->pnn_lo_x10   = 50u;     /* pNN50 < 5 % ...                       (decision D07) */
    s->pnn_unc_x10  = 0u;
    s->pnn_gate_bpm = 100u;    /* ... only while BPM <= 100              (decision D07) */
    s->adc_offset   = 0;
    s->adc_gain     = 2048u;
    s->vcc_mv       = 3300u;
    strcpy(s->pin, "1234");    /* change with SET PIN before use */
}

/* ------------------------------------------------------------------------ */
/* small parsers                                                            */
/* ------------------------------------------------------------------------ */
/* compare two words ignoring upper/lower case */
static int same_key(const char *a, const char *b)            /* case-insensitive */
{
    for (; *a && *b; a++, b++) {
        char x = *a, y = *b;
        if (x >= 'a' && x <= 'z') x = (char)(x - 32);
        if (y >= 'a' && y <= 'z') y = (char)(y - 32);
        if (x != y) return 0;
    }
    return *a == *b;
}

/* whole number in the range lo..hi, nothing else allowed after it */
static int parse_long(const char *v, long lo, long hi, long *out)
{
    char *end;
    long x;
    if (!v || *v == '\0') return 0;
    x = strtol(v, &end, 10);
    if (*end != '\0' || x < lo || x > hi) return 0;
    *out = x;
    return 1;
}

/* "5", "5.0" or "12.5" -> x10; at most one decimal */
static int parse_x10(const char *v, long lo_x10, long hi_x10, uint16_t *out)
{
    long whole = 0, frac = 0;
    const char *p = v;
    if (!v || *v == '\0') return 0;
    for (; *p >= '0' && *p <= '9'; p++) {
        whole = whole * 10 + (*p - '0');
        if (whole > 100000) return 0;
    }
    if (p == v) return 0;
    if (*p == '.') {
        p++;
        if (*p < '0' || *p > '9') return 0;
        frac = *p++ - '0';
    }
    if (*p != '\0') return 0;
    whole = whole * 10 + frac;
    if (whole < lo_x10 || whole > hi_x10) return 0;
    *out = (uint16_t)whole;
    return 1;
}

/* copy an error message into err (safely, always ends with '\0') */
static void say(char *err, size_t size, const char *msg)
{
    if (err && size) { strncpy(err, msg, size - 1u); err[size - 1u] = '\0'; }
}

/* ------------------------------------------------------------------------ */
/* one setting; check_pair = 1 also checks BPMLO < BPMHI                     */
/* ------------------------------------------------------------------------ */
/*
 * Check and set one key. check_pair = 1 for the SET command; 0 when loading
 * from the file, where BPMLO/BPMHI are checked together at the end instead.
 */
static int set_one(settings_t *s, const char *key, const char *v, char *err, size_t es,
                   uint8_t check_pair)
{
    const uint8_t from_file = (uint8_t)!check_pair;
    long x;
    uint16_t u;

    /* one branch per key; each one checks the range before changing anything */
    if (same_key(key, "INTERVAL")) {
        if (!parse_long(v, 1, 3600, &x)) { say(err, es, "INTERVAL must be 1-3600 s"); return 0; }
        s->interval_s = (uint16_t)x;
    } else if (same_key(key, "COUNT")) {
        if (!parse_long(v, 0, 1000000L, &x)) { say(err, es, "COUNT must be 0-1000000 (0 = no limit)"); return 0; }
        s->max_records = (uint32_t)x;
    } else if (same_key(key, "FORMAT") && from_file) {
        /* firmware 1.0 file: FORMAT meant the output look then - ignore it */
    } else if (same_key(key, "FORMAT") || same_key(key, "STORE")) {
        if (same_key(v, "CSV"))       s->format = FMT_CSV;
        else if (same_key(v, "JSON")) s->format = FMT_JSON;
        else if (same_key(v, "BOTH")) s->format = FMT_BOTH;
        else { say(err, es, "FORMAT must be CSV, JSON or BOTH"); return 0; }
    } else if (same_key(key, "OUTPUT")) {
        if (same_key(v, "TEXT"))      s->output = FMT_TEXT;
        else if (same_key(v, "CSV"))  s->output = FMT_CSV;
        else if (same_key(v, "JSON")) s->output = FMT_JSON;
        else { say(err, es, "OUTPUT must be TEXT, CSV or JSON"); return 0; }
    } else if (same_key(key, "BPMLO")) {
        if (!parse_long(v, 30, 200, &x) || (check_pair && (uint16_t)x >= s->bpm_hi)) {
            say(err, es, "BPMLO must be 30-200 and below BPMHI"); return 0;
        }
        s->bpm_lo = (uint16_t)x;
    } else if (same_key(key, "BPMHI")) {
        if (!parse_long(v, 40, 250, &x) || (check_pair && (uint16_t)x <= s->bpm_lo)) {
            say(err, es, "BPMHI must be 40-250 and above BPMLO"); return 0;
        }
        s->bpm_hi = (uint16_t)x;
    } else if (same_key(key, "UNC")) {
        if (!parse_long(v, 0, 20, &x)) { say(err, es, "UNC must be 0-20 BPM"); return 0; }
        s->unc_bpm = (uint16_t)x;
    } else if (same_key(key, "PNNLO")) {
        if (!parse_x10(v, 0, 1000, &u)) { say(err, es, "PNNLO must be 0.0-100.0 % (0 = off)"); return 0; }
        s->pnn_lo_x10 = u;
    } else if (same_key(key, "PNNUNC")) {
        if (!parse_x10(v, 0, 200, &u)) { say(err, es, "PNNUNC must be 0.0-20.0 %"); return 0; }
        s->pnn_unc_x10 = u;
    } else if (same_key(key, "PNNGATE")) {
        if (!parse_long(v, 40, 250, &x)) { say(err, es, "PNNGATE must be 40-250 BPM"); return 0; }
        s->pnn_gate_bpm = (uint16_t)x;
    } else if (same_key(key, "ADCOFS")) {
        if (!parse_long(v, -200, 200, &x)) { say(err, es, "ADCOFS must be -200..200 codes"); return 0; }
        s->adc_offset = (int16_t)x;
    } else if (same_key(key, "ADCGAIN")) {
        if (!parse_long(v, 1843, 2253, &x)) { say(err, es, "ADCGAIN must be 1843-2253 (2048 = x1.0)"); return 0; }
        s->adc_gain = (uint16_t)x;
    } else if (same_key(key, "VCC")) {
        if (!parse_long(v, 3000, 3600, &x)) { say(err, es, "VCC must be 3000-3600 mV"); return 0; }
        s->vcc_mv = (uint16_t)x;
    } else if (same_key(key, "PIN")) {
        /* PIN: 4 to 8 digits, digits only */
        size_t n = v ? strlen(v) : 0u, i;
        if (n < 4u || n > PIN_MAX_LEN) { say(err, es, "PIN must be 4-8 digits"); return 0; }
        for (i = 0; i < n; i++)
            if (v[i] < '0' || v[i] > '9') { say(err, es, "PIN must be 4-8 digits"); return 0; }
        strcpy(s->pin, v);
    } else if (same_key(key, "SEQ")) {
        /* SEQ is only read from the file (save counter), the user cannot set it */
        if (!parse_long(v, 0, 2000000000L, &x)) { say(err, es, "bad SEQ"); return 0; }
        s->save_seq = (uint32_t)x;
    } else {
        say(err, es, "unknown setting (type HELP)");
        return 0;
    }
    return 1;
}

/*
 * SET command. Changes a copy first, so the real settings are only changed if
 * the new value is accepted.
 */
int settings_set(settings_t *s, const char *key, const char *value, char *err, size_t errsize)
{
    settings_t tmp = *s;
    if (same_key(key, "SEQ")) { say(err, errsize, "unknown setting (type HELP)"); return 0; }
    if (!set_one(&tmp, key, value, err, errsize, 1u)) return 0;
    *s = tmp;
    return 1;
}

/* ------------------------------------------------------------------------ */
/* text form                                                                */
/* ------------------------------------------------------------------------ */
/*
 * Settings as key=value lines. For the SD card (with_secret = 1) the save number,
 * PIN and a CRC line are added at the end; for GET they are left out.
 */
size_t settings_to_text(const settings_t *s, char *out, size_t size, uint8_t with_secret)
{
    int m, n = snprintf(out, size,
        "INTERVAL=%u\nCOUNT=%lu\n%s=%s\nOUTPUT=%s\nBPMLO=%u\nBPMHI=%u\nUNC=%u\n"
        "PNNLO=%u.%u\nPNNUNC=%u.%u\nPNNGATE=%u\nADCOFS=%d\nADCGAIN=%u\nVCC=%u\n",
        (unsigned)s->interval_s, (unsigned long)s->max_records,
        with_secret ? "STORE" : "FORMAT", record_format_name(s->format),
        record_format_name(s->output),
        (unsigned)s->bpm_lo, (unsigned)s->bpm_hi, (unsigned)s->unc_bpm,
        (unsigned)(s->pnn_lo_x10 / 10u), (unsigned)(s->pnn_lo_x10 % 10u),
        (unsigned)(s->pnn_unc_x10 / 10u), (unsigned)(s->pnn_unc_x10 % 10u),
        (unsigned)s->pnn_gate_bpm, (int)s->adc_offset, (unsigned)s->adc_gain,
        (unsigned)s->vcc_mv);
    if (n <= 0 || (size_t)n >= size) return 0u;
    if (!with_secret) return (size_t)n;

    m = snprintf(out + n, size - (size_t)n, "SEQ=%lu\nPIN=%s\n",
                 (unsigned long)s->save_seq, s->pin);
    if (m <= 0 || (size_t)(n + m) >= size) return 0u;
    n += m;
    m = snprintf(out + n, size - (size_t)n, "CRC=%04X\n", (unsigned)crc16(out, (size_t)n));
    if (m <= 0 || (size_t)(n + m) >= size) return 0u;
    return (size_t)(n + m);
}

/*
 * Load settings from the file text. First the CRC is checked, then each line is
 * applied to a copy. If anything is wrong the file is ignored and s is unchanged.
 */
int settings_from_text(settings_t *s, const char *text)
{
    settings_t tmp;
    const char *line = text, *crc_line;
    char buf[48], err[48];
    unsigned crc_saved;

    /* the CRC covers everything before the "CRC=" line */
    crc_line = strstr(text, "CRC=");
    if (!crc_line || (crc_line != text && crc_line[-1] != '\n')) return 0;
    if (sscanf(crc_line, "CRC=%4X", &crc_saved) != 1) return 0;
    if ((uint16_t)crc_saved != crc16(text, (size_t)(crc_line - text))) return 0;

    settings_defaults(&tmp);
    /* go through the file one line at a time up to the CRC line */
    while (line < crc_line) {
        const char *eol = strchr(line, '\n');
        char *eq;
        size_t n;
        if (!eol || eol > crc_line) return 0;
        n = (size_t)(eol - line);
        if (n >= sizeof buf) return 0;
        memcpy(buf, line, n);
        buf[n] = '\0';
        if (n > 0u && buf[n - 1u] == '\r') buf[n - 1u] = '\0';
        line = eol + 1;
        if (buf[0] == '\0' || buf[0] == '#') continue;
        eq = strchr(buf, '=');
        if (!eq) return 0;
        *eq = '\0';
        if (!set_one(&tmp, buf, eq + 1, err, sizeof err, 0u)) return 0;
    }
    if (tmp.bpm_lo >= tmp.bpm_hi) return 0;
    *s = tmp;
    return 1;
}
