/*
 * bpm.h - Pulse rate (BPM) from the A0 pulse signal (plain C)
 * ECNG3006 Group Project (CoMik)
 *
 * Call bpm_update() once for every A0 sample (100 samples/s). It:
 *   1. removes the DC level (high-pass, ~0.5 Hz) and smooths (low-pass, ~4.6 Hz),
 *   2. finds each beat as a peak above an adaptive threshold (50 % of the recent
 *      signal size) that rises at least 12 codes above the trough before it, and is
 *      at least 273 ms after the previous peak (220 BPM limit). A peak 150-273 ms after
 *      the last is a reject; one closer than 150 ms is ripple on the same beat and ignored,
 *   3. measures the inter-beat interval (IBI) between beats, with sub-sample timing,
 *   4. accepts an IBI only if it is 273-2000 ms (30-220 BPM) and within 30 % of the
 *      previous one (first beats) or of the median of the last 5 accepted IBIs,
 *   5. BPM = 60000 / mean of the last (up to) 4 accepted IBIs, reported as valid only
 *      after 3 consistent IBIs in a row (so random noise peaks are not reported).
 * BPM becomes invalid if no beat is accepted for 3 s, or if A0 is clipped or the
 * amplifier is off. Every threshold here is a proposed value to tune on real data.
 */
#ifndef BPM_H
#define BPM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* tuning values for the beat detector (see the list above for what each step does) */
#define BPM_IBI_MIN_MS     273u      /* 220 BPM                                    */
#define BPM_ENV_CAP        2.0f      /* threshold envelope limited to 2x a normal beat once BPM is valid */
#define BPM_SEARCH_MS      1500u     /* no peak for this long -> threshold decays fast */
#define BPM_SAME_BEAT_MS   150u      /* peak closer than this = ripple on the same beat, ignored;
                                        150-273 ms = too fast, rejected (BPM-3 fix)  */
#define BPM_IBI_MAX_MS     2000u     /* 30 BPM: keeps the 45 BPM alarm (45-3=42) working well below the limit */
#define BPM_TIMEOUT_MS     3000u     /* no accepted beat for this long -> invalid  */
#define BPM_AVG_BEATS      4u        /* BPM averaged over this many IBIs           */
#define BPM_HIST           8u        /* IBI history kept for the median test       */
#define BPM_MEDIAN_N       5u
#define BPM_TOLERANCE_PCT  30u       /* max deviation from the median              */
#define BPM_MIN_PEAK       6.0f      /* peak must be this far above zero, codes    */
#define BPM_MIN_RISE       12.0f     /* peak minus preceding trough, codes (~10 mV) */
#define BPM_CONFIRM        3u        /* consistent IBIs needed before BPM is valid */
#define BPM_CLIP_LO        40u       /* A0 codes treated as clipped                */
#define BPM_CLIP_HI        4055u
#define BPM_ANALOG_OFF     990u      /* A0 DC below 0.8 V -> amplifier unpowered   */

typedef enum {
    BPM_STATUS_SETTLING = 0,         /* filters starting up / no beats yet          */
    BPM_STATUS_OK,                   /* valid BPM                                   */
    BPM_STATUS_NO_BEAT,              /* no accepted beat in the last 3 s            */
    BPM_STATUS_CLIPPED,              /* A0 at the ADC limit                         */
    BPM_STATUS_ANALOG_OFF            /* A0 DC too low: amplifier off / not wired    */
} bpm_status_t;

typedef enum {
    BPM_EVENT_NONE = 0,
    BPM_EVENT_BEAT,                  /* beat detected and its IBI accepted          */
    BPM_EVENT_REJECTED               /* beat detected but its IBI failed the tests  */
} bpm_event_t;

typedef struct {
    /* --- settings --- */
    int8_t   sign;                   /* +1: beat = rise at A0, -1: beat = dip       */

    /* --- filter state --- */
    float    x_prev, hp, lp, env, dc;
    float    z1, z2;                 /* previous two filtered samples               */
    float    trough;                 /* lowest filtered value since the last peak   */
    float    pk;                     /* typical height of accepted beats (filtered)  */
    uint32_t last_det_ms;            /* time of the last peak above the threshold   */
    uint32_t t1;                     /* time of z1                                  */
    uint32_t n_samples;

    /* --- beat state --- */
    uint8_t  have_peak;
    uint32_t last_peak_x10;          /* time of the last detected peak, 0.1 ms      */
    uint16_t ibi[BPM_HIST];          /* accepted IBIs, ms (ring)                    */
    uint8_t  ibi_head, ibi_count;
    uint8_t  reject_run;
    uint32_t last_beat_ms;

    /* --- results (read these) --- */
    uint16_t bpm_x10;                /* averaged BPM x10 (723 = 72.3 BPM)           */
    uint16_t inst_bpm_x10;           /* BPM from the latest IBI alone, x10          */
    uint16_t last_ibi_ms;            /* latest detected IBI (accepted or not)       */
    uint8_t  valid;                  /* 1 = bpm_x10 can be trusted                  */
    bpm_status_t status;
    uint32_t beats, rejects;         /* counters since bpm_init                     */
    float    filtered;               /* latest filtered sample (for display)        */
    float    threshold;              /* current detection threshold (for display)   */
} bpm_t;

void         bpm_init(bpm_t *b, int8_t sign);
bpm_event_t  bpm_update(bpm_t *b, uint16_t a0_code, uint32_t t_ms);
const char  *bpm_status_text(bpm_status_t s);

#ifdef __cplusplus
}
#endif

#endif /* BPM_H */