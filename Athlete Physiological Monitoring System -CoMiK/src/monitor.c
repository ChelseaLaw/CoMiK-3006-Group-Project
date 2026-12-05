/*
 * monitor.c - Main controller (plain C). See monitor.h.
 */
#include <Arduino.h>
#include <stdio.h>
#include <string.h>
#include "monitor.h"
#include "sampler.h"
#include "storage.h"
#include "rtc_clock.h"
#include "status_led.h"
#include "buzzer.h"
#include "button.h"
#include "commands.h"
#include "debug_view.h"

/* length of the short beep when measuring starts */
#define BEEP_START_MS  100u        /* short beep when measuring starts */

/* the current settings and the state of each processing module */
static settings_t cfg;
static bpm_t      hr;
static pnn50_t    pnn;
static alarm_t    alm;
static int8_t     polarity = 1;    /* +1: beat = rise at A0 */

/* session state */
static uint8_t    running = 0u;
static uint32_t   seq = 0u;        /* measurements (seconds) since START */
static uint32_t   next_record_ms = 0u;
static uint8_t    log_full = 0u;
static uint8_t    sd_error = 0u;
static uint32_t   beep_until = 0u;
static uint32_t   last_sample_ms = 0u;
static uint16_t   session_no = 0u;  /* session of the current run, 0 = no SD card */
static uint8_t    settings_from_card = 0u;

/* ------------------------------------------------------------------------ */
/* settings                                                                 */
/* ------------------------------------------------------------------------ */
/* Pass the current settings to the alarm and the ADC calibration. */
static void apply_settings(void)
{
    alarm_set_limits(&alm, cfg.bpm_lo, cfg.bpm_hi, cfg.unc_bpm,
                     cfg.pnn_lo_x10, cfg.pnn_unc_x10, cfg.pnn_gate_bpm);
    sampler_set_calibration(cfg.adc_offset, cfg.adc_gain, cfg.vcc_mv);
}

/* Load the newest valid settings file; defaults if neither is valid or no card. */
static void load_settings(void)
{
    static char text[SETTINGS_TEXT_MAX];
    settings_t s;
    uint8_t slot, found = 0u;

    settings_defaults(&cfg);
    /* try both settings files and keep the valid one with the higher save number */
    for (slot = 0; slot < 2u; slot++) {
        if (storage_load_settings(slot, text, sizeof text) == 0u) continue;
        if (!settings_from_text(&s, text)) continue;           /* damaged: skip it */
        if (!found || s.save_seq > cfg.save_seq) cfg = s;
        found = 1u;
    }
    settings_from_card = found;
}

/* Save into the older of the two files, so the newer one survives a power cut. */
static uint8_t save_settings(void)
{
    static char text[SETTINGS_TEXT_MAX];
    cfg.save_seq++;
    if (settings_to_text(&cfg, text, sizeof text, 1u) == 0u) return 0u;
    return storage_save_settings((uint8_t)(cfg.save_seq % 2u), text);
}

const settings_t *monitor_settings(void) { return &cfg; }

/*
 * SET command: check and change one setting, apply it straight away and save it
 * to the SD card. msg gets the reply text.
 */
int monitor_set(const char *key, const char *value, char *msg, size_t size)
{
    if (!settings_set(&cfg, key, value, msg, size)) return 0;
    apply_settings();
    snprintf(msg, size, save_settings() ? "saved" : "applied, NOT saved (no SD card)");
    return 1;
}

/* ------------------------------------------------------------------------ */
/*
 * Called once from setup(): start every module, then load the saved settings.
 * The SD card is tried up to 5 times because it is sometimes not ready straight
 * after power-up.
 */
void monitor_init(void)
{
    led_init();
    buzzer_init();
    buttons_init();
    sampler_init();
    clock_init();
    for (uint8_t i = 0; i < 5u && !storage_init(); i++) delay(200);
    alarm_init(&alm);
    load_settings();
    apply_settings();
    bpm_init(&hr, polarity);
    pnn50_init(&pnn, millis());
}

/* Start-up report (SR-F01): is every interface up, and can a session be stored? */
uint8_t monitor_ready_report(char *msg, size_t size)
{
    uint8_t sd = storage_ok();
    snprintf(msg, size,
             "%s sd=%s clock=%s settings=%s store=%s output=%s%s%s",
             sd ? "READY" : "READY_NO_STORAGE",
             sd ? "OK" : "MISSING",
             clock_is_set() ? "SET" : "NOT_SET",
             settings_from_card ? "loaded" : "defaults",
             record_format_name(cfg.format), record_format_name(cfg.output),
             sd ? "" : " - insert SD card: measuring and live data only, NOT storing",
             clock_is_set() ? "" : " - set the clock with TIME before START");
    return sd;
}

/* ------------------------------------------------------------------------ */
/* START / STOP                                                             */
/* ------------------------------------------------------------------------ */
/* 1 while a session is running */
uint8_t monitor_running(void) { return running; }

/*
 * START (command or SW2 button). Opens a new session on the SD card with an info
 * line at the top, resets BPM / pNN50 / alarm and starts sampling.
 * msg gets a short reply saying which files are being written.
 */
uint8_t monitor_start(char *msg, size_t size)
{
    char info[160], when[24];
    uint16_t session;

    if (running) { snprintf(msg, size, "already running"); return 0u; }

    clock_iso(when, sizeof when);
    snprintf(info, sizeof info,
             "# device=%s start=%s clock_ok=%u interval_s=%u count=%lu bpm=%u-%u unc=%u "
             "pnn50_lo=%u.%u gate=%u",
             device_id(), when, (unsigned)clock_is_set(), (unsigned)cfg.interval_s,
             (unsigned long)cfg.max_records, (unsigned)cfg.bpm_lo, (unsigned)cfg.bpm_hi,
             (unsigned)cfg.unc_bpm, (unsigned)(cfg.pnn_lo_x10 / 10u),
             (unsigned)(cfg.pnn_lo_x10 % 10u), (unsigned)cfg.pnn_gate_bpm);
    /* session = 0 means no SD card: we still measure and send live data, but do not store */
    session = storage_open_session(info, cfg.format);
    session_no = session;

    bpm_init(&hr, polarity);
    pnn50_init(&pnn, millis());
    alarm_reset(&alm);
    seq = 0u;
    log_full = 0u;
    sd_error = 0u;
    /* first record 1 s after START, then start the 10 ms sampling */
    next_record_ms = millis() + MONITOR_RECORD_MS;
    sampler_start();
    running = 1u;
    beep_until = millis() + BEEP_START_MS;

    /* reply text, e.g. "session 4, files S0004.CSV and S0004.JSN" */
    if (session) {
        char files[32];
        if (cfg.format == FMT_CSV)       snprintf(files, sizeof files, "file S%04u.CSV", (unsigned)session);
        else if (cfg.format == FMT_JSON) snprintf(files, sizeof files, "file S%04u.JSN", (unsigned)session);
        else snprintf(files, sizeof files, "files S%04u.CSV and S%04u.JSN", (unsigned)session, (unsigned)session);
        snprintf(msg, size, "session %u, %s%s", (unsigned)session, files,
                 clock_is_set() ? "" : " (clock not set: use TIME)");
    }
    else         snprintf(msg, size, "no SD card: measuring and live data only, NOT storing");
    return 1u;
}

/*
 * STOP: close the files (so they are complete on the card), stop sampling
 * unless a bench view still needs it, and switch the alarm, buzzer and LEDs off.
 */
void monitor_stop(void)
{
    if (!running) return;
    running = 0u;
    storage_close_session();                  /* files complete on the card */
    if (!dbg_wants_sampling()) sampler_stop();
    alarm_reset(&alm);
    buzzer_set(0u);
    led_auto(LED_RED, 0u);
    led_auto(LED_YELLOW, 0u);
}

/* SW3 button / ACK command / 'k' key */
alarm_event_t monitor_ack(void) { return alarm_ack(&alm); }

/* ------------------------------------------------------------------------ */
/* records                                                                  */
/* ------------------------------------------------------------------------ */
/*
 * Fill in a record with the current readings. Values that are not valid are
 * stored as 0 with their _ok flag = 0.
 */
void monitor_build_record(record_t *r)
{
    memset(r, 0, sizeof *r);
    r->seq = seq;
    clock_iso(r->time, sizeof r->time);
    strncpy(r->device, device_id(), sizeof r->device - 1u);
    r->session   = session_no;
    r->bpm_ok    = hr.valid;
    r->bpm_x10   = hr.valid ? hr.bpm_x10 : 0u;
    r->pnn50_ok  = (uint8_t)(pnn.valid && hr.valid);
    r->pnn50_x10 = r->pnn50_ok ? pnn.pnn50_x10 : 0u;
    r->alarm     = alm.active;
    r->cause     = (alm.active || alm.acked) ? (uint8_t)alm.cause : (uint8_t)CAUSE_NONE;
    r->clock_ok  = clock_is_set();
}

/* once a second while running: send live, store every INTERVAL-th measurement */
static void record_task(void)
{
    record_t r;
    char csv[RECORD_LINE_MAX], json[RECORD_LINE_MAX];

    seq++;
    monitor_build_record(&r);
    /* send it live to every logged-in port with LIVE on */
    commands_broadcast_record(&r);

    /* only every INTERVAL-th record is stored, and only if a session file is open */
    if (!storage_session_open() || (seq % cfg.interval_s) != 0u) return;
    if (cfg.format != FMT_JSON) record_to_csv(&r, csv, sizeof csv);
    if (cfg.format != FMT_CSV)  record_to_json(&r, json, sizeof json);
    if (!storage_append(cfg.format != FMT_JSON ? csv : NULL,
                        cfg.format != FMT_CSV  ? json : NULL)) {
        sd_error = 1u;
        commands_broadcast("EVT SD_ERROR storing stopped (card removed or full)");
        return;
    }
    /* COUNT reached: close the files but keep measuring and sending live data */
    if (cfg.max_records > 0u && storage_session_records() >= cfg.max_records) {
        char msg[64];
        storage_close_session();
        log_full = 1u;
        snprintf(msg, sizeof msg, "EVT LOG_FULL %lu records stored, still measuring",
                 (unsigned long)cfg.max_records);
        commands_broadcast(msg);
    }
}

/* Send an EVT line for an alarm event to the serial ports and the bench view. */
static void report_alarm_event(alarm_event_t ev)
{
    char msg[96];
    switch (ev) {
    case ALARM_EV_RAISED:
        snprintf(msg, sizeof msg, "EVT ALARM %s %u.%u%s", alarm_cause_text(alm.cause),
                 (unsigned)(alm.value_x10 / 10u), (unsigned)(alm.value_x10 % 10u),
                 alm.cause == ALARM_CAUSE_PNN50_LOW ? " %" : " BPM");
        break;
    case ALARM_EV_ACKED:   snprintf(msg, sizeof msg, "EVT ALARM_ACK silenced until back in range"); break;
    case ALARM_EV_CLEARED: snprintf(msg, sizeof msg, "EVT ALARM_CLEAR back in range"); break;
    default: return;
    }
    commands_broadcast(msg);
    dbg_event(msg);
}

/* ------------------------------------------------------------------------ */
/* per-sample processing: beat detection, pNN50, alarm inputs               */
/* ------------------------------------------------------------------------ */
/*
 * Runs for every sample taken from the queue (100 per second): beat detection,
 * then pNN50, then the alarm inputs.
 */
static void sample_task(const sample_t *s)
{
    bpm_event_t ev = bpm_update(&hr, s->code[CH_PPG], s->t_ms);
    last_sample_ms = s->t_ms;

    /* pNN50: only intervals accepted while BPM is valid; anything else breaks the
     * chain so that a missed or rejected beat never forms a false pair */
    if (ev == BPM_EVENT_BEAT && hr.valid)           pnn50_add_ibi(&pnn, hr.last_ibi_ms, s->t_ms);
    else if (ev != BPM_EVENT_NONE || !hr.valid)     pnn50_break(&pnn);

    /* flash the green LED on each beat and check the new BPM against the limits */
    if (ev == BPM_EVENT_BEAT) {
        led_green_beat(millis());
        if (running && hr.valid) alarm_update_bpm(&alm, hr.bpm_x10);
    }
    dbg_sample(s, ev);

    /* every 5 s a new pNN50 is ready: check it against the pNN50 limit */
    if (pnn50_update(&pnn, s->t_ms)) {
        if (running) alarm_update_pnn50(&alm, (uint8_t)(pnn.valid && hr.valid), pnn.pnn50_x10);
        dbg_pnn50();
    }
}

/* ------------------------------------------------------------------------ */
/*
 * Called every pass of loop(). Order: buttons, sampling on/off, process the
 * queued samples, alarm, records, then LEDs and buzzer.
 */
void monitor_poll(uint32_t now)
{
    sample_t s;
    char msg[96];
    uint8_t beats_active;

    /* buttons */
    /* SW2 toggles between STOPPED and RUNNING */
    if (button_pressed(BTN_START, now)) {
        if (running) {
            monitor_stop();
            commands_broadcast("EVT STOPPED (button)");
            dbg_event("> STOP (button)");
        } else {
            monitor_start(msg, sizeof msg);
            commands_broadcast("EVT STARTED (button)");
            dbg_event(msg);
        }
    }
    /* SW3 silences the alarm */
    if (button_pressed(BTN_ACK, now)) {
        alarm_event_t ev = monitor_ack();
        if (ev == ALARM_EV_NONE) dbg_event("> no active alarm");
        report_alarm_event(ev);
    }

    /* sampling runs while measuring, or while a bench view needs it */
    if (!running) {
        if (dbg_wants_sampling() && !sampler_running()) { sampler_start(); bpm_init(&hr, polarity); }
        if (!dbg_wants_sampling() && sampler_running()) sampler_stop();
    }
    sampler_all_channels(dbg_wants_all_channels());

    /* drain the sample queue (normally 1 sample; more after a slow SD write) */
    while (sampler_get(&s)) sample_task(&s);

    if (running) {
        /* alarm first, and the buzzer switched straight away, so a slow SD write in
         * record_task() below can never delay the alarm (D07: 100 ms deadline) */
        {
            alarm_event_t ev = alarm_tick(&alm, hr.valid, now);
            buzzer_set((uint8_t)(alarm_buzzer_wanted(&alm, now) || (int32_t)(beep_until - now) > 0));
            if (ev != ALARM_EV_NONE) report_alarm_event(ev);
        }
        /* once a second: live record and storage */
        if ((int32_t)(now - next_record_ms) >= 0) {
            next_record_ms += MONITOR_RECORD_MS;
            record_task();
        }
    }

    /* outputs (buzzer again: covers the stopped state and the start beep) */
    buzzer_set((uint8_t)(alarm_buzzer_wanted(&alm, now) || (int32_t)(beep_until - now) > 0));
    led_selftest_update(now);
    /*
     * red = alarm, amplifier off or SD error (SD error flashes); yellow = running but
     * no valid BPM; green = heartbeat flashes (handled in status_led.c)
     */
    led_auto(LED_RED, (uint8_t)(running && (alm.active || hr.status == BPM_STATUS_ANALOG_OFF ||
                                            (sd_error && (now / 250u) % 2u == 0u))));
    led_auto(LED_YELLOW, (uint8_t)(running && !hr.valid));
    beats_active = (uint8_t)(sampler_running() && hr.beats > 0u &&
                             (uint32_t)(last_sample_ms - hr.last_beat_ms) <= BPM_TIMEOUT_MS);
    led_green_update(now, beats_active);

    dbg_poll(now);
}

/* ------------------------------------------------------------------------ */
/* Snapshot of the current state for the INFO command. */
void monitor_status(monitor_status_t *st)
{
    st->running  = running;
    st->sd_ok    = storage_ok();
    st->sd_error = sd_error;
    st->session  = running ? session_no : 0u;
    st->stored   = storage_session_records();
    st->log_full = log_full;
    st->seq      = seq;
    st->overruns = sampler_overruns();
}

/* read-only access to the processing modules for INFO and the bench views */
const bpm_t   *monitor_bpm(void)   { return &hr; }
const pnn50_t *monitor_pnn(void)   { return &pnn; }
const alarm_t *monitor_alarm(void) { return &alm; }
int8_t         monitor_polarity(void) { return polarity; }

/* 'i' key: look for dips instead of rises at A0 (restarts BPM and pNN50) */
void monitor_invert_polarity(void)
{
    polarity = (int8_t)-polarity;
    bpm_init(&hr, polarity);
    pnn50_init(&pnn, millis());
}

/* 'z' key: sound the buzzer for 1 s */
void monitor_buzzer_test(uint32_t now) { beep_until = now + 1000u; }
