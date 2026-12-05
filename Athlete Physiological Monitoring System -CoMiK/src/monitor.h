/*
 * monitor.h - The athlete monitor's main controller (plain C)
 * ECNG3006 Group Project (CoMik)
 *
 * Two states:
 *   STOPPED  (not measuring) - IR emitter, sampling timer and buzzer off, SD files closed,
 *            CPU sleeps between interrupts, green LED blinks briefly every 3 s.
 *            Stored data can be listed and read; settings can be changed. (Q6, Q7, Q8)
 *   RUNNING  (measuring) - 100 samples/s, BPM on every beat, pNN50 every 5 s, alarm
 *            checks, one measurement per second sent live, every INTERVAL-th measurement
 *            stored on the SD card in CSV and JSON. (Q2, Q3, Q4, Q5)
 * START/STOP comes from the SW2 button or the START / STOP commands.
 *
 * Measurement numbering: seq = seconds since START. A stored record has the same seq,
 * time and CRC as the live line sent at that moment, so the two can be matched.
 *
 * Task timing (cyclic executive in loop(), see main.cpp):
 *   TC3 interrupt   every 10 ms   read ADC, queue the sample          (~40 us)
 *   sample task     every loop    filter + beat detection per sample  (< 10 ms deadline)
 *   pNN50 task      every 5 s     recompute pNN50, pNN50 alarm check
 *   record task     every 1 s     build record, send live, store every INTERVAL s
 *   alarm task      every loop    raise / clear, buzzer pattern, LEDs
 *   command task    every loop    serial input, one command per line
 */
#ifndef MONITOR_H
#define MONITOR_H

#include <stdint.h>
#include <stddef.h>
#include "settings.h"
#include "bpm.h"
#include "pnn50.h"
#include "alarm.h"
#include "record.h"

#ifdef __cplusplus
extern "C" {
#endif

/* one record is built every second while running */
#define MONITOR_RECORD_MS  1000u    /* one measurement (live record) per second */

typedef struct {                    /* snapshot for the INFO command */
    uint8_t  running;
    uint8_t  sd_ok;
    uint8_t  sd_error;              /* a write failed during this session       */
    uint16_t session;               /* 0 = not storing                          */
    uint32_t stored;                /* records stored this session              */
    uint8_t  log_full;              /* COUNT reached: storing stopped           */
    uint32_t seq;                   /* measurements since START                 */
    uint32_t overruns;              /* samples lost (queue full)                */
} monitor_status_t;

/* set everything up at power-up / run once per loop */
void   monitor_init(void);
void   monitor_poll(uint32_t now_ms);

/* START / STOP. monitor_start returns 1 and a short message (session number or
 * "no SD card, not storing"); 0 if already running. */
uint8_t monitor_start(char *msg, size_t size);
void    monitor_stop(void);
uint8_t monitor_running(void);

/* settings: change (checked, saved on the SD card, applied), read */
int               monitor_set(const char *key, const char *value, char *msg, size_t size);
const settings_t *monitor_settings(void);

/* One-line start-up readiness report; returns 1 if sessions will be stored. */
uint8_t monitor_ready_report(char *msg, size_t size);

alarm_event_t monitor_ack(void);                 /* SW3 button / ACK command */
void          monitor_status(monitor_status_t *st);

/* read-only access for INFO and the bench views */
const bpm_t   *monitor_bpm(void);
const pnn50_t *monitor_pnn(void);
const alarm_t *monitor_alarm(void);
void           monitor_build_record(record_t *r);

/* bench helpers (USB debug keys) */
void    monitor_invert_polarity(void);
int8_t  monitor_polarity(void);
void    monitor_buzzer_test(uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif /* MONITOR_H */
