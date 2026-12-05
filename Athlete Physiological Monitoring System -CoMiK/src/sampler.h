/*
 * sampler.h - Timed ADC sampling of the pulse sensor (plain C)
 * ECNG3006 Group Project (CoMik) - Athlete BPM / pNN50 monitor, Arduino MKR Zero
 *
 * A hardware timer (TC3) interrupts exactly every 10 ms (100 samples/s). The interrupt
 * reads the ADC and puts the reading in a small queue. The main loop takes readings out
 * of the queue with sampler_get(). Because sampling happens in the interrupt, slow jobs
 * in the main loop (SD card writes, serial output) cannot delay or skip a sample; they
 * only make the queue fill up for a moment.
 *
 * Shared resource rule: only the interrupt touches the ADC. The main loop never calls
 * analogRead(). Changing the ADC calibration briefly disables the timer interrupt.
 *
 * Inputs:
 *   A0  PPG_OUT  amplified pulse signal (used for BPM and pNN50)
 *   A1  S_RAW    phototransistor collector, before the amplifier (bench checks only)
 *   A2  AMB      ambient-light sensor (bench checks only)
 *   D7  IR emitter (QED123) through a 390 ohm resistor, about 5 mA
 */
#ifndef SAMPLER_H
#define SAMPLER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* timing and size constants used by the sampler */
#define SAMPLE_PERIOD_MS   10u       /* 100 samples per second                  */
#define SAMPLER_QUEUE_LEN  64u       /* 640 ms of samples can wait in the queue */
#define ADC_MAX_CODE       4095u     /* 12-bit ADC                              */
#define ADC_GAIN_UNITY     2048u     /* hardware gain correction value for x1.0 */

/* index of each analogue input in the sample's code[] array */
enum { CH_PPG = 0, CH_RAW = 1, CH_AMB = 2, NUM_CH = 3 };

/* one sample: the ADC readings and the time they were taken */
typedef struct {
    uint16_t code[NUM_CH];   /* ADC results 0..4095 (A1/A2 only valid in all-channel mode) */
    uint32_t t_ms;           /* exact sample time: start time + n x 10 ms                  */
} sample_t;

/* Set up pins, ADC and timer. Sampling and the IR emitter stay off. */
void     sampler_init(void);

/* Start sampling (IR emitter on, queue emptied) / stop sampling (emitter off). */
void     sampler_start(void);
void     sampler_stop(void);
uint8_t  sampler_running(void);

/* Take the oldest sample out of the queue. Returns 1 if there was one. */
uint8_t  sampler_get(sample_t *s);

/* 1 = also read A1 and A2 every sample (bench views); 0 = A0 only (normal, faster). */
void     sampler_all_channels(uint8_t on);

/* IR emitter control for bench tests (normally follows start/stop). */
void     sampler_emitter(uint8_t on);
uint8_t  sampler_emitter_is_on(void);

/* ADC calibration (requirement Q1):
 *   offset   - ADC offset error in codes, subtracted by the ADC hardware (-2048..2047)
 *   gain     - gain correction, 2048 = x1.0 (e.g. 2058 = x1.0049)
 *   vcc_mv   - measured 3.3 V rail in mV, used to convert codes to millivolts      */
void     sampler_set_calibration(int16_t offset, uint16_t gain, uint16_t vcc_mv);
uint32_t sampler_code_to_mv(uint16_t code);

/* Timing figures for the performance analysis */
uint32_t sampler_overruns(void);     /* samples lost because the queue was full    */
uint32_t sampler_isr_max_us(void);   /* longest interrupt duration since last call */
uint8_t  sampler_queue_max(void);    /* deepest queue level since last call        */

#ifdef __cplusplus
}
#endif

#endif /* SAMPLER_H */
