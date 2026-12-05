/*
 * debug_view.c - Bench-test views on the USB serial monitor (plain C). See debug_view.h.
 */
#include <Arduino.h>
#include <stdio.h>
#include <string.h>
#include "debug_view.h"
#include "monitor.h"
#include "comms.h"
#include "status_led.h"

/* width of the '#' bars in the waveform views */
#define BAR_WIDTH  60u

/* the bench views (one key each) */
enum { VIEW_QUIET, VIEW_BPM, VIEW_FILT, VIEW_TABLE, VIEW_WAVE, VIEW_SUMMARY };

/* min / max / mean of one second of samples */
typedef struct { uint16_t min, max; uint32_t sum; uint16_t n; } window_t;

static uint8_t  enabled = 0u;              /* 1 = logged in on USB             */
static uint8_t  view = VIEW_QUIET;     /* b, f, v, w, s turn a view on */
static uint8_t  sel = CH_PPG;              /* channel for w and s                      */
static sample_t last;                      /* latest sample                            */
static window_t win;                       /* this second's statistics, selected channel */
static uint16_t scale_lo = 0u, scale_hi = 4095u;   /* last second's range, for w bars */
static uint8_t  beat_mark = 0u;
static uint32_t n_samples = 0u;
static uint16_t samples_this_s = 0u;
static uint32_t next_second = 0u, next_table = 0u;
static char     line[200];
static char     bar[BAR_WIDTH + 1u];

/* print a line on USB, but only after AUTH on the USB port */
static void out(const char *s) { if (enabled) comms_send(PORT_USB, s); }

void dbg_enable(uint8_t on) { enabled = on ? 1u : 0u; }

/* helpers for the 1-second statistics window */
static void win_reset(window_t *w) { w->min = 0xFFFFu; w->max = 0u; w->sum = 0u; w->n = 0u; }
static void win_add(window_t *w, uint16_t c)
{
    if (c < w->min) w->min = c;
    if (c > w->max) w->max = c;
    w->sum += c;
    if (w->n < 0xFFFFu) w->n++;
}
static uint16_t win_mean(const window_t *w) { return w->n ? (uint16_t)((w->sum + w->n / 2u) / w->n) : 0u; }

/* "####..." whose length shows where code lies between lo and hi (min span 8 codes) */
static void make_bar(uint16_t code, uint16_t lo, uint16_t hi)
{
    int32_t span, pos;
    uint32_t i, len;
    if (hi < lo + 8u) {
        uint16_t mid = (uint16_t)(((uint32_t)lo + hi) / 2u);
        lo = (mid > 4u) ? (uint16_t)(mid - 4u) : 0u;
        hi = (uint16_t)(lo + 8u);
    }
    span = (int32_t)hi - (int32_t)lo;
    pos = ((int32_t)code - (int32_t)lo) * (int32_t)(BAR_WIDTH - 1u) / span;
    if (pos < 0) pos = 0;
    if (pos > (int32_t)(BAR_WIDTH - 1u)) pos = (int32_t)(BAR_WIDTH - 1u);
    len = (uint32_t)pos + 1u;
    for (i = 0; i < len; i++) bar[i] = '#';
    bar[len] = '\0';
}

/* channel number -> name shown in the views */
static const char *ch_name(uint8_t ch)
{
    return ch == CH_PPG ? "A0 PPG_OUT" : ch == CH_RAW ? "A1 S_RAW" : "A2 AMB";
}

/* ------------------------------------------------------------------------ */
void dbg_init(void)
{
    win_reset(&win);
    next_second = next_table = millis();
}

void dbg_help(void)
{
    if (!enabled) return;
    out("Bench keys (letter + Enter): b=BPM  f=filtered wave  v=voltages  w=wave bars  s=summary");
    out("  0/1/2=select A0/A1/A2  t=timing  q=quiet  e=IR on/off  i=invert polarity  z=buzzer");
    out("  k=ack alarm  l=LED self-test  r/y/g=LED mode  h=help.  Type HELP for commands.");
}

/* 1 if the current view needs the sensor sampled even when not measuring */
uint8_t dbg_wants_sampling(void)
{
    return (uint8_t)(enabled && (view == VIEW_FILT || view == VIEW_TABLE || view == VIEW_WAVE ||
                     view == VIEW_SUMMARY));
}

/* 1 if the current view needs A1 and A2 as well as A0 */
uint8_t dbg_wants_all_channels(void)
{
    return (uint8_t)(view == VIEW_TABLE || ((view == VIEW_WAVE || view == VIEW_SUMMARY) && sel != CH_PPG));
}

static void print_leds(void)
{
    snprintf(line, sizeof line, "> LEDs: red=%s  yellow=%s  green=%s",
             led_mode_text(LED_RED), led_mode_text(LED_YELLOW), led_mode_text(LED_GREEN));
    out(line);
}

/* Handle a one-letter bench key. Returns 0 if it is not a key (then it is treated as a command). */
uint8_t dbg_key(char c)
{
    if (!enabled) return 0u;
    if (c >= 'A' && c <= 'Z') c = (char)(c + 32);
    switch (c) {
    case 'b': view = VIEW_BPM;     out("> BPM view"); break;
    case 'f': view = VIEW_FILT;    out("> filtered A0 wave (<< BEAT = accepted beat)"); break;
    case 'v': view = VIEW_TABLE;   out("> voltage table"); break;
    case 'w': view = VIEW_WAVE;    out("> waveform bars"); break;
    case 's': view = VIEW_SUMMARY; out("> 1 s summary"); break;
    case 'q': view = VIEW_QUIET;   out("> quiet"); break;
    case '0': case '1': case '2':
        sel = (uint8_t)(c - '0');
        win_reset(&win);
        snprintf(line, sizeof line, "> selected %s", ch_name(sel));
        out(line);
        break;
    case 'e':
        sampler_emitter(!sampler_emitter_is_on());
        out(sampler_emitter_is_on() ? "> IR emitter ON" : "> IR emitter OFF");
        break;
    case 'i':
        monitor_invert_polarity();
        out(monitor_polarity() > 0 ? "> beat polarity: rise at A0" : "> beat polarity: dip at A0");
        break;
    case 'z': monitor_buzzer_test(millis()); out("> buzzer test: 1 s"); break;
    case 'k':
        if (monitor_ack() == ALARM_EV_NONE) out("> no active alarm");
        else out("EVT ALARM_ACK silenced until back in range");
        break;
    case 'l': led_selftest_start(millis()); out("> LED self-test: red, yellow, green 1 s each, then all 2 s"); break;
    case 'r': (void)led_mode_cycle(LED_RED);    print_leds(); break;
    case 'y': (void)led_mode_cycle(LED_YELLOW); print_leds(); break;
    case 'g': (void)led_mode_cycle(LED_GREEN);  print_leds(); break;
    case 't':
        snprintf(line, sizeof line, "> timing: longest sampling interrupt %lu us, deepest queue %u of %u, lost samples %lu",
                 (unsigned long)sampler_isr_max_us(), (unsigned)sampler_queue_max(),
                 (unsigned)SAMPLER_QUEUE_LEN, (unsigned long)sampler_overruns());
        out(line);
        break;
    case 'h': dbg_help(); break;
    default: return 0u;
    }
    return 1u;
}

void dbg_event(const char *text) { out(text); }

/* ------------------------------------------------------------------------ */
/* BPM view: one line per beat with its IBI, BPM and the difference from the last IBI */
static void print_beat(bpm_event_t ev)
{
    const bpm_t *hr = monitor_bpm();
    const pnn50_t *p = monitor_pnn();
    int n;
    if (ev == BPM_EVENT_BEAT) {
        n = snprintf(line, sizeof line, "BEAT  IBI=%4u ms  inst=%3u.%u BPM  avg=%3u.%u BPM  [%s]",
                     (unsigned)hr->last_ibi_ms,
                     (unsigned)(hr->inst_bpm_x10 / 10u), (unsigned)(hr->inst_bpm_x10 % 10u),
                     (unsigned)(hr->bpm_x10 / 10u), (unsigned)(hr->bpm_x10 % 10u),
                     hr->valid ? "VALID" : "confirming");
        if (p->last_diff_ok && n > 0 && (size_t)n < sizeof line)
            snprintf(line + n, sizeof line - (size_t)n, "  dIBI=%3u ms%s", (unsigned)p->last_diff_ms,
                     p->last_diff_ms > PNN50_THRESHOLD_MS ? " >50" : "");
    } else {
        snprintf(line, sizeof line, "  rejected beat, IBI=%u ms (outside 273-2000 ms or >30%% from recent beats)",
                 (unsigned)hr->last_ibi_ms);
    }
    out(line);
}

/* f view: the filtered A0 signal as a bar, centred, scaled to the current threshold */
static void print_filtered(void)
{
    const bpm_t *hr = monitor_bpm();
    int32_t env = (int32_t)(hr->threshold * 2.0f) + 1;
    int32_t v = (int32_t)hr->filtered;
    make_bar((uint16_t)(2048 + v), (uint16_t)(2048 - env), (uint16_t)(2048 + env));
    snprintf(line, sizeof line, "%5ld |%-60s%s", (long)v, bar, beat_mark ? " << BEAT" : "");
    beat_mark = 0u;
    out(line);
}

/* Called for every sample: updates the statistics and prints the wave views. */
void dbg_sample(const sample_t *s, bpm_event_t ev)
{
    last = *s;
    n_samples++;
    samples_this_s++;
    win_add(&win, s->code[sel]);
    if (ev == BPM_EVENT_BEAT) beat_mark = 1u;

    if (view == VIEW_BPM && ev != BPM_EVENT_NONE) print_beat(ev);
    if ((n_samples % 2u) == 0u) {                                     /* 50 lines/s */
        if (view == VIEW_FILT) print_filtered();
        if (view == VIEW_WAVE) {
            make_bar(s->code[sel], scale_lo, scale_hi);
            snprintf(line, sizeof line, "%4u %4lu mV |%s", (unsigned)s->code[sel],
                     (unsigned long)sampler_code_to_mv(s->code[sel]), bar);
            out(line);
        }
    }
}

/* BPM view: print the new pNN50 every 5 s, or how many pairs are still needed */
void dbg_pnn50(void)
{
    const pnn50_t *p = monitor_pnn();
    if (view != VIEW_BPM) return;
    if (p->valid)
        snprintf(line, sizeof line, "pNN50 = %u.%u %%   (%u of %u successive pairs differ by >50 ms, last %u s)",
                 (unsigned)(p->pnn50_x10 / 10u), (unsigned)(p->pnn50_x10 % 10u),
                 (unsigned)p->over, (unsigned)p->pairs, (unsigned)(PNN50_WINDOW_MS / 1000u));
    else
        snprintf(line, sizeof line, "pNN50 = ---   (need %u successive pairs in %u s, have %u)",
                 (unsigned)PNN50_MIN_PAIRS, (unsigned)(PNN50_WINDOW_MS / 1000u), (unsigned)p->pairs);
    out(line);
}

/* ------------------------------------------------------------------------ */
/* s view: 1-second summary of the selected channel, with warnings for A0 problems */
static void print_summary(void)
{
    uint16_t pp = win.n ? (uint16_t)(win.max - win.min) : 0u;
    uint32_t mean_mv = sampler_code_to_mv(win_mean(&win));
    snprintf(line, sizeof line, "%s  mean=%4lu mV  min=%4u  max=%4u  p-p=%4u codes = %4lu mV  (%u samples)",
             ch_name(sel), (unsigned long)mean_mv, (unsigned)(win.n ? win.min : 0u),
             (unsigned)win.max, (unsigned)pp, (unsigned long)sampler_code_to_mv(pp), (unsigned)win.n);
    out(line);
    if (sel == CH_PPG && win.n) {
        if (mean_mv < 800u)  out("  note: A0 < 0.8 V - amplifier unpowered or PPG_OUT not connected?");
        if (mean_mv > 3000u) out("  WARNING: A0 > 3.0 V - disconnect A0 and check the divider");
        if (win.min < BPM_CLIP_LO || win.max > BPM_CLIP_HI) out("  note: A0 at the ADC limit (clipping)");
    }
}

/* BPM view: once a second, the BPM (or why there is none) and the alarm state */
static void print_bpm_status(void)
{
    const bpm_t *hr = monitor_bpm();
    const alarm_t *a = monitor_alarm();
    size_t n;
    if (hr->valid)
        snprintf(line, sizeof line, "BPM = %u.%u   (beats %lu, rejected %lu)   [%u samples/s]",
                 (unsigned)(hr->bpm_x10 / 10u), (unsigned)(hr->bpm_x10 % 10u),
                 (unsigned long)hr->beats, (unsigned long)hr->rejects, (unsigned)samples_this_s);
    else
        snprintf(line, sizeof line, "BPM = ---   %s   (A0 %lu mV)   [%u samples/s]",
                 bpm_status_text(hr->status), (unsigned long)sampler_code_to_mv(last.code[CH_PPG]),
                 (unsigned)samples_this_s);
    n = strlen(line);
    if (a->active || a->acked)
        snprintf(line + n, sizeof line - n, a->active ? "  ALARM: %s" : "  (alarm silenced: %s)",
                 alarm_cause_text(a->cause));
    out(line);
}

/* Called every loop: the timed outputs (voltage table twice a second, the rest once a second). */
void dbg_poll(uint32_t now)
{
    if (view == VIEW_TABLE && sampler_running() && (int32_t)(now - next_table) >= 0) {
        uint8_t ch;
        int n = 0;
        next_table = now + 500u;
        for (ch = 0; ch < NUM_CH; ch++)
            n += snprintf(line + n, sizeof line - (size_t)n, "%s: %4u = %4lu mV   ", ch_name(ch),
                          (unsigned)last.code[ch], (unsigned long)sampler_code_to_mv(last.code[ch]));
        snprintf(line + n, sizeof line - (size_t)n, "IR=%s", sampler_emitter_is_on() ? "ON" : "OFF");
        out(line);
    }

    if ((int32_t)(now - next_second) < 0) return;
    next_second = now + 1000u;
    if (sampler_running()) {
        if (view == VIEW_SUMMARY) print_summary();
        if (view == VIEW_BPM) print_bpm_status();
    }
    if (win.n) {                                   /* this second's range scales the bars */
        uint16_t margin = (uint16_t)((win.max - win.min) / 10u);
        scale_lo = (win.min > margin) ? (uint16_t)(win.min - margin) : 0u;
        scale_hi = (uint16_t)(win.max + margin);
    }
    win_reset(&win);
    samples_this_s = 0u;
}
