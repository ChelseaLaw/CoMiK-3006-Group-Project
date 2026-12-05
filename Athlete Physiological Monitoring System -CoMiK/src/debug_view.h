/*
 * debug_view.h - Bench-test views on the USB serial monitor (plain C)
 * ECNG3006 Group Project (CoMik) - evidence for calibration (Q1) and unit testing
 *
 * Type one letter and press Enter in the USB serial monitor:
 *   b  BPM view: one line per beat, BPM every second, pNN50 every 5 s (default)
 *   f  filtered A0 wave as a bar graph, "<< BEAT" on each accepted beat
 *   v  voltage table: A0, A1, A2 as ADC code and mV, twice a second
 *   w  waveform bars of the selected channel (0 = A0, 1 = A1, 2 = A2), 50 lines/s
 *   s  1-second summary of the selected channel: min / max / peak-to-peak / mean
 *   0 / 1 / 2  select A0 / A1 / A2 for w and s
 *   t  timing: longest sampling interrupt, deepest queue, lost samples
 *   q  quiet: no bench output (commands still work)
 *   e  IR emitter on/off      i  invert beat polarity     z  1 s buzzer test
 *   k  acknowledge alarm      l  LED self-test            r / y / g  LED mode
 *   h  help
 * The views show measurement data, so they only work after AUTH <pin> on the USB port.
 * The f, v, w and s views sample the sensor even when not measuring (bench mode).
 * Longer lines are commands (see commands.h).
 */
#ifndef DEBUG_VIEW_H
#define DEBUG_VIEW_H

#include <stdint.h>
#include "sampler.h"
#include "bpm.h"

#ifdef __cplusplus
extern "C" {
#endif

void    dbg_init(void);
void    dbg_enable(uint8_t on);                /* on after AUTH on the USB port    */
uint8_t dbg_key(char c);                       /* 1 if c is a debug key           */
void    dbg_help(void);
void    dbg_sample(const sample_t *s, bpm_event_t ev);   /* every sample          */
void    dbg_pnn50(void);                       /* after each pNN50 update          */
void    dbg_event(const char *text);           /* alarm / button messages          */
void    dbg_poll(uint32_t now_ms);             /* every loop: timed output         */
uint8_t dbg_wants_sampling(void);              /* a view needs the sensor running  */
uint8_t dbg_wants_all_channels(void);          /* a view needs A1 and A2 too       */

#ifdef __cplusplus
}
#endif

#endif /* DEBUG_VIEW_H */
