/*
 * status_led.h - Status LEDs (plain C)
 * ECNG3006 Group Project (CoMik)
 *
 *   red    on D2 via 330 R  - alarm active (or amplifier off: A0 < 0.8 V), or SD card error
 *   yellow on D3 via 330 R  - measuring, but no valid BPM yet (finger off, settling, clipped)
 *   green  on D4 via 330 R  - flash on each heartbeat; short blink every 3 s when idle
 *
 * Each LED: pin HIGH (3.3 V) -> resistor -> LED anode -> cathode -> GND.
 * Current = (3.3 V - VF) / 330 R = about 3.6-4.5 mA, below the 7 mA MKR pin limit.
 *
 * Each LED has a mode: AUTO (driven by the program), or ON / OFF (manual, for hardware
 * tests). The self-test overrides all three while it runs.
 */
#ifndef STATUS_LED_H
#define STATUS_LED_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { LED_RED = 0, LED_YELLOW = 1, LED_GREEN = 2, LED_COUNT = 3 };
typedef enum { LED_MODE_AUTO = 0, LED_MODE_ON = 1, LED_MODE_OFF = 2 } led_mode_t;

#define LED_FLASH_MS        60u      /* green flash per heartbeat / idle blink */
#define LED_IDLE_PERIOD_MS  3000u    /* idle blink period                       */

void        led_init(void);                          /* outputs, all off, all AUTO   */
void        led_set(uint8_t led, uint8_t on);        /* direct pin control           */
uint8_t     led_is_on(uint8_t led);
void        led_all(uint8_t on);
const char *led_name(uint8_t led);

/* modes */
led_mode_t  led_mode(uint8_t led);
led_mode_t  led_mode_cycle(uint8_t led);             /* AUTO -> ON -> OFF -> AUTO    */
const char *led_mode_text(uint8_t led);              /* "AUTO (on)", "ON", "OFF" ... */

/* automatic control: only takes effect when the LED is in AUTO mode */
void        led_auto(uint8_t led, uint8_t on);       /* red and yellow               */
void        led_green_beat(uint32_t now_ms);         /* green: flash for one beat    */
void        led_green_update(uint32_t now_ms, uint8_t beats_active); /* every loop    */

/* self-test (non-blocking): red 1 s, yellow 1 s, green 1 s, all 2 s, then back to modes */
void        led_selftest_start(uint32_t now_ms);
uint8_t     led_selftest_update(uint32_t now_ms);    /* step just entered + 1, or 0  */
uint8_t     led_selftest_running(void);

#ifdef __cplusplus
}
#endif

#endif /* STATUS_LED_H */
