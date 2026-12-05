/*
 * pnn50.c - pNN50 heart-rate-variability metric (plain C). See pnn50.h.
 */
#include "pnn50.h"

/* Clear the pair history and schedule the first update 5 s from now. */
void pnn50_init(pnn50_t *p, uint32_t now_ms)
{
    p->head = p->count = 0u;
    p->prev_ibi_ms = 0u;
    p->have_prev = 0u;
    p->pnn50_x10 = 0u;
    p->pairs = p->over = 0u;
    p->valid = 0u;
    p->last_diff_ms = 0u;
    p->last_diff_ok = 0u;
    p->next_update_ms = now_ms + PNN50_UPDATE_MS;
}

/*
 * Called when a beat was rejected or the signal was lost. The next accepted
 * IBI will not be paired with the one before the gap.
 */
void pnn50_break(pnn50_t *p)
{
    p->have_prev = 0u;
    p->last_diff_ok = 0u;
}

/*
 * Add a new accepted IBI. If the previous IBI is still in the chain, store the
 * difference between the two as a new pair.
 */
void pnn50_add_ibi(pnn50_t *p, uint16_t ibi_ms, uint32_t beat_ms)
{
    if (p->have_prev) {
        uint16_t d = (ibi_ms > p->prev_ibi_ms) ? (uint16_t)(ibi_ms - p->prev_ibi_ms)
                                               : (uint16_t)(p->prev_ibi_ms - ibi_ms);
        /* save the pair in the ring buffer (the oldest is overwritten when full) */
        p->t_ms[p->head]    = beat_ms;
        p->diff_ms[p->head] = d;
        p->head = (uint16_t)((p->head + 1u) % PNN50_MAX_PAIRS);
        if (p->count < PNN50_MAX_PAIRS) p->count++;
        p->last_diff_ms = d;
        p->last_diff_ok = 1u;
    } else {
        p->last_diff_ok = 0u;
    }
    /* this IBI becomes the 'previous' one for the next pair */
    p->prev_ibi_ms = ibi_ms;
    p->have_prev = 1u;
}

/*
 * Every 5 s: count the pairs in the last 30 s and how many differ by more than
 * 50 ms. Returns 1 when a new value was calculated.
 */
uint8_t pnn50_update(pnn50_t *p, uint32_t now_ms)
{
    uint16_t i, idx, pairs = 0u, over = 0u;

    if ((int32_t)(now_ms - p->next_update_ms) < 0) return 0u;
    p->next_update_ms += PNN50_UPDATE_MS;

    /* walk back from the newest pair until pairs are older than the window */
    for (i = 0; i < p->count; i++) {
        idx = (uint16_t)((p->head + PNN50_MAX_PAIRS - 1u - i) % PNN50_MAX_PAIRS);
        if (now_ms - p->t_ms[idx] > PNN50_WINDOW_MS) break;
        pairs++;
        if (p->diff_ms[idx] > PNN50_THRESHOLD_MS) over++;
    }
    /* store the result; pNN50 is kept x10 so 23.5 % = 235 (no floats needed) */
    p->pairs = pairs;
    p->over  = over;
    p->valid = (pairs >= PNN50_MIN_PAIRS) ? 1u : 0u;
    p->pnn50_x10 = pairs ? (uint16_t)((1000UL * over + pairs / 2u) / pairs) : 0u;
    return 1u;
}
