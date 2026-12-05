/*
 * alarm.c - Out-of-range alarm for BPM and pNN50 (plain C). See alarm.h.
 */
#include "alarm.h"

/* Start with the default bench limits (70-130 BPM, UNC 3, pNN50 5 %, gate 100 BPM). */
void alarm_init(alarm_t *a)
{
    alarm_set_limits(a, 70u, 130u, 3u, 50u, 0u, 100u);
    alarm_reset(a);
}

/* Copy the limits from the settings (called whenever a setting changes). */
void alarm_set_limits(alarm_t *a, uint16_t bpm_lo, uint16_t bpm_hi, uint16_t unc_bpm,
                      uint16_t pnn_lo_x10, uint16_t pnn_unc_x10, uint16_t pnn_gate_bpm)
{
    a->bpm_lo = bpm_lo;
    a->bpm_hi = bpm_hi;
    a->unc_bpm = unc_bpm;
    a->pnn_lo_x10 = pnn_lo_x10;
    a->pnn_unc_x10 = pnn_unc_x10;
    a->pnn_gate_bpm = pnn_gate_bpm;
}

/* Clear all alarm state (used at START and STOP). */
void alarm_reset(alarm_t *a)
{
    a->active = a->acked = 0u;
    a->bpm_out = a->pnn_out = 0u;
    a->bpm_count = a->pnn_count = 0u;
    a->last_bpm_x10 = 0u;
    a->cause = ALARM_CAUSE_NONE;
    a->value_x10 = 0u;
    a->last_out_ms = 0u;
}

const char *alarm_cause_text(alarm_cause_t c)
{
    switch (c) {
    case ALARM_CAUSE_BPM_LOW:   return "BPM_LOW";
    case ALARM_CAUSE_BPM_HIGH:  return "BPM_HIGH";
    case ALARM_CAUSE_PNN50_LOW: return "PNN50_LOW";
    default:                    return "none";
    }
}

/*
 * Called on every accepted beat while BPM is valid. Values are x10, so the
 * limits are multiplied by 10 too. UNC widens the limits on both sides.
 */
void alarm_update_bpm(alarm_t *a, uint16_t bpm_x10)
{
    uint32_t hi = ((uint32_t)a->bpm_hi + a->unc_bpm) * 10u;
    uint32_t lo = (a->bpm_lo > a->unc_bpm) ? ((uint32_t)a->bpm_lo - a->unc_bpm) * 10u : 0u;

    a->last_bpm_x10 = bpm_x10;
    /* outside the limits: count it, and only call it 'out' after ALARM_BPM_CONFIRM in a row */
    if (bpm_x10 > hi || bpm_x10 < lo) {
        if (a->bpm_count < 255u) a->bpm_count++;
        if (a->bpm_count >= ALARM_BPM_CONFIRM) {
            a->bpm_out = 1u;
            if (!a->active) {                         /* remember what triggered it */
                a->cause = (bpm_x10 > hi) ? ALARM_CAUSE_BPM_HIGH : ALARM_CAUSE_BPM_LOW;
                a->value_x10 = bpm_x10;
            }
        }
    } else {
        a->bpm_count = 0u;
        a->bpm_out = 0u;
    }
}

/*
 * Called every 5 s with the new pNN50. It only counts as low if the value is
 * valid, the pNN50 alarm is on (PNNLO > 0) and BPM is at or below PNNGATE.
 */
void alarm_update_pnn50(alarm_t *a, uint8_t valid, uint16_t pnn50_x10)
{
    uint16_t lo = (a->pnn_lo_x10 > a->pnn_unc_x10) ? (uint16_t)(a->pnn_lo_x10 - a->pnn_unc_x10) : 0u;
    uint8_t  gated_in = (uint8_t)(a->last_bpm_x10 > 0u &&
                                  a->last_bpm_x10 <= (uint32_t)a->pnn_gate_bpm * 10u);

    if (valid && a->pnn_lo_x10 > 0u && gated_in && pnn50_x10 < lo) {
        if (a->pnn_count < 255u) a->pnn_count++;
        if (a->pnn_count >= ALARM_PNN_CONFIRM) {
            a->pnn_out = 1u;
            if (!a->active && !a->bpm_out) {
                a->cause = ALARM_CAUSE_PNN50_LOW;
                a->value_x10 = pnn50_x10;
            }
        }
    } else {
        a->pnn_count = 0u;
        a->pnn_out = 0u;
    }
}

/*
 * Called every loop. Decides when the alarm starts and when it clears, and
 * returns an event so the caller can report it.
 */
alarm_event_t alarm_tick(alarm_t *a, uint8_t bpm_valid, uint32_t now_ms)
{
    uint8_t out;

    if (!bpm_valid) {                 /* no valid BPM: nothing can be judged out of range */
        a->bpm_out = a->pnn_out = 0u;
        a->bpm_count = a->pnn_count = 0u;
        a->last_bpm_x10 = 0u;
    }
    /* out = 1 if either BPM or pNN50 is confirmed out of range */
    out = (uint8_t)(a->bpm_out || a->pnn_out);

    if (out) {
        a->last_out_ms = now_ms;
        if (!a->active && !a->acked) {
            a->active = 1u;
            return ALARM_EV_RAISED;
        }
    } else {
        if (bpm_valid) a->acked = 0u;  /* valid and in range: re-arm for the next excursion */
        if (a->active && (now_ms - a->last_out_ms) >= ALARM_CLEAR_MS) {
            a->active = 0u;
            return ALARM_EV_CLEARED;
        }
    }
    return ALARM_EV_NONE;
}

/* SW3 button or ACK command: silence the alarm that is sounding now. */
alarm_event_t alarm_ack(alarm_t *a)
{
    if (!a->active) return ALARM_EV_NONE;
    a->active = 0u;
    a->acked = 1u;
    return ALARM_EV_ACKED;
}

/* 1 when the buzzer should be on: 250 ms on, 250 ms off while the alarm is active */
uint8_t alarm_buzzer_wanted(const alarm_t *a, uint32_t now_ms)
{
    return (uint8_t)(a->active && ((now_ms / ALARM_BEEP_MS) % 2u == 0u));
}
