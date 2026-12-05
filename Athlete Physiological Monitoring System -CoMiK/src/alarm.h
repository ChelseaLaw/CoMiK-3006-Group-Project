/*
 * alarm.h - Out-of-range alarm for BPM and pNN50 (plain C, no Arduino calls)
 * ECNG3006 Group Project (CoMik) - requirement Q5
 *
 * Rules (limits come from the settings, see settings.h; defaults are decision D07):
 *   BPM    out of range if BPM < BPMLO - UNC or BPM > BPMHI + UNC.
 *          UNC is the BPM measurement uncertainty, so a reading that is only "outside"
 *          because of measurement error does not sound the alarm.
 *          Confirmed by ALARM_BPM_CONFIRM consecutive beats (one bad beat cannot alarm).
 *   pNN50  out of range if pNN50 < PNNLO - PNNUNC while BPM <= PNNGATE.
 *          (pNN50 naturally falls during hard exercise, so it is only checked at lower
 *          heart rates.) Only valid pNN50 values count. Confirmed by
 *          ALARM_PNN_CONFIRM consecutive 5-second updates. PNNLO = 0 turns it off.
 *   Raise  when either is confirmed out of range: buzzer + red LED.
 *   Ack    (SW3 button, or ACK command) silences the alarm until the readings have been
 *          valid and back in range; a later excursion alarms again.
 *   Clear  automatically after ALARM_CLEAR_MS with nothing out of range.
 *   Losing the signal (no valid BPM) stops new out-of-range decisions but does not
 *   re-arm an acknowledged alarm.
 */
#ifndef ALARM_H
#define ALARM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* alarm timing values (decision D07) */
#define ALARM_BPM_CONFIRM   2u       /* consecutive out-of-range beats              */
#define ALARM_PNN_CONFIRM   2u       /* consecutive out-of-range pNN50 updates      */
#define ALARM_CLEAR_MS      10000u   /* in range this long -> alarm clears          */
#define ALARM_BEEP_MS       250u     /* buzzer pattern: 250 ms on / 250 ms off      */

typedef enum {                       /* same order as CAUSE_ in record.h            */
    ALARM_CAUSE_NONE = 0,
    ALARM_CAUSE_BPM_LOW,
    ALARM_CAUSE_BPM_HIGH,
    ALARM_CAUSE_PNN50_LOW
} alarm_cause_t;

typedef enum {
    ALARM_EV_NONE = 0,
    ALARM_EV_RAISED,                 /* alarm started: buzzer + red LED             */
    ALARM_EV_ACKED,                  /* silenced by the user                        */
    ALARM_EV_CLEARED                 /* back in range for ALARM_CLEAR_MS            */
} alarm_event_t;

typedef struct {
    /* limits */
    uint16_t bpm_lo, bpm_hi, unc_bpm;            /* BPM                             */
    uint16_t pnn_lo_x10, pnn_unc_x10;            /* pNN50 x10, pnn_lo_x10 0 = off   */
    uint16_t pnn_gate_bpm;                       /* pNN50 checked only at/below this */
    /* state */
    uint8_t  active;                 /* 1 = buzzer sounding, red LED on             */
    uint8_t  acked;                  /* 1 = silenced until back in range            */
    uint8_t  bpm_out, pnn_out;       /* confirmed out-of-range states               */
    uint8_t  bpm_count, pnn_count;   /* consecutive out-of-range values             */
    uint16_t last_bpm_x10;           /* latest valid BPM (for the pNN50 gate)       */
    alarm_cause_t cause;             /* reason for the current / last alarm         */
    uint16_t value_x10;              /* the value that caused it (BPM or pNN50, x10) */
    uint32_t last_out_ms;            /* last time something was out of range        */
} alarm_t;

/* functions (see alarm.c) */
void          alarm_init(alarm_t *a);
void          alarm_set_limits(alarm_t *a, uint16_t bpm_lo, uint16_t bpm_hi, uint16_t unc_bpm,
                               uint16_t pnn_lo_x10, uint16_t pnn_unc_x10, uint16_t pnn_gate_bpm);
void          alarm_update_bpm(alarm_t *a, uint16_t bpm_x10);   /* each valid BPM value */
void          alarm_update_pnn50(alarm_t *a, uint8_t valid, uint16_t pnn50_x10); /* every 5 s */
alarm_event_t alarm_tick(alarm_t *a, uint8_t bpm_valid, uint32_t now_ms);  /* every loop  */
alarm_event_t alarm_ack(alarm_t *a);
void          alarm_reset(alarm_t *a);       /* measuring stopped: everything off      */
uint8_t       alarm_buzzer_wanted(const alarm_t *a, uint32_t now_ms);
const char   *alarm_cause_text(alarm_cause_t c);

#ifdef __cplusplus
}
#endif

#endif /* ALARM_H */
