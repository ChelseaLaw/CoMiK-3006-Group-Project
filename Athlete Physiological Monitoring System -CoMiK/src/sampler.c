/*
 * sampler.c - Timed ADC sampling of the pulse sensor (plain C). See sampler.h.
 */
#include <Arduino.h>
#include "sampler.h"

/* D7 drives the IR LED (QED123) that shines through the finger */
#define PIN_IR          7u
#define TC3_PRESCALE    64u                               /* 48 MHz / 64 = 750 kHz */
#define TC3_TOP         ((48000000u / TC3_PRESCALE) / 100u - 1u)  /* 7499 -> 10 ms */

/* Arduino pin numbers for A0, A1 and A2, in channel order */
static const uint8_t adc_pin[NUM_CH] = { PIN_A0, PIN_A1, PIN_A2 };

/* queue shared between the timer interrupt (writes head) and the main loop (writes tail) */
static sample_t          queue[SAMPLER_QUEUE_LEN];
static volatile uint8_t  q_head = 0u, q_tail = 0u;
static volatile uint8_t  q_max = 0u;
static volatile uint32_t overruns = 0u;
static volatile uint32_t isr_max_us = 0u;

/* sampler state (only changed by start/stop and the bench views) */
static volatile uint8_t  all_channels = 0u;
static volatile uint32_t n_samples = 0u;   /* samples since start: t = t_start + n x 10 ms */
static uint32_t          t_start_ms = 0u;
static uint8_t           running = 0u;
static uint8_t           emitter_on = 0u;
static uint16_t          vcc_mv = 3300u;

/* the ADC and timer registers need a short wait after each write before the next one */
static void adc_sync(void)  { while (ADC->STATUS.bit.SYNCBUSY) { } }
static void tc3_sync(void)  { while (TC3->COUNT16.STATUS.bit.SYNCBUSY) { } }

/* ------------------------------------------------------------------------ */
/*
 * Set up the IR pin, the ADC speed and the TC3 timer. The timer is configured
 * here but not started - sampler_start() does that.
 */
void sampler_init(void)
{
    /* IR LED pin as an output, LED off to start with */
    pinMode(PIN_IR, OUTPUT);
    sampler_emitter(0u);

    /* ADC: 12-bit. The Arduino default ADC clock (48 MHz / 512, longest sampling time)
     * takes about 0.4 ms per reading, too slow for an interrupt. 48 MHz / 64 = 750 kHz
     * with 4 us of sampling time gives about 30 us per reading. 4 us is enough for the
     * input capacitor to settle through the 10-32 kohm sensor resistors. */
    analogReadResolution(12);
    adc_sync();
    ADC->CTRLB.bit.PRESCALER = ADC_CTRLB_PRESCALER_DIV64_Val;
    adc_sync();
    ADC->SAMPCTRL.reg = ADC_SAMPCTRL_SAMPLEN(5);
    adc_sync();

    /* TC3: 16-bit counter, restarts at TC3_TOP, interrupt on each match (every 10 ms) */
    /* turn on the clock to TC3 and feed it from the 48 MHz main clock */
    PM->APBCMASK.reg |= PM_APBCMASK_TC3;
    GCLK->CLKCTRL.reg = (uint16_t)(GCLK_CLKCTRL_CLKEN | GCLK_CLKCTRL_GEN_GCLK0 |
                                   GCLK_CLKCTRL_ID_TCC2_TC3);
    while (GCLK->STATUS.bit.SYNCBUSY) { }

    /* timer must be disabled while we change its settings */
    TC3->COUNT16.CTRLA.reg &= ~TC_CTRLA_ENABLE;
    tc3_sync();
    TC3->COUNT16.CTRLA.reg = TC_CTRLA_MODE_COUNT16 | TC_CTRLA_WAVEGEN_MFRQ |
                             TC_CTRLA_PRESCALER_DIV64;
    tc3_sync();
    TC3->COUNT16.CC[0].reg = (uint16_t)TC3_TOP;
    tc3_sync();
    /* interrupt each time the counter reaches TC3_TOP */
    TC3->COUNT16.INTENSET.reg = TC_INTENSET_MC0;

    /* lowest priority, same as the UART: the interrupt is short (about 40 us) */
    NVIC_SetPriority(TC3_IRQn, 3);
    running = 0u;
}

/*
 * Start measuring: IR LED on, empty the queue, reset the sample counter and
 * start the timer from zero so the first sample is 10 ms from now.
 */
void sampler_start(void)
{
    /* already running, nothing to do */
    if (running) return;
    sampler_emitter(1u);
    q_head = q_tail = 0u;
    n_samples = 0u;
    t_start_ms = millis();

    /* clear the counter and any old interrupt, then enable the interrupt and timer */
    TC3->COUNT16.COUNT.reg = 0u;
    tc3_sync();
    NVIC_ClearPendingIRQ(TC3_IRQn);
    NVIC_EnableIRQ(TC3_IRQn);
    TC3->COUNT16.CTRLA.reg |= TC_CTRLA_ENABLE;
    tc3_sync();
    running = 1u;
}

/* Stop the timer and turn the IR LED off to save power. */
void sampler_stop(void)
{
    if (!running) return;
    TC3->COUNT16.CTRLA.reg &= ~TC_CTRLA_ENABLE;
    tc3_sync();
    NVIC_DisableIRQ(TC3_IRQn);
    sampler_emitter(0u);                    /* the emitter is the biggest load: off */
    running = 0u;
}

/* small helpers for the rest of the program */
uint8_t sampler_running(void) { return running; }

void sampler_all_channels(uint8_t on) { all_channels = on ? 1u : 0u; }

/* switch the IR LED on or off and remember its state */
void sampler_emitter(uint8_t on)
{
    emitter_on = on ? 1u : 0u;
    digitalWrite(PIN_IR, emitter_on ? HIGH : LOW);
}

uint8_t sampler_emitter_is_on(void) { return emitter_on; }

/* ------------------------------------------------------------------------ */
/* Timer interrupt: one sample every 10 ms                                  */
/* ------------------------------------------------------------------------ */
void TC3_Handler(void)
{
    uint32_t t0 = micros();
    uint32_t dt;
    uint8_t  next, level, ch;
    sample_t s;

    /* t0 above is used to measure how long this interrupt takes */
    TC3->COUNT16.INTFLAG.reg = TC_INTFLAG_MC0;           /* acknowledge the interrupt */

    /* bench mode reads all three inputs, normal mode only A0 (faster) */
    if (all_channels) {
        /* switching channels: the first reading after a switch may still hold the
         * previous channel's voltage (high-impedance inputs), so read twice */
        for (ch = 0; ch < NUM_CH; ch++) {
            (void)analogRead(adc_pin[ch]);
            s.code[ch] = (uint16_t)analogRead(adc_pin[ch]);
        }
    } else {
        s.code[CH_PPG] = (uint16_t)analogRead(adc_pin[CH_PPG]);
        s.code[CH_RAW] = 0u;
        s.code[CH_AMB] = 0u;
    }
    s.t_ms = t_start_ms + n_samples * SAMPLE_PERIOD_MS;  /* exact, no jitter */
    n_samples++;

    /*
     * Put the sample in the circular queue. If the queue is full the main loop has
     * fallen behind, so the sample is dropped and counted as an overrun.
     */
    next = (uint8_t)((q_head + 1u) % SAMPLER_QUEUE_LEN);
    if (next == q_tail) {
        overruns++;                                      /* main loop too slow: drop */
    } else {
        queue[q_head] = s;
        q_head = next;
    }
    /* keep the deepest queue level and the longest interrupt time for the 't' timing view */
    level = (uint8_t)((q_head + SAMPLER_QUEUE_LEN - q_tail) % SAMPLER_QUEUE_LEN);
    if (level > q_max) q_max = level;

    dt = micros() - t0;
    if (dt > isr_max_us) isr_max_us = dt;
}

/*
 * Called from the main loop: take the oldest sample out of the queue.
 * Returns 0 when the queue is empty.
 */
uint8_t sampler_get(sample_t *s)
{
    uint8_t t = q_tail;
    if (t == q_head) return 0u;
    *s = queue[t];                                       /* copy first ...             */
    q_tail = (uint8_t)((t + 1u) % SAMPLER_QUEUE_LEN);    /* ... then free the slot     */
    return 1u;
}

/* ------------------------------------------------------------------------ */
/* Calibration                                                              */
/* ------------------------------------------------------------------------ */
/*
 * Load the ADC offset and gain corrections (from the ADCOFS / ADCGAIN settings)
 * into the ADC hardware, and keep the measured Vcc for converting codes to mV.
 */
void sampler_set_calibration(int16_t offset, uint16_t gain, uint16_t vcc)
{
    uint8_t was_on = running;

    if (was_on) NVIC_DisableIRQ(TC3_IRQn);               /* ADC is shared with the ISR */
    adc_sync();
    ADC->OFFSETCORR.reg = ADC_OFFSETCORR_OFFSETCORR((uint16_t)offset & 0x0FFFu);
    adc_sync();
    ADC->GAINCORR.reg = ADC_GAINCORR_GAINCORR(gain & 0x0FFFu);
    adc_sync();
    /* only switch the hardware correction on if a correction was actually set */
    ADC->CTRLB.bit.CORREN = (offset != 0 || gain != ADC_GAIN_UNITY) ? 1u : 0u;
    adc_sync();
    if (was_on) NVIC_EnableIRQ(TC3_IRQn);

    vcc_mv = vcc;
}

/* V = code / 4095 x Vcc, in integer millivolts with rounding */
uint32_t sampler_code_to_mv(uint16_t code)
{
    return ((uint32_t)code * vcc_mv + ADC_MAX_CODE / 2u) / ADC_MAX_CODE;
}

/* ------------------------------------------------------------------------ */
/* Timing figures (read and reset)                                          */
/* ------------------------------------------------------------------------ */
/* the two functions below return the worst value since the last call and then reset it */
uint32_t sampler_overruns(void) { return overruns; }

uint32_t sampler_isr_max_us(void)
{
    uint32_t v = isr_max_us;
    isr_max_us = 0u;
    return v;
}

uint8_t sampler_queue_max(void)
{
    uint8_t v = q_max;
    q_max = 0u;
    return v;
}
