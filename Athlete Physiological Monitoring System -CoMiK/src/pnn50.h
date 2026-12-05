/*
 * pnn50.h - pNN50 heart-rate-variability metric (plain C, no Arduino calls)
 * ECNG3006 Group Project (CoMik)
 *
 * pNN50 = percentage of successive inter-beat intervals (IBIs) that differ by more than
 * 50 ms:
 *              number of pairs with |IBI[i] - IBI[i-1]| > 50 ms
 *   pNN50 = ---------------------------------------------------- x 100 %
 *              number of successive pairs in the window
 *
 * Rules used here (proposed values, to be confirmed by the group):
 *   - only IBIs accepted by the beat detector while BPM is valid are used;
 *   - a pair is only formed from two IBIs that follow each other directly; a rejected
 *     beat, lost signal or restart breaks the chain (pnn50_break), so a missed beat can
 *     never create a false "difference";
 *   - rolling window: pairs whose later beat is within the last 30 s (a 60 s window
 *     would give finer steps; with 20 pairs each pair moves pNN50 by 5 points);
 *   - recalculated every 5 s; reported as valid only with at least 20 pairs
 *     (a 30 s window holds about 20 pairs at 40 BPM, 35 at 70 BPM, 65 at 130 BPM).
 * Because the pulse is optical (not ECG), the result is a pulse-derived estimate:
 * beat-timing jitter from a weak or noisy pulse inflates pNN50.
 */
#ifndef PNN50_H
#define PNN50_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* pNN50 settings (decision D03: 30 s window, at least 20 pairs, every 5 s) */
#define PNN50_THRESHOLD_MS  50u      /* the "50" in pNN50                        */
#define PNN50_WINDOW_MS     30000u   /* rolling window                          */
#define PNN50_UPDATE_MS     5000u    /* recalculation interval                   */
#define PNN50_MIN_PAIRS     20u      /* fewer pairs -> result not valid          */
#define PNN50_MAX_PAIRS     128u     /* > 30 s at 220 BPM (110 pairs)            */

typedef struct {
    /* pair history (ring buffer) */
    uint32_t t_ms[PNN50_MAX_PAIRS];  /* time of the later beat of each pair      */
    uint16_t diff_ms[PNN50_MAX_PAIRS];/* |IBI[i] - IBI[i-1]|                     */
    uint16_t head, count;
    /* chain state */
    uint16_t prev_ibi_ms;
    uint8_t  have_prev;
    /* results (read these) */
    uint16_t pnn50_x10;              /* pNN50 x10 (235 = 23.5 %)                 */
    uint16_t pairs;                  /* pairs in the window at the last update   */
    uint16_t over;                   /* of those, how many differed by > 50 ms   */
    uint8_t  valid;                  /* 1 = at least PNN50_MIN_PAIRS pairs       */
    uint16_t last_diff_ms;           /* difference of the newest pair            */
    uint8_t  last_diff_ok;           /* 1 = last_diff_ms belongs to the newest IBI */
    uint32_t next_update_ms;
} pnn50_t;

/* functions (see pnn50.c) */
void    pnn50_init(pnn50_t *p, uint32_t now_ms);
void    pnn50_add_ibi(pnn50_t *p, uint16_t ibi_ms, uint32_t beat_ms); /* accepted IBI */
void    pnn50_break(pnn50_t *p);                  /* chain broken: no pair next time */
uint8_t pnn50_update(pnn50_t *p, uint32_t now_ms);/* 1 when a new value was computed */

#ifdef __cplusplus
}
#endif

#endif /* PNN50_H */
