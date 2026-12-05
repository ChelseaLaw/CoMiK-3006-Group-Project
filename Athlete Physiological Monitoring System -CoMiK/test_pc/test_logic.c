/*
 * test_logic.c - PC unit tests for the plain-C modules (no Arduino needed)
 * ECNG3006 Group Project (CoMik)
 *
 * Build and run on a PC (from the project folder):
 *   gcc -Wall -Isrc test_pc/test_logic.c src/record.c src/settings.c src/alarm.c src/bpm.c -lm -o test_logic
 *   ./test_logic
 * Every line prints PASS or FAIL; the program returns 0 only if all pass.
 */
#include <stdio.h>
#include <string.h>
#include "record.h"
#include "settings.h"
#include "alarm.h"
#include "bpm.h"
#include <math.h>

/* test counters and the PASS/FAIL printer */
static int fails = 0, total = 0;

static void check(int cond, const char *name)
{
    total++;
    if (!cond) fails++;
    printf("%s  %s\n", cond ? "PASS" : "FAIL", name);
}

/* a known record used by the record tests */
static record_t sample_record(void)
{
    record_t r;
    memset(&r, 0, sizeof r);
    r.seq = 12; strcpy(r.time, "2026-11-25T14:03:22"); strcpy(r.device, "CMK-1A2B3C4D");
    r.session = 3; r.bpm_x10 = 723; r.bpm_ok = 1; r.pnn50_x10 = 235; r.pnn50_ok = 1;
    r.alarm = 0; r.cause = CAUSE_NONE; r.clock_ok = 1;
    return r;
}

/* record formats, CRC and damaged-line detection */
static void test_records(void)
{
    char csv[RECORD_LINE_MAX], json[RECORD_LINE_MAX], bad[RECORD_LINE_MAX];
    record_t r = sample_record(), back;

    check(crc16("123456789", 9) == 0x29B1, "CRC-16/CCITT-FALSE check value 29B1");

    record_to_csv(&r, csv, sizeof csv);
    record_to_json(&r, json, sizeof json);
    printf("      CSV : %s\n      JSON: %s\n", csv, json);

    check(record_check_line(csv, FMT_CSV, &back) == 1 && back.bpm_x10 == 723 && back.seq == 12,
          "CSV record reads back and verifies");
    check(record_check_line(json, FMT_JSON, &back) == 1 && back.pnn50_x10 == 235,
          "JSON record reads back and verifies");
    check(strcmp(strrchr(csv, ',') + 1, strstr(json, "\"crc\":\"") + 7) != 0 &&
          strncmp(strrchr(csv, ',') + 1, strstr(json, "\"crc\":\"") + 7, 4) == 0,
          "CSV and JSON carry the same CRC");

    strcpy(bad, csv); bad[strlen(bad) - 12] = '9';            /* change one digit */
    check(record_check_line(bad, FMT_CSV, &back) == 0, "changed digit in CSV is detected");
    strcpy(bad, json); *strstr(bad, "72.3") = '8';
    check(record_check_line(bad, FMT_JSON, &back) == 0, "changed BPM in JSON is detected");
    strcpy(bad, csv); bad[strlen(bad) / 2] = '\0';            /* power cut mid-line */
    check(record_check_line(bad, FMT_CSV, &back) == 0, "half-written CSV line is detected");
    strcpy(bad, json); bad[strlen(bad) - 5] = '\0';
    check(record_check_line(bad, FMT_JSON, &back) == 0, "half-written JSON line is detected");
    check(record_check_line(RECORD_CSV_HEADER, FMT_CSV, &back) == -1, "CSV header is not a record");
    check(record_check_line("# device=CMK-1 start=...", FMT_CSV, &back) == -1, "info line is not a record");

    strcpy(bad, csv); strcat(bad, "\r\n");
    check(record_check_line(bad, FMT_CSV, &back) == 1, "CRLF line ending accepted");

    r.alarm = 1; r.cause = CAUSE_PNN50_LOW; r.bpm_x10 = 2205; r.pnn50_x10 = 1000;
    record_to_json(&r, json, sizeof json);
    check(record_check_line(json, FMT_JSON, &back) == 1 && back.cause == CAUSE_PNN50_LOW &&
          back.bpm_x10 == 2205 && back.pnn50_x10 == 1000, "extreme values and alarm cause round-trip");
}

/* SET range checks and saving/loading the settings file */
static void test_settings(void)
{
    settings_t s, t;
    char text[SETTINGS_TEXT_MAX], err[64];

    settings_defaults(&s);
    check(s.bpm_lo == 70 && s.bpm_hi == 130 && s.pnn_lo_x10 == 50 && s.pnn_gate_bpm == 100,
          "defaults are the D07 limits");
    check(settings_set(&s, "interval", "10", err, sizeof err) && s.interval_s == 10, "SET INTERVAL 10");
    check(!settings_set(&s, "INTERVAL", "0", err, sizeof err) && s.interval_s == 10, "INTERVAL 0 rejected, value kept");
    check(settings_set(&s, "COUNT", "500", err, sizeof err) && s.max_records == 500, "SET COUNT 500");
    check(s.format == FMT_BOTH && s.output == FMT_TEXT, "defaults: store BOTH files, readable TEXT output");
    check(settings_set(&s, "FORMAT", "json", err, sizeof err) && s.format == FMT_JSON, "SET FORMAT JSON (JSON file only)");
    check(settings_set(&s, "FORMAT", "both", err, sizeof err) && s.format == FMT_BOTH, "SET FORMAT BOTH");
    check(!settings_set(&s, "FORMAT", "XML", err, sizeof err), "FORMAT XML rejected");
    check(!settings_set(&s, "FORMAT", "TEXT", err, sizeof err), "FORMAT TEXT rejected (TEXT is display only)");
    check(settings_set(&s, "OUTPUT", "csv", err, sizeof err) && s.output == FMT_CSV, "SET OUTPUT CSV");
    check(!settings_set(&s, "OUTPUT", "BOTH", err, sizeof err) && s.output == FMT_CSV, "OUTPUT BOTH rejected, value kept");
    s.format = FMT_CSV;
    check(!settings_set(&s, "BPMLO", "140", err, sizeof err), "BPMLO above BPMHI rejected");
    check(settings_set(&s, "PNNLO", "7.5", err, sizeof err) && s.pnn_lo_x10 == 75, "SET PNNLO 7.5");
    check(!settings_set(&s, "PNNLO", "7.55", err, sizeof err), "PNNLO with 2 decimals rejected");
    check(!settings_set(&s, "PIN", "12a4", err, sizeof err), "PIN with a letter rejected");
    check(settings_set(&s, "PIN", "246810", err, sizeof err) && strcmp(s.pin, "246810") == 0, "SET PIN 246810");
    check(!settings_set(&s, "SEQ", "5", err, sizeof err), "SEQ cannot be set by the user");
    check(settings_set(&s, "ADCOFS", "-12", err, sizeof err) && s.adc_offset == -12, "SET ADCOFS -12");

    s.save_seq = 7;
    settings_to_text(&s, text, sizeof text, 1u);
    check(settings_from_text(&t, text) && memcmp(&s, &t, sizeof s) == 0, "settings file round-trip");
    text[10] ^= 1;
    settings_defaults(&t);
    check(!settings_from_text(&t, text) && t.interval_s == 5, "damaged settings file rejected");
    settings_to_text(&s, text, sizeof text, 1u);
    text[strlen(text) / 2] = '\0';
    check(!settings_from_text(&t, text), "half-written settings file rejected");
    settings_to_text(&s, text, sizeof text, 0u);
    check(strstr(text, "246810") == NULL, "GET text does not show the PIN");
    check(strstr(text, "FORMAT=CSV") && strstr(text, "OUTPUT=CSV"), "GET shows FORMAT and OUTPUT");

    /* settings file written by firmware 1.0: FORMAT=JSON there meant the output look,
     * so it must not switch storage to JSON-only */
    {
        const char *body = "INTERVAL=7\nCOUNT=0\nFORMAT=JSON\nBPMLO=70\nBPMHI=130\n";
        char old[SETTINGS_TEXT_MAX];
        snprintf(old, sizeof old, "%sCRC=%04X\n", body, (unsigned)crc16(body, strlen(body)));
        check(settings_from_text(&t, old) && t.interval_s == 7 && t.format == FMT_BOTH &&
              t.output == FMT_TEXT, "old 1.0 settings file loads; its FORMAT line is ignored");
    }
}

/* readable TEXT output */
static void test_readable(void)
{
    char line[RECORD_LINE_MAX], csv[RECORD_LINE_MAX];
    record_t r = sample_record();

    record_to_text(&r, FMT_TEXT, line, sizeof line);
    record_to_csv(&r, csv, sizeof csv);
    printf("      TEXT: %s\n", line);
    check(strstr(line, "72.3") && strstr(line, "23.5 %") && strstr(line, "14:03:22") &&
          strstr(line, "OK"), "TEXT line shows time, BPM, pNN50 and state");
    check(strstr(line, csv + strlen(csv) - 4) != NULL, "TEXT line carries the same CRC as the CSV");

    r.bpm_ok = 0; r.bpm_x10 = 0; r.pnn50_ok = 0; r.pnn50_x10 = 0; r.clock_ok = 0;
    record_to_text(&r, FMT_TEXT, line, sizeof line);
    printf("      TEXT: %s\n", line);
    check(strstr(line, "--.-") && strstr(line, "NO VALID PULSE") && !strstr(line, " 0.0"),
          "invalid readings shown as --.- (not 0.0)");
    check(strstr(line, "14:03:22?") != NULL, "unset clock marked with ?");

    r = sample_record(); r.alarm = 1; r.cause = CAUSE_BPM_HIGH; r.bpm_x10 = 1352;
    record_to_text(&r, FMT_TEXT, line, sizeof line);
    printf("      TEXT: %s\n", line);
    check(strstr(line, "ALARM BPM_HIGH") != NULL, "alarm shown in TEXT line");
    r.alarm = 0;
    record_to_text(&r, FMT_TEXT, line, sizeof line);
    check(strstr(line, "silenced BPM_HIGH") != NULL, "acknowledged alarm shown as silenced");
}

/* alarm rules from decision D07 */
static void test_alarm(void)
{
    alarm_t a;
    uint32_t t = 1000;

    alarm_init(&a);                                  /* 70-130, UNC 3, pNN50 < 5 % at <= 100 */

    alarm_update_bpm(&a, 1320);                      /* 132 BPM: inside 130 + 3 */
    alarm_update_bpm(&a, 1330);
    check(alarm_tick(&a, 1, t) == ALARM_EV_NONE, "132-133 BPM within uncertainty band: no alarm");

    alarm_update_bpm(&a, 1340);
    check(alarm_tick(&a, 1, t += 500) == ALARM_EV_NONE, "first beat above 133: not yet");
    alarm_update_bpm(&a, 1350);
    check(alarm_tick(&a, 1, t += 500) == ALARM_EV_RAISED && a.cause == ALARM_CAUSE_BPM_HIGH,
          "second beat above 133: BPM HIGH alarm");
    check(alarm_buzzer_wanted(&a, 0) == 1 && alarm_buzzer_wanted(&a, 250) == 0, "buzzer 250 ms on/off");
    check(alarm_ack(&a) == ALARM_EV_ACKED && !a.active, "acknowledge silences");
    alarm_update_bpm(&a, 1360);
    check(alarm_tick(&a, 1, t += 500) == ALARM_EV_NONE && !a.active, "stays silent while still high");
    alarm_tick(&a, 0, t += 500);                     /* finger lifted: signal invalid */
    alarm_update_bpm(&a, 1360); alarm_update_bpm(&a, 1360);
    check(alarm_tick(&a, 1, t += 500) == ALARM_EV_NONE, "lost signal does not re-arm an acknowledged alarm");
    alarm_update_bpm(&a, 800);
    alarm_tick(&a, 1, t += 500);                     /* valid and in range: re-armed */
    alarm_update_bpm(&a, 1400); alarm_update_bpm(&a, 1400);
    check(alarm_tick(&a, 1, t += 500) == ALARM_EV_RAISED, "new excursion after recovery alarms again");
    alarm_update_bpm(&a, 900);
    check(alarm_tick(&a, 1, t += 9000) == ALARM_EV_NONE, "not cleared before 10 s");
    check(alarm_tick(&a, 1, t += 1500) == ALARM_EV_CLEARED, "cleared 10 s after last out-of-range");

    alarm_reset(&a);
    alarm_update_bpm(&a, 660); alarm_update_bpm(&a, 660);
    check(alarm_tick(&a, 1, t += 500) == ALARM_EV_RAISED && a.cause == ALARM_CAUSE_BPM_LOW,
          "66 BPM (below 70 - 3): BPM LOW alarm");

    /* pNN50 rule (D07) */
    alarm_reset(&a);
    alarm_update_bpm(&a, 900);                       /* 90 BPM, below the 100 gate */
    alarm_update_pnn50(&a, 1, 30);
    check(alarm_tick(&a, 1, t += 5000) == ALARM_EV_NONE, "one low pNN50 update: not yet");
    alarm_update_pnn50(&a, 1, 30);
    check(alarm_tick(&a, 1, t += 5000) == ALARM_EV_RAISED && a.cause == ALARM_CAUSE_PNN50_LOW,
          "two low pNN50 updates at 90 BPM: PNN50 LOW alarm");

    alarm_reset(&a);
    alarm_update_bpm(&a, 1200);                      /* 120 BPM: above the gate */
    alarm_update_pnn50(&a, 1, 30); alarm_update_pnn50(&a, 1, 30);
    check(alarm_tick(&a, 1, t += 5000) == ALARM_EV_NONE, "low pNN50 at 120 BPM ignored (gate 100)");

    alarm_reset(&a);
    alarm_update_bpm(&a, 900);
    alarm_update_pnn50(&a, 0, 30); alarm_update_pnn50(&a, 0, 30);
    check(alarm_tick(&a, 1, t += 5000) == ALARM_EV_NONE, "invalid pNN50 never alarms");

    alarm_reset(&a);
    alarm_set_limits(&a, 70, 130, 3, 0, 0, 100);     /* PNNLO 0 = off */
    alarm_update_bpm(&a, 900);
    alarm_update_pnn50(&a, 1, 0); alarm_update_pnn50(&a, 1, 0);
    check(alarm_tick(&a, 1, t += 5000) == ALARM_EV_NONE, "PNNLO 0 turns the pNN50 alarm off");
}

/* synthetic PPG pulse at a fixed rate into bpm_update(): returns the final state */
static bpm_t run_pulse(double bpm, uint32_t seconds)
{
    bpm_t b;
    uint32_t n, total_n = seconds * 100u;
    double period_s = 60.0 / bpm;
    bpm_init(&b, 1);
    for (n = 0; n < total_n; n++) {
        double t = n * 0.01, ph = fmod(t, period_s) / period_s;
        double pulse = exp(-pow((ph - 0.2) / 0.06, 2.0));      /* one sharp peak per beat */
        bpm_update(&b, (uint16_t)(2048.0 + 300.0 * pulse), n * 10u);
    }
    return b;
}

/* D06/D07: slow rates must still be measured so the real 45 BPM limit can alarm */
static void test_slow_bpm(void)
{
    alarm_t a;
    bpm_t b = run_pulse(35.0, 40);
    check(b.valid && b.bpm_x10 >= 340 && b.bpm_x10 <= 360, "35 BPM measured (IBI 1714 ms accepted)");
    b = run_pulse(60.0, 30);
    check(b.valid && b.bpm_x10 >= 590 && b.bpm_x10 <= 610, "60 BPM measured");
    alarm_init(&a);
    alarm_set_limits(&a, 45, 200, 3, 50, 0, 100);   /* real limits (D07) */
    b = run_pulse(35.0, 40);
    alarm_update_bpm(&a, b.bpm_x10); alarm_update_bpm(&a, b.bpm_x10);
    check(alarm_tick(&a, b.valid, 1000) == ALARM_EV_RAISED && a.cause == ALARM_CAUSE_BPM_LOW,
          "35 BPM with real limits 45/200: BPM LOW alarm");
}

int main(void)
{
    printf("--- record formats and CRC ---\n");
    test_records();
    printf("--- readable TEXT output ---\n");
    test_readable();
    printf("--- settings ---\n");
    test_settings();
    printf("--- alarm rules ---\n");
    test_alarm();
    printf("--- slow heart rates ---\n");
    test_slow_bpm();
    printf("\n%d of %d tests passed\n", total - fails, total);
    return fails ? 1 : 0;
}
