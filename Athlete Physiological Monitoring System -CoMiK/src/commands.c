/*
 * commands.c - Serial command interpreter (plain C). See commands.h.
 */
#include <Arduino.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "commands.h"
#include "monitor.h"
#include "storage.h"
#include "rtc_clock.h"
#include "debug_view.h"

/* most words we look at in one command line */
#define MAX_ARGS 5u
#define TEXT_LEGEND \
    "#  seq  time       pulse       HRV             state              | source  (? after time = clock not set)"

/* login state, kept separately for the UART and USB ports */
static uint8_t  authed[PORT_COUNT];
static uint8_t  live[PORT_COUNT];
static uint8_t  bad_tries[PORT_COUNT];
static uint32_t locked_until[PORT_COUNT];

/* state for READ / LIST callbacks */
typedef struct { port_t port; uint8_t src, out; uint32_t ok, bad; } read_ctx_t;

/* Everyone starts logged out with live output off. */
void commands_init(void)
{
    uint8_t p;
    for (p = 0; p < PORT_COUNT; p++) {
        authed[p] = live[p] = bad_tries[p] = 0u;
        locked_until[p] = 0u;
    }
}

/* make the whole line upper case so commands are not case-sensitive */
static void upper(char *s) { for (; *s; s++) if (*s >= 'a' && *s <= 'z') *s = (char)(*s - 32); }

/* split the line into words at spaces/tabs; returns the number of words */
static uint8_t split(char *line, char *argv[])
{
    uint8_t argc = 0u;
    char *tok = strtok(line, " \t");
    while (tok && argc < MAX_ARGS) {
        argv[argc++] = tok;
        tok = strtok(NULL, " \t");
    }
    return argc;
}

/* ------------------------------------------------------------------------ */
/* live output                                                              */
/* ------------------------------------------------------------------------ */
/* Send a line to every port that is logged in and has LIVE on. */
void commands_broadcast(const char *text)
{
    uint8_t p;
    for (p = 0; p < PORT_COUNT; p++)
        if (authed[p] && live[p]) comms_send((port_t)p, text);
}

/* Send a record as a "LIVE ..." line in the OUTPUT format. */
void commands_broadcast_record(const record_t *r)
{
    char buf[RECORD_LINE_MAX + 8u];
    /* readable output: repeat the column legend every 20 lines, like a table header */
    if (monitor_settings()->output == FMT_TEXT && r->seq % 20u == 1u) commands_broadcast(TEXT_LEGEND);
    memcpy(buf, "LIVE ", 5u);
    if (record_to_text(r, monitor_settings()->output, buf + 5, sizeof buf - 5u) == 0u) return;
    commands_broadcast(buf);
}

/* ------------------------------------------------------------------------ */
/* individual commands                                                      */
/* ------------------------------------------------------------------------ */
/* HELP: list the commands (and the bench keys on USB) */
static void cmd_help(port_t p)
{
    comms_send(p, "OK commands (* = AUTH needed):");
    comms_send(p, "  INFO | AUTH <pin> | LOGOUT | TIME [YYYY-MM-DDTHH:MM:SS*] | GET");
    comms_send(p, "  START* | STOP* | STATUS* | LIVE ON|OFF* | ACK*");
    comms_send(p, "  SET <key> <value>*  keys: INTERVAL COUNT FORMAT OUTPUT BPMLO BPMHI UNC PNNLO PNNUNC PNNGATE ADCOFS ADCGAIN VCC PIN");
    comms_send(p, "    FORMAT CSV|JSON|BOTH = files stored    OUTPUT TEXT|CSV|JSON = how live data and READ look");
    comms_send(p, "  LIST* | READ <session> [count] [TEXT|CSV|JSON]*   (SET, LIST, READ only while stopped)");
    if (p == PORT_USB) dbg_help();
}

/* INFO: device ID, firmware version, state, clock, SD card and session */
static void cmd_info(port_t p)
{
    monitor_status_t st;
    char when[24], ready[200];
    monitor_status(&st);
    clock_iso(when, sizeof when);
    comms_sendf(p, "OK device=%s firmware=%s state=%s logged_in=%s", device_id(), FIRMWARE_VERSION,
                st.running ? "RUNNING" : "STOPPED", authed[p] ? "yes" : "no");
    comms_sendf(p, "   time=%s clock_ok=%u sd=%s session=%u stored=%lu%s seq=%lu lost_samples=%lu",
                when, (unsigned)clock_is_set(),
                st.sd_ok ? "OK" : "MISSING/ERROR", (unsigned)st.session, (unsigned long)st.stored,
                st.log_full ? " (COUNT reached)" : "", (unsigned long)st.seq,
                (unsigned long)st.overruns);
    if (!st.running) {
        monitor_ready_report(ready, sizeof ready);
        comms_sendf(p, "   %s", ready);
    }
}

/*
 * AUTH <pin>: log in on this port. After 3 wrong PINs the port is locked for
 * 30 s. A correct PIN also turns live data (and the USB bench keys) on.
 */
static void cmd_auth(port_t p, uint8_t argc, char *argv[])
{
    uint32_t now = millis();
    if ((int32_t)(locked_until[p] - now) > 0) {
        comms_sendf(p, "ERR locked, try again in %lu s",
                    (unsigned long)((locked_until[p] - now) / 1000u + 1u));
        return;
    }
    if (argc == 2u && strcmp(argv[1], monitor_settings()->pin) == 0) {
        authed[p] = 1u;
        live[p] = 1u;
        bad_tries[p] = 0u;
        if (p == PORT_USB) dbg_enable(1u);
        comms_send(p, "OK logged in, live data on");
        return;
    }
    authed[p] = live[p] = 0u;
    if (p == PORT_USB) dbg_enable(0u);
    if (++bad_tries[p] >= AUTH_MAX_TRIES) {
        bad_tries[p] = 0u;
        locked_until[p] = now + AUTH_LOCK_MS;
        comms_send(p, "ERR wrong PIN, port locked for 30 s");
    } else {
        comms_send(p, "ERR wrong PIN");
    }
}

/*
 * TIME shows the clock; TIME <date>T<time> sets it (login needed). If the text is
 * rejected the reply shows what was received in hex, to spot hidden characters.
 */
static void cmd_time(port_t p, uint8_t argc, char *argv[])
{
    char when[24];
    if (argc >= 2u) {
        if (!authed[p]) { comms_send(p, "ERR AUTH first"); return; }
                if (!clock_set_iso(argv[1])) {
            char hex[3u * 24u + 1u] = "";
            for (size_t i = 0u; argv[1][i] != '\0' && i < 24u; i++)
                snprintf(hex + 3u * i, 4u, "%02X ", (unsigned char)argv[1][i]);
            comms_sendf(p, "ERR use TIME YYYY-MM-DDTHH:MM:SS (2020-2099) got=[%s] len=%u hex=%s",
                        argv[1], (unsigned)strlen(argv[1]), hex);
            return;
        }
    }
    clock_iso(when, sizeof when);
    comms_sendf(p, "OK time=%s clock_ok=%u", when, (unsigned)clock_is_set());
}

/* GET: show all settings, one per line (the PIN is never shown) */
static void cmd_get(port_t p)
{
    char text[SETTINGS_TEXT_MAX];
    char *line, *save = NULL;
    settings_to_text(monitor_settings(), text, sizeof text, 0u);
    comms_send(p, "OK settings:");
    for (line = strtok_r(text, "\n", &save); line; line = strtok_r(NULL, "\n", &save))
        comms_sendf(p, "  %s", line);
}

/* SET <key> <value>: only allowed while stopped */
static void cmd_set(port_t p, uint8_t argc, char *argv[])
{
    char msg[64];
    if (monitor_running())      { comms_send(p, "ERR STOP first"); return; }
    if (argc != 3u)             { comms_send(p, "ERR use SET <key> <value>"); return; }
    if (monitor_set(argv[1], argv[2], msg, sizeof msg))
        comms_sendf(p, "OK %s %s", argv[1], msg);
    else
        comms_sendf(p, "ERR %s", msg);
}

/* one line of the LIST reply (called by storage_list for each session) */
static void list_one(uint16_t session, uint32_t csv_bytes, uint32_t json_bytes, void *ctx)
{
    read_ctx_t *c = (read_ctx_t *)ctx;
    char csv[20], json[20];
    if (csv_bytes)  snprintf(csv, sizeof csv, "%lu bytes", (unsigned long)csv_bytes);
    else            strcpy(csv, "-");
    if (json_bytes) snprintf(json, sizeof json, "%lu bytes", (unsigned long)json_bytes);
    else            strcpy(json, "-");
    comms_sendf(c->port, "  S%04u   CSV %-14s JSON %s", (unsigned)session, csv, json);
}

/* LIST: every session on the SD card with its file sizes */
static void cmd_list(port_t p)
{
    read_ctx_t c;
    uint16_t n;
    if (monitor_running()) { comms_send(p, "ERR STOP first"); return; }
    if (!storage_ok())     { comms_send(p, "ERR no SD card"); return; }
    c.port = p;
    comms_send(p, "OK sessions:");
    n = storage_list(list_one, &c);
    comms_sendf(p, "OK %u sessions", (unsigned)n);
}

/* each line of a READ: records are checked against their CRC, then shown in the chosen
 * output format; damaged ones are passed through unchanged, marked "#BAD " */
static void read_one(const char *line, void *ctx)
{
    read_ctx_t *c = (read_ctx_t *)ctx;
    record_t r;
    char buf[RECORD_LINE_MAX + 8u];
    int res = record_check_line(line, c->src, &r);
    if (res == 1) {
        c->ok++;
        if (c->out == c->src) comms_send(c->port, line);           /* exactly as stored */
        else if (record_to_text(&r, c->out, buf, sizeof buf)) comms_send(c->port, buf);
    } else if (res == 0) {
        c->bad++;
        comms_sendf(c->port, "#BAD %s", line);
    } else if (line[0] == '#') {
        comms_send(c->port, line);                                  /* session info line */
    }                                         /* CSV header: sent once by cmd_read instead */
}

/*
 * READ <session> [count] [TEXT|CSV|JSON]: send the stored records of a session,
 * each one checked against its CRC. Ends with a count of ok and damaged records.
 */
static void cmd_read(port_t p, uint8_t argc, char *argv[])
{
    read_ctx_t c;
    long session, count = 0;
    int32_t n;
    uint8_t i;

    if (monitor_running()) { comms_send(p, "ERR STOP first"); return; }
    if (argc < 2u)         { comms_send(p, "ERR use READ <session> [count] [TEXT|CSV|JSON]"); return; }
    session = strtol(argv[1][0] == 'S' ? argv[1] + 1 : argv[1], NULL, 10);
    c.port = p;
    c.out = monitor_settings()->output;
    c.ok = c.bad = 0u;
    /* the optional words can come in any order: a format name or a number */
    for (i = 2u; i < argc; i++) {
        if (strcmp(argv[i], "CSV") == 0)       c.out = FMT_CSV;
        else if (strcmp(argv[i], "JSON") == 0) c.out = FMT_JSON;
        else if (strcmp(argv[i], "TEXT") == 0) c.out = FMT_TEXT;
        else count = strtol(argv[i], NULL, 10);
    }
    if (session < 1 || session > (long)STORAGE_MAX_SESSION || count < 0) {
        comms_send(p, "ERR use READ <session> [count] [TEXT|CSV|JSON]");
        return;
    }
    /* read the file in the wanted format if it exists, otherwise the other one */
    c.src = (c.out == FMT_JSON) ? FMT_JSON : FMT_CSV;
    if (!storage_has_file((uint16_t)session, c.src))
        c.src = (c.src == FMT_CSV) ? FMT_JSON : FMT_CSV;
    if (!storage_has_file((uint16_t)session, c.src)) {
        comms_send(p, "ERR session not found or no SD card");
        return;
    }
    comms_sendf(p, "OK BEGIN S%04u.%s as %s", (unsigned)session,
                c.src == FMT_JSON ? "JSN" : "CSV", record_format_name(c.out));
    if (c.out == FMT_CSV)  comms_send(p, RECORD_CSV_HEADER);
    if (c.out == FMT_TEXT) comms_send(p, TEXT_LEGEND);
    n = storage_read((uint16_t)session, c.src, (uint32_t)count, read_one, &c);
    if (n < 0) { comms_send(p, "ERR session not found or no SD card"); return; }
    comms_sendf(p, "OK END records=%lu ok=%lu damaged=%lu", (unsigned long)(c.ok + c.bad),
                (unsigned long)c.ok, (unsigned long)c.bad);
}

/* ------------------------------------------------------------------------ */
/*
 * Handle one received line: a bench key (single letter on USB) or a command.
 * Commands that show data or change anything need AUTH first.
 */
void commands_handle(port_t p, char *line)
{
    char *argv[MAX_ARGS];
    char msg[96];
    uint8_t argc;

    /* a single character on the USB port is a bench key (after AUTH) */
    if (p == PORT_USB && line[0] != '\0' && line[1] == '\0' && dbg_key(line[0])) return;

    upper(line);
    argc = split(line, argv);
    if (argc == 0u) return;

    /* commands that need no login */
    if (strcmp(argv[0], "HELP") == 0 || strcmp(argv[0], "?") == 0) { cmd_help(p); return; }
    if (strcmp(argv[0], "INFO") == 0)   { cmd_info(p); return; }
    if (strcmp(argv[0], "AUTH") == 0)   { cmd_auth(p, argc, argv); return; }
    if (strcmp(argv[0], "LOGOUT") == 0) {
        authed[p] = live[p] = 0u;
        if (p == PORT_USB) dbg_enable(0u);
        comms_send(p, "OK logged out");
        return;
    }
    if (strcmp(argv[0], "TIME") == 0)   { cmd_time(p, argc, argv); return; }
    if (strcmp(argv[0], "GET") == 0)    { cmd_get(p); return; }

    if (!authed[p]) { comms_send(p, "ERR AUTH first (or unknown command: HELP)"); return; }

    /* commands below this point need a login */
    if (strcmp(argv[0], "START") == 0) {
        if (monitor_start(msg, sizeof msg)) comms_sendf(p, "OK started, %s", msg);
        else comms_sendf(p, "ERR %s", msg);
    } else if (strcmp(argv[0], "STOP") == 0) {
        if (!monitor_running()) comms_send(p, "ERR not running");
        else { monitor_stop(); comms_send(p, "OK stopped, files closed"); }
    } else if (strcmp(argv[0], "STATUS") == 0) {
        record_t r;
        char buf[RECORD_LINE_MAX];
        if (!monitor_running()) { comms_send(p, "ERR not running"); return; }
        monitor_build_record(&r);
        record_to_text(&r, monitor_settings()->output, buf, sizeof buf);
        comms_sendf(p, "OK %s", buf);
    } else if (strcmp(argv[0], "LIVE") == 0) {
        if (argc == 2u && strcmp(argv[1], "ON") == 0)       { live[p] = 1u; comms_send(p, "OK live on"); }
        else if (argc == 2u && strcmp(argv[1], "OFF") == 0) { live[p] = 0u; comms_send(p, "OK live off"); }
        else comms_send(p, "ERR use LIVE ON or LIVE OFF");
    } else if (strcmp(argv[0], "ACK") == 0) {
        comms_send(p, monitor_ack() == ALARM_EV_ACKED ? "OK alarm silenced" : "OK no active alarm");
    } else if (strcmp(argv[0], "SET") == 0) {
        cmd_set(p, argc, argv);
    } else if (strcmp(argv[0], "LIST") == 0) {
        cmd_list(p);
    } else if (strcmp(argv[0], "READ") == 0) {
        cmd_read(p, argc, argv);
    } else {
        comms_send(p, "ERR unknown command (HELP)");
    }
}
