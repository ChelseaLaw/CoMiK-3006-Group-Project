/*
 * status_led.c - Status LEDs (plain C). See status_led.h.
 */
#include <Arduino.h>
#include "status_led.h"

/* pin, name, current state and mode of each LED */
static const uint8_t led_pin[LED_COUNT]   = { 2u, 3u, 4u };   /* D2, D3, D4 */
static const char   *led_label[LED_COUNT] = { "RED (D2)", "YELLOW (D3)", "GREEN (D4)" };
static uint8_t       led_state[LED_COUNT];
static led_mode_t    modes[LED_COUNT];

/* self-test: step 0..2 = one LED at a time, 3 = all on, 4 = finished */
#define SELFTEST_STEPS 4u
static const uint16_t step_ms[SELFTEST_STEPS] = { 1000u, 1000u, 1000u, 2000u };
static uint8_t  st_running = 0;
static uint8_t  st_step = 0;
static uint32_t st_step_start = 0;

/* green heartbeat indicator */
static uint8_t  g_flash = 0u;          /* 1 while a flash is showing */
static uint32_t g_off_at = 0u;
static uint32_t g_next_idle = 0u;

/* ------------------------------------------------------------------------ */
/* All three LED pins as outputs, all off, all in AUTO mode. */
void led_init(void)
{
    uint8_t i;
    for (i = 0; i < LED_COUNT; i++) {
        pinMode(led_pin[i], OUTPUT);
        modes[i] = LED_MODE_AUTO;
        led_set(i, 0);
    }
}

/* Switch one LED on or off directly and remember its state. */
void led_set(uint8_t led, uint8_t on)
{
    if (led >= LED_COUNT) return;
    led_state[led] = on ? 1u : 0u;
    digitalWrite(led_pin[led], led_state[led] ? HIGH : LOW);
}

uint8_t led_is_on(uint8_t led)        { return (led < LED_COUNT) ? led_state[led] : 0u; }
const char *led_name(uint8_t led)     { return (led < LED_COUNT) ? led_label[led] : "?"; }

/* all three LEDs on or off (used by the self-test) */
void led_all(uint8_t on)
{
    uint8_t i;
    for (i = 0; i < LED_COUNT; i++) led_set(i, on);
}

/* ------------------------------------------------------------------------ */
/* modes                                                                    */
/* ------------------------------------------------------------------------ */
/* Set an LED to match its mode (ON, OFF, or off in AUTO until the program drives it). */
static void apply_mode(uint8_t led)
{
    if (modes[led] == LED_MODE_ON)       led_set(led, 1u);
    else if (modes[led] == LED_MODE_OFF) led_set(led, 0u);
    else                                 led_set(led, 0u);   /* AUTO: program drives it */
    if (led == LED_GREEN) g_flash = 0u;
}

led_mode_t led_mode(uint8_t led) { return (led < LED_COUNT) ? modes[led] : LED_MODE_AUTO; }

/* r / y / g keys: AUTO -> ON -> OFF -> AUTO */
led_mode_t led_mode_cycle(uint8_t led)
{
    if (led >= LED_COUNT) return LED_MODE_AUTO;
    modes[led] = (modes[led] == LED_MODE_AUTO) ? LED_MODE_ON :
                 (modes[led] == LED_MODE_ON)   ? LED_MODE_OFF : LED_MODE_AUTO;
    if (!st_running) apply_mode(led);
    return modes[led];
}

const char *led_mode_text(uint8_t led)
{
    if (led >= LED_COUNT) return "?";
    if (modes[led] == LED_MODE_ON)  return "manual ON";
    if (modes[led] == LED_MODE_OFF) return "manual OFF";
    return led_state[led] ? "AUTO (on)" : "AUTO (off)";
}

/* Program control of the red and yellow LEDs; ignored in manual mode or during the self-test. */
void led_auto(uint8_t led, uint8_t on)
{
    if (led >= LED_COUNT || modes[led] != LED_MODE_AUTO || st_running) return;
    if (led_state[led] != (on ? 1u : 0u)) led_set(led, on);
}

/* ------------------------------------------------------------------------ */
/* green heartbeat indicator                                                */
/*   beats detected : 60 ms flash on every beat                             */
/*   idle           : 60 ms blink every 3 s ("powered and running")         */
/* ------------------------------------------------------------------------ */
static void green_flash(uint32_t now_ms)
{
    g_flash = 1u;
    g_off_at = now_ms + LED_FLASH_MS;
    led_set(LED_GREEN, 1u);
}

/* called on every accepted beat */
void led_green_beat(uint32_t now_ms)
{
    if (modes[LED_GREEN] != LED_MODE_AUTO || st_running) return;
    green_flash(now_ms);
    g_next_idle = now_ms + LED_IDLE_PERIOD_MS;      /* idle blink waits after a beat */
}

/* called every loop: ends a flash, and gives the idle blink when no beats are coming in */
void led_green_update(uint32_t now_ms, uint8_t beats_active)
{
    if (modes[LED_GREEN] != LED_MODE_AUTO || st_running) return;

    if (g_flash && (int32_t)(now_ms - g_off_at) >= 0) {   /* end of a flash */
        g_flash = 0u;
        led_set(LED_GREEN, 0u);
    }
    if (!beats_active && !g_flash && (int32_t)(now_ms - g_next_idle) >= 0) {
        green_flash(now_ms);                               /* idle: blink every 3 s */
        g_next_idle = now_ms + LED_IDLE_PERIOD_MS;
    }
}

/* ------------------------------------------------------------------------ */
/* self-test                                                                */
/* ------------------------------------------------------------------------ */
static void selftest_apply(uint8_t step)
{
    uint8_t i;
    if (step < LED_COUNT) {               /* one LED at a time */
        led_all(0);
        led_set(step, 1);
    } else if (step == 3u) {              /* all on: worst-case current */
        led_all(1);
    } else {                              /* finished: back to each LED's mode */
        for (i = 0; i < LED_COUNT; i++) apply_mode(i);
    }
}

/* 'l' key: start the LED self-test */
void led_selftest_start(uint32_t now_ms)
{
    st_running = 1;
    st_step = 0;
    st_step_start = now_ms;
    selftest_apply(0);
}

uint8_t led_selftest_running(void) { return st_running; }

/* called every loop: moves to the next self-test step when its time is up */
uint8_t led_selftest_update(uint32_t now_ms)
{
    if (!st_running) return 0u;
    if ((now_ms - st_step_start) < step_ms[st_step]) return 0u;

    st_step_start = now_ms;
    st_step++;
    if (st_step >= SELFTEST_STEPS) st_running = 0;   /* before apply, so modes resume */
    selftest_apply(st_step);
    return (uint8_t)(st_step + 1u);
}
