/*
 * storage.cpp - SD card storage (C interface, see storage.h).
 */
#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <stdio.h>
#include <string.h>
#include "storage.h"
#include "record.h"

/* SD card and session state */
static uint8_t  card_ok = 0;
static uint16_t last_session = 0;     /* highest session number on the card */
static uint16_t cur_session = 0;
static uint8_t  open_now = 0;
static uint32_t cur_records = 0;
static File     f_csv, f_jsn;
static uint8_t  use_csv = 0, use_jsn = 0;   /* files open in the current session */

/* the two settings files (written in turn, see settings.h) */
static const char *cfg_name[2] = { "CFG_A.TXT", "CFG_B.TXT" };

/* session number -> file name, e.g. 12 -> S0012.CSV or S0012.JSN */
static void session_name(char *out, size_t size, uint16_t n, uint8_t fmt)
{
    snprintf(out, size, "S%04u.%s", (unsigned)n, fmt == FMT_JSON ? "JSN" : "CSV");
}

/* "S0012.CSV" -> 12, anything else -> 0 */
static uint16_t session_from_name(const char *name, const char *ext)
{
    unsigned n;
    char e[4];
    if (strlen(name) != 9u || name[0] != 'S') return 0u;
    if (sscanf(name, "S%4u.%3s", &n, e) != 2 || strcmp(e, ext) != 0) return 0u;
    return (uint16_t)n;
}

/* write a line plus '\n' in one call; 1 = all bytes written */
static uint8_t write_line(File &f, const char *line)
{
    size_t n = strlen(line);
    if (f.write((const uint8_t *)line, n) != n) return 0u;
    if (f.write((const uint8_t *)"\n", 1u) != 1u) return 0u;
    return 1u;
}

/* ------------------------------------------------------------------------ */
/*
 * Start the SD card and look through the files to find the highest session
 * number, so the next session gets the next number.
 */
extern "C" uint8_t storage_init(void)
{
    File root, f;
    static uint8_t begun = 0;
    if (begun) SD.end();                               /* allows a card inserted later */
    card_ok = SD.begin(SDCARD_SS_PIN) ? 1u : 0u;      /* built-in micro-SD slot */
    begun = 1u;
    last_session = 0u;
    if (!card_ok) return 0u;

    root = SD.open("/");
    if (root) {
        while ((f = root.openNextFile())) {
            uint16_t n = session_from_name(f.name(), "CSV");
            if (n == 0u) n = session_from_name(f.name(), "JSN");
            if (n > last_session) last_session = n;
            f.close();
        }
        root.close();
    }
    cur_session = last_session;
    return 1u;
}

/* simple state queries */
extern "C" uint8_t  storage_ok(void)              { return card_ok; }
extern "C" uint8_t  storage_session_open(void)    { return open_now; }
extern "C" uint16_t storage_session_number(void)  { return cur_session; }
extern "C" uint32_t storage_session_records(void) { return cur_records; }

/*
 * Create the file(s) for a new session. The CSV file gets the info line and the
 * column header. If any file fails to open, nothing is kept open and 0 is returned.
 */
extern "C" uint16_t storage_open_session(const char *info_line, uint8_t fmt)
{
    char name[16];
    uint16_t n;
    uint8_t ok = 1u;

    if (open_now) storage_close_session();
    if (!card_ok && !storage_init()) return 0u;           /* card may have been inserted */
    if (last_session >= STORAGE_MAX_SESSION) return 0u;
    n = (uint16_t)(last_session + 1u);
    use_csv = (uint8_t)(fmt != FMT_JSON);                 /* CSV or BOTH  */
    use_jsn = (uint8_t)(fmt != FMT_CSV);                  /* JSON or BOTH */

    if (use_csv) {
        session_name(name, sizeof name, n, FMT_CSV);
        f_csv = SD.open(name, FILE_WRITE);
        ok = (uint8_t)(f_csv && write_line(f_csv, info_line) &&
                       write_line(f_csv, RECORD_CSV_HEADER));
    }
    if (ok && use_jsn) {
        session_name(name, sizeof name, n, FMT_JSON);
        f_jsn = SD.open(name, FILE_WRITE);
        ok = (uint8_t)(f_jsn ? 1u : 0u);
    }
    if (!ok) {
        if (use_csv && f_csv) f_csv.close();
        if (use_jsn && f_jsn) f_jsn.close();
        use_csv = use_jsn = 0u;
        card_ok = 0u;
        return 0u;
    }
    /* flush now so the new files show up on the card even if power is lost straight away */
    if (use_csv) f_csv.flush();
    if (use_jsn) f_jsn.flush();

    last_session = cur_session = n;
    cur_records = 0u;
    open_now = 1u;
    return n;
}

/*
 * Write one record to each open file and flush after each write, so at most
 * one record can be lost if the power is cut.
 */
extern "C" uint8_t storage_append(const char *csv_line, const char *json_line)
{
    uint8_t ok;
    if (!open_now) return 0u;

    ok = 1u;
    if (use_csv && csv_line) {
        ok = write_line(f_csv, csv_line);
        f_csv.flush();                      /* data and file size now on the card */
    }
    if (ok && use_jsn && json_line) {
        ok = write_line(f_jsn, json_line);
        f_jsn.flush();
    }

    if (!ok) {                              /* card removed or full */
        storage_close_session();
        card_ok = 0u;
        return 0u;
    }
    cur_records++;
    return 1u;
}

/* Close the session files (called at STOP, COUNT reached or a write error). */
extern "C" void storage_close_session(void)
{
    if (!open_now) return;
    if (use_csv) f_csv.close();
    if (use_jsn) f_jsn.close();
    use_csv = use_jsn = 0u;
    open_now = 0u;
}

/* ------------------------------------------------------------------------ */
/* settings files                                                           */
/* ------------------------------------------------------------------------ */
/* Overwrite one settings file with the new text. */
extern "C" uint8_t storage_save_settings(uint8_t slot, const char *text)
{
    File f;
    size_t n = strlen(text);
    uint8_t ok;
    if (!card_ok || slot > 1u) return 0u;
    SD.remove(cfg_name[slot]);              /* FILE_WRITE appends, so start empty */
    f = SD.open(cfg_name[slot], FILE_WRITE);
    if (!f) return 0u;
    ok = (f.write((const uint8_t *)text, n) == n) ? 1u : 0u;
    f.close();
    return ok;
}

/* Read one settings file into buf (0 bytes if missing). */
extern "C" size_t storage_load_settings(uint8_t slot, char *buf, size_t size)
{
    File f;
    int n;
    if (!card_ok || slot > 1u || size == 0u) return 0u;
    f = SD.open(cfg_name[slot], FILE_READ);
    if (!f) return 0u;
    n = f.read(buf, size - 1u);
    f.close();
    if (n < 0) n = 0;
    buf[n] = '\0';
    return (size_t)n;
}

/* ------------------------------------------------------------------------ */
/* LIST and READ (only used while stopped)                                  */
/* ------------------------------------------------------------------------ */
/*
 * LIST: go through every file on the card and report each session once,
 * with the size of its CSV and JSON file (0 if that file does not exist).
 */
extern "C" uint16_t storage_list(storage_list_fn fn, void *ctx)
{
    File root, f;
    uint16_t found = 0u;
    char name[16];

    if (!card_ok) return 0u;
    root = SD.open("/");
    if (!root) return 0u;
    while ((f = root.openNextFile())) {
        uint32_t bytes = f.size();
        uint16_t n = session_from_name(f.name(), "CSV");
        uint16_t nj = session_from_name(f.name(), "JSN");
        f.close();
        if (n != 0u) {                       /* CSV file: report it with its JSON partner */
            session_name(name, sizeof name, n, FMT_JSON);
            File j = SD.open(name, FILE_READ);
            uint32_t jb = j ? j.size() : 0u;
            if (j) j.close();
            fn(n, bytes, jb, ctx);
            found++;
            continue;
        }
        n = nj;
        if (n == 0u) continue;
        session_name(name, sizeof name, n, FMT_CSV);
        if (SD.exists(name)) continue;      /* already reported with its CSV file */
        fn(n, 0u, bytes, ctx);              /* JSON-only session (FORMAT JSON) */
        found++;
    }
    root.close();
    return found;
}

/* 1 if this session has a file in this format */
extern "C" uint8_t storage_has_file(uint16_t session, uint8_t fmt)
{
    char name[16];
    if (!card_ok) return 0u;
    session_name(name, sizeof name, session, fmt);
    return SD.exists(name) ? 1u : 0u;
}

/* read one line (without '\n'); returns length, -1 at end of file.
 * Characters beyond the buffer are dropped (the line then fails its CRC check). */
static int read_line(File &f, char *buf, size_t size)
{
    size_t n = 0u;
    int c;
    if (!f.available()) return -1;
    while ((c = f.read()) >= 0 && c != '\n') {
        if (c == '\r') continue;
        if (n + 1u < size) buf[n++] = (char)c;
    }
    buf[n] = '\0';
    return (int)n;
}

/* 1 for a record line (not blank, not the '#' info line, not the header) */
static uint8_t is_record_line(const char *line)
{
    return (uint8_t)(line[0] != '\0' && line[0] != '#' && strcmp(line, RECORD_CSV_HEADER) != 0);
}

/*
 * READ: pass each line of a session file to fn. With last_n > 0 the file is read
 * twice: first to count the records, then to skip all but the last last_n.
 * The session being written right now cannot be read.
 */
extern "C" int32_t storage_read(uint16_t session, uint8_t fmt, uint32_t last_n,
                                storage_line_fn fn, void *ctx)
{
    char name[16], line[RECORD_LINE_MAX + 8u];
    File f;
    uint32_t total = 0u, skip = 0u, seen = 0u;
    int32_t passed = 0;

    if (!card_ok || (open_now && session == cur_session)) return -1;
    session_name(name, sizeof name, session, fmt);
    f = SD.open(name, FILE_READ);
    if (!f) return -1;

    if (last_n > 0u) {                       /* first pass: count the records */
        while (read_line(f, line, sizeof line) >= 0)
            if (is_record_line(line)) total++;
        if (total > last_n) skip = total - last_n;
        f.seek(0);
    }
    while (read_line(f, line, sizeof line) >= 0) {
        if (is_record_line(line) && seen++ < skip) continue;
        fn(line, ctx);
        passed++;
    }
    f.close();
    return passed;
}
