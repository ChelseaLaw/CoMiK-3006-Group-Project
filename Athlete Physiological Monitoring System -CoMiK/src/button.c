/*
 * button.c - Debounced push buttons (plain C). See button.h.
 */
#include <Arduino.h>
#include "button.h"

/* pin for each button, same order as BTN_START / BTN_ACK */
static const uint8_t pin[BTN_COUNT] = { BTN_START_PIN, BTN_ACK_PIN };
static uint8_t  last_raw[BTN_COUNT];      /* last reading                 */
static uint8_t  stable[BTN_COUNT];        /* debounced state              */
static uint32_t changed_ms[BTN_COUNT];    /* time of the last raw change  */

/* Set both pins as inputs with pull-ups and read their starting state. */
void buttons_init(void)
{
    uint8_t i;
    for (i = 0; i < BTN_COUNT; i++) {
        pinMode(pin[i], INPUT_PULLUP);
        last_raw[i] = stable[i] = (uint8_t)digitalRead(pin[i]);
        changed_ms[i] = millis();
    }
}

/*
 * Called every loop for each button. Returns 1 only once per press, after the
 * pin has stayed LOW for 30 ms (contact bounce ignored).
 */
uint8_t button_pressed(uint8_t b, uint32_t now_ms)
{
    uint8_t r;
    if (b >= BTN_COUNT) return 0u;
    r = (uint8_t)digitalRead(pin[b]);

    if (r != last_raw[b]) {                    /* contacts moving: restart the timer */
        last_raw[b] = r;
        changed_ms[b] = now_ms;
    }
    if ((now_ms - changed_ms[b]) >= BUTTON_DEBOUNCE_MS && r != stable[b]) {
        stable[b] = r;
        if (r == LOW) return 1u;               /* new press (pressed = LOW) */
    }
    return 0u;
}
