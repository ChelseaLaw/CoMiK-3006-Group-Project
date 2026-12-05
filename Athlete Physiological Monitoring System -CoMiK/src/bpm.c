/*
 * bpm.c - Pulse rate (BPM) from the A0 pulse signal (plain C). See bpm.h.
 * No Arduino calls: the same file can be unit-tested on a PC with simulated samples.
 */
#include "bpm.h"

/* filter and threshold constants (100 samples per second) */
#define HP_A     0.97f      /* high-pass: y = 0.97 (y + x - x_prev) -> ~0.5 Hz at 100 Hz */
#define LP_A     0.25f      /* low-pass:  y += 0.25 (x - y)        -> ~4.6 Hz            */
#define ENV_DEC  0.995f     /* envelope decay per sample           -> ~2 s               */
#define ENV_DEC_FAST 0.97f  /* decay while no peak is found (search) -> ~0.33 s          */
#define DC_A     0.01f      /* DC tracker for the analog-off test  -> ~1 s               */
#define THR_FRAC 0.5f       /* beat threshold = 50 % of the envelope                     */
#define SETTLE_SAMPLES 150u /* ignore the first 1.5 s while the filters settle           */

/*
 * Reset everything to a clean start. Called at START, when the polarity is
 * inverted and when a bench view starts sampling.
 */
void bpm_init(bpm_t *b, int8_t sign)
{
    uint8_t i;
    b->sign = (sign < 0) ? (int8_t)-1 : (int8_t)1;
    b->x_prev = b->hp = b->lp = b->env = b->dc = 0.0f;
    b->z1 = b->z2 = 0.0f;
    b->trough = 0.0f;
    b->pk = 0.0f;
    b->last_det_ms = 0u;
    b->t1 = 0u;
    b->n_samples = 0u;
    b->have_peak = 0u;
    b->last_peak_x10 = 0u;
    for (i = 0; i < BPM_HIST; i++) b->ibi[i] = 0u;
    b->ibi_head = b->ibi_count = 0u;
    b->reject_run = 0u;
    b->last_beat_ms = 0u;
    b->bpm_x10 = b->inst_bpm_x10 = b->last_ibi_ms = 0u;
    b->valid = 0u;
    b->status = BPM_STATUS_SETTLING;
    b->beats = b->rejects = 0u;
    b->filtered = b->threshold = 0.0f;
}

/* text shown in the bench view for each status */
const char *bpm_status_text(bpm_status_t s)
{
    switch (s) {
    case BPM_STATUS_SETTLING:   return "SETTLING (waiting for 3 consistent beats)";
    case BPM_STATUS_OK:         return "OK";
    case BPM_STATUS_NO_BEAT:    return "NO_BEAT (finger off / signal too small)";
    case BPM_STATUS_CLIPPED:    return "CLIPPED (A0 at ADC limit)";
    case BPM_STATUS_ANALOG_OFF: return "ANALOG_OFF (A0 < 0.8 V)";
    default:                    return "?";
    }
}

/* k-th most recent accepted IBI (0 = newest) */
static uint16_t ibi_recent(const bpm_t *b, uint8_t k)
{
    return b->ibi[(uint8_t)(b->ibi_head + BPM_HIST - 1u - k) % BPM_HIST];
}

/*
 * Median of the last (up to) 5 accepted IBIs. The median is used instead of
 * the mean so that one odd interval does not move the reference much.
 */
static uint16_t ibi_median(const bpm_t *b)
{
    uint16_t v[BPM_MEDIAN_N];
    uint8_t  n = 0, i, j;
    for (i = 0; i < BPM_MEDIAN_N && i < b->ibi_count; i++) v[n++] = ibi_recent(b, i);
    for (i = 1; i < n; i++) {                         /* insertion sort */
        uint16_t x = v[i];
        j = i;
        while (j > 0u && v[j - 1u] > x) { v[j] = v[j - 1u]; j--; }
        v[j] = x;
    }
    return n ? v[n / 2u] : 0u;
}

/* add an accepted IBI to the ring buffer of recent intervals */
static void ibi_push(bpm_t *b, uint16_t ibi_ms)
{
    b->ibi[b->ibi_head] = ibi_ms;
    b->ibi_head = (uint8_t)((b->ibi_head + 1u) % BPM_HIST);
    if (b->ibi_count < BPM_HIST) b->ibi_count++;
}

/* BPM from the average of the last BPM_AVG_BEATS intervals */
static void update_average(bpm_t *b)
{
    uint32_t sum = 0u;
    uint8_t  k, n = (b->ibi_count < BPM_AVG_BEATS) ? b->ibi_count : (uint8_t)BPM_AVG_BEATS;
    for (k = 0; k < n; k++) sum += ibi_recent(b, k);
    if (n == 0u || sum == 0u) return;
    /* BPM x10 = 60000 ms * 10 * n / sum(IBI ms), rounded */
    b->bpm_x10 = (uint16_t)((600000UL * n + sum / 2u) / sum);
}

/* Decide whether a new IBI is plausible; returns 1 if accepted */
/* 1 if ibi_ms is within BPM_TOLERANCE_PCT (30 %) of ref */
static int within_tolerance(uint32_t ibi_ms, uint16_t ref)
{
    uint32_t dev = (ibi_ms > ref) ? ibi_ms - ref : ref - ibi_ms;
    return dev * 100u <= (uint32_t)ref * BPM_TOLERANCE_PCT;
}

/* Decide whether a new IBI is plausible; returns 1 if accepted.
 * While the beat chain is still being confirmed (< BPM_CONFIRM IBIs), an IBI that does
 * not match the previous one restarts the chain from this IBI instead of being added. */
static int accept_ibi(bpm_t *b, uint32_t ibi_ms)
{
    if (ibi_ms < BPM_IBI_MIN_MS || ibi_ms > BPM_IBI_MAX_MS) return 0;
    if (b->ibi_count >= BPM_CONFIRM) {
        if (b->reject_run >= 3u) {               /* rate really changed: start again */
            b->ibi_count = 0u;
            return 1;
        }
        return within_tolerance(ibi_ms, ibi_median(b));
    }
    if (b->ibi_count > 0u && !within_tolerance(ibi_ms, ibi_recent(b, 0))) {
        b->ibi_count = 0u;                       /* inconsistent: restart the chain */
    }
    return 1;
}

/*
 * Main function of this file, called for every A0 sample.
 * Returns BPM_EVENT_BEAT when a good beat was found, BPM_EVENT_REJECTED for a
 * beat whose interval failed the checks, otherwise BPM_EVENT_NONE.
 */
bpm_event_t bpm_update(bpm_t *b, uint16_t a0_code, uint32_t t_ms)
{
    bpm_event_t ev = BPM_EVENT_NONE;
    /* sign flips the signal if the beat shows up as a dip instead of a rise */
    float x = (float)a0_code * (float)b->sign;
    float a, z0, zc, zn;
    uint8_t clipped;

    /* first sample: start the filters at the current level (no big start-up step) */
    if (b->n_samples == 0u) {
        b->x_prev = x;
        b->dc = (float)a0_code;
    }
    b->n_samples++;

    /* signal checks */
    /* slow average of A0 (to spot the amplifier being off) and the clipping check */
    b->dc += DC_A * ((float)a0_code - b->dc);
    clipped = (a0_code < BPM_CLIP_LO || a0_code > BPM_CLIP_HI);

    /* 1. filtering */
    /* high-pass removes the DC level, then the low-pass smooths out noise */
    b->hp = HP_A * (b->hp + x - b->x_prev);
    b->x_prev = x;
    b->lp += LP_A * (b->hp - b->lp);
    /* a = size of the signal right now; the envelope follows the recent peak size */
    a = (b->lp < 0.0f) ? -b->lp : b->lp;
    /* Once BPM is valid, a movement spike may not lift the threshold far above a normal
     * beat (envelope capped at BPM_ENV_CAP x typical beat height). */
    if (b->valid && b->pk > 0.0f && a > BPM_ENV_CAP * b->pk) a = BPM_ENV_CAP * b->pk;
    if (a > b->env) {
        b->env = a;
    } else {
        /* No peak above the threshold for BPM_SEARCH_MS (finger just placed, transient,
         * or the threshold is above the pulse): lower the threshold quickly. */
        uint32_t quiet = (b->last_det_ms == 0u) ? t_ms : t_ms - b->last_det_ms;
        b->env *= (quiet > BPM_SEARCH_MS) ? ENV_DEC_FAST : ENV_DEC;
    }
    /* threshold = half of the envelope, but never below BPM_MIN_PEAK */
    b->threshold = THR_FRAC * b->env;
    if (b->threshold < BPM_MIN_PEAK) b->threshold = BPM_MIN_PEAK;
    b->filtered = b->lp;

    /* 2. peak = previous sample higher than both neighbours and above the threshold */
    /* z0, zc, zn = the last three filtered samples (oldest, middle, newest) */
    z0 = b->z2; zc = b->z1; zn = b->lp;
    if (b->lp < b->trough) b->trough = b->lp;
    if (b->n_samples > SETTLE_SAMPLES && !clipped &&
        zc > z0 && zc >= zn && zc > b->threshold && (zc - b->trough) >= BPM_MIN_RISE) {

        /* parabolic fit through the 3 samples -> peak time between samples */
        /* fit a curve through the 3 points so the peak time is better than 10 ms */
        float den = z0 - 2.0f * zc + zn;
        float off = (den != 0.0f) ? 0.5f * (z0 - zn) / den : 0.0f;    /* -0.5..+0.5 */
        uint32_t ts = t_ms - b->t1;                                    /* ~10 ms     */
        int32_t  off_x10;
        uint32_t peak_x10;
        if (off > 0.5f) off = 0.5f;
        if (off < -0.5f) off = -0.5f;
        off_x10 = (int32_t)(off * (float)ts * 10.0f);
        peak_x10 = (uint32_t)((int32_t)(b->t1 * 10u) + off_x10);

        b->trough = zn;                                   /* start looking for the next trough */
        b->last_det_ms = t_ms;
        /* first peak ever: just remember its time, there is no interval yet */
        if (!b->have_peak) {
            b->have_peak = 1u;
            b->last_peak_x10 = peak_x10;
        } else if (peak_x10 - b->last_peak_x10 >= BPM_SAME_BEAT_MS * 10u) {
            /* BPM-3 fix: a peak 150-273 ms after the last one is not skipped silently. It
             * becomes the new reference peak and is counted as a rejected beat (accept_ibi()
             * rejects IBI < BPM_IBI_MIN_MS), so a 4 Hz input is never reported as a valid
             * 120 BPM. A peak closer than BPM_SAME_BEAT_MS is a ripple on the same beat and
             * is ignored, so it cannot shift the timing of the next interval. */
            uint32_t ibi_ms = (peak_x10 - b->last_peak_x10 + 5u) / 10u;
            b->last_peak_x10 = peak_x10;
            b->last_ibi_ms = (uint16_t)((ibi_ms > 65535u) ? 65535u : ibi_ms);

            /* good interval: store it, update BPM and count the beat */
            if (accept_ibi(b, ibi_ms)) {
                ibi_push(b, (uint16_t)ibi_ms);
                b->pk = (b->pk == 0.0f) ? zc : 0.75f * b->pk + 0.25f * zc;
                b->inst_bpm_x10 = (uint16_t)((600000UL + ibi_ms / 2u) / ibi_ms);
                update_average(b);
                b->reject_run = 0u;
                b->last_beat_ms = t_ms;
                b->beats++;
                ev = BPM_EVENT_BEAT;
            } else {
                /* interval failed the checks: count it as a rejected beat */
                if (b->reject_run < 255u) b->reject_run++;
                b->rejects++;
                ev = BPM_EVENT_REJECTED;
            }
        }
    }
    /* shift the sample history along for the next call */
    b->z2 = b->z1;
    b->z1 = b->lp;
    b->t1 = t_ms;

    /* 3. status / validity */
    /* work out the status; the order of the checks sets which problem is reported first */
    if (b->dc < (float)BPM_ANALOG_OFF) {
        b->status = BPM_STATUS_ANALOG_OFF;
    } else if (clipped) {
        b->status = BPM_STATUS_CLIPPED;
    } else if (b->beats == 0u || b->ibi_count < BPM_CONFIRM) {
        uint32_t since = (b->beats == 0u) ? t_ms : t_ms - b->last_beat_ms;
        if (b->beats == 0u)
            b->status = (b->n_samples > SETTLE_SAMPLES + BPM_TIMEOUT_MS / 10u)
                        ? BPM_STATUS_NO_BEAT : BPM_STATUS_SETTLING;
        else
            b->status = (since > BPM_TIMEOUT_MS) ? BPM_STATUS_NO_BEAT : BPM_STATUS_SETTLING;
    } else if (t_ms - b->last_beat_ms > BPM_TIMEOUT_MS) {
        b->status = BPM_STATUS_NO_BEAT;
    } else {
        b->status = BPM_STATUS_OK;
    }
    b->valid = (b->status == BPM_STATUS_OK) ? 1u : 0u;
    if (b->status == BPM_STATUS_NO_BEAT && b->ibi_count) {
        b->ibi_count = 0u;              /* start fresh when the signal comes back */
        b->reject_run = 0u;
    }
    return ev;
}