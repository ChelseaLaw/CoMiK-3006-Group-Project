/*
 * storage.h - Non-volatile storage on the MKR Zero's built-in micro-SD card (C interface)
 * ECNG3006 Group Project (CoMik) - requirements Q2, Q6, Q7, Q8
 *
 * Each measurement session (START ... STOP) gets a number n and two files:
 *   Snnnn.CSV   CSV: '#' info line, column header, then one record per line
 *   Snnnn.JSN   JSON Lines: one JSON object per line (8.3 file names: .JSN = .jsonl)
 * The FORMAT setting chooses which of the two files are written: CSV, JSON or BOTH
 * (BOTH is the default and meets Q2 "at least two formats").
 *
 * Power-loss safety (Q6):
 *   - each record is written as one complete line and both files are flushed straight
 *     away, so after a power cut at most the record being written is lost;
 *   - a half-written last line fails its CRC when read back and is reported as damaged;
 *   - files are closed when a session stops, and nothing is left open while idle;
 *   - settings use two alternating files, so one is always complete (see settings.h).
 *
 * The SD library is C++, so this module is C++ with a C interface.
 */
#ifndef STORAGE_H
#define STORAGE_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 4 digits in the file name, so at most 9999 sessions */
#define STORAGE_MAX_SESSION 9999u

/* Start the SD card and find the highest existing session number. 1 = card OK. */
uint8_t  storage_init(void);
uint8_t  storage_ok(void);

/* Open a new session and write the info line (and the CSV header in the CSV file).
 * fmt = FMT_CSV, FMT_JSON or FMT_BOTH chooses the files.
 * Returns the new session number, or 0 if the card is missing or a file failed. */
uint16_t storage_open_session(const char *info_line, uint8_t fmt);
uint8_t  storage_session_open(void);
uint16_t storage_session_number(void);     /* current, or last one written */
uint32_t storage_session_records(void);    /* records written in the current session */

/* Write one record to each open file and flush. A NULL line is skipped (its file is
 * not open). 1 = all written. On failure the session is closed and storage_ok() = 0. */
uint8_t  storage_append(const char *csv_line, const char *json_line);
void     storage_close_session(void);

/* Settings: two slots (0 = CFG_A.TXT, 1 = CFG_B.TXT). */
uint8_t  storage_save_settings(uint8_t slot, const char *text);
size_t   storage_load_settings(uint8_t slot, char *buf, size_t size);  /* bytes read */

/* LIST: calls fn once per session found, in file order. Returns the number found. */
typedef void (*storage_list_fn)(uint16_t session, uint32_t csv_bytes, uint32_t json_bytes,
                                void *ctx);
uint16_t storage_list(storage_list_fn fn, void *ctx);

/* READ: calls fn for every line of a session file (fmt FMT_CSV or FMT_JSON).
 * If last_n > 0 only the last last_n record lines are passed (info/header lines are
 * always passed first). Returns the number of lines passed, or -1 if the file is
 * missing. */
typedef void (*storage_line_fn)(const char *line, void *ctx);
uint8_t  storage_has_file(uint16_t session, uint8_t fmt);   /* 1 = file exists */
int32_t  storage_read(uint16_t session, uint8_t fmt, uint32_t last_n,
                      storage_line_fn fn, void *ctx);

#ifdef __cplusplus
}
#endif

#endif /* STORAGE_H */
