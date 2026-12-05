/*
 * record.h - One measurement record, its two text formats and its checksum (plain C)
 * ECNG3006 Group Project (CoMik)
 *
 * Every stored or transmitted reading is a record_t. It is written in two formats
 * (requirement Q2):
 *
 *   CSV  (file Snnnn.CSV)
 *     seq,time,device,session,bpm,bpm_ok,pnn50,pnn50_ok,alarm,cause,clock_ok,crc
 *     12,2026-11-25T14:03:22,CMK-1A2B3C4D,3,72.3,1,23.5,1,0,none,1,8F1C
 *
 *   JSON Lines (file Snnnn.JSN, one JSON object per line)
 *     {"seq":12,"time":"2026-11-25T14:03:22","device":"CMK-1A2B3C4D","session":3,
 *      "bpm":72.3,"bpm_ok":1,"pnn50":23.5,"pnn50_ok":1,"alarm":0,"cause":"none",
 *      "clock_ok":1,"crc":"8F1C"}
 *
 * Checksum (requirement Q4 "verifiable", Q6 "no corruption"): CRC-16/CCITT-FALSE
 * (poly 0x1021, start 0xFFFF; "123456789" gives 29B1) over the CSV text of the record
 * WITHOUT the last ",crc" field. Both formats carry the same CRC, so a reader can check
 * either one by rebuilding the CSV text. A line cut short by a power failure fails the
 * check and is reported as damaged instead of being trusted.
 *
 * Traceability: device (unique chip serial number), session and seq identify exactly
 * where every reading came from; clock_ok says whether the time was set by the user.
 */
#ifndef RECORD_H
#define RECORD_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* longest record line (JSON is the longest format) and the CSV column header */
#define RECORD_LINE_MAX    220u
#define RECORD_CSV_HEADER  "seq,time,device,session,bpm,bpm_ok,pnn50,pnn50_ok,alarm,cause,clock_ok,crc"

/* FMT_CSV / FMT_JSON: one file or output format.
 * FMT_BOTH: storage only (FORMAT setting) - write both files (the default, Q2).
 * FMT_TEXT: output only (OUTPUT setting) - readable line for people at a terminal; it
 *           shows the CRC but cannot be CRC-checked itself (use CSV or JSON for that). */
typedef enum { FMT_CSV = 0, FMT_JSON = 1, FMT_BOTH = 2, FMT_TEXT = 3 } record_format_t;

/* alarm causes stored in records (same order as alarm_cause_t in alarm.h) */
enum { CAUSE_NONE = 0, CAUSE_BPM_LOW, CAUSE_BPM_HIGH, CAUSE_PNN50_LOW, CAUSE_COUNT };

/* everything stored for one reading */
typedef struct {
    uint32_t seq;            /* record number within the session, from 1        */
    char     time[20];       /* "YYYY-MM-DDTHH:MM:SS"                           */
    char     device[16];     /* "CMK-xxxxxxxx" from the chip serial number      */
    uint16_t session;        /* session number (file Snnnn)                     */
    uint16_t bpm_x10;        /* BPM x10 (723 = 72.3 BPM)                        */
    uint8_t  bpm_ok;         /* 1 = BPM valid at this moment                    */
    uint16_t pnn50_x10;      /* pNN50 x10 (235 = 23.5 %)                        */
    uint8_t  pnn50_ok;       /* 1 = pNN50 valid (enough beat pairs)             */
    uint8_t  alarm;          /* 1 = alarm active                                */
    uint8_t  cause;          /* CAUSE_...                                       */
    uint8_t  clock_ok;       /* 1 = real-time clock was set (TIME command)      */
} record_t;

/* CRC-16/CCITT-FALSE. Start with crc = 0xFFFF; can be fed in pieces. */
uint16_t    crc16_update(uint16_t crc, const void *data, size_t len);
uint16_t    crc16(const void *data, size_t len);

const char *record_cause_name(uint8_t cause);
const char *record_format_name(uint8_t fmt);

/* Build the text. Each returns the length written (0 if the buffer is too small). */
size_t      record_canonical(const record_t *r, char *out, size_t size); /* CSV without crc */
uint16_t    record_crc(const record_t *r);
size_t      record_to_csv(const record_t *r, char *out, size_t size);
size_t      record_to_json(const record_t *r, char *out, size_t size);
size_t      record_to_readable(const record_t *r, char *out, size_t size);
/* fmt FMT_CSV, FMT_JSON or FMT_TEXT */
size_t      record_to_text(const record_t *r, uint8_t fmt, char *out, size_t size);

/* Read a line back and check it.
 * Returns  1 = valid record (r filled in), 0 = damaged record (bad CRC or format),
 *         -1 = not a record (blank line, CSV header or '#' comment line).          */
int         record_check_line(const char *line, uint8_t fmt, record_t *r);

#ifdef __cplusplus
}
#endif

#endif /* RECORD_H */
