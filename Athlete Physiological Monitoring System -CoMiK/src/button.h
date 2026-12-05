/*
 * button.h - Push buttons (plain C)
 * ECNG3006 Group Project (CoMik)
 *
 *   SW2 START/STOP  on D0: starts or stops a measuring session
 *   SW3 ALARM-ACK   on D1: silences the alarm
 *
 * Each button connects its pin to GND when pressed; the internal pull-up holds the pin
 * HIGH otherwise. A press is reported once, after the pin has been stable LOW for 30 ms
 * (debounce). Change the pin numbers here if your wiring is different.
 */
#ifndef BUTTON_H
#define BUTTON_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* pin numbers and debounce time */
#define BTN_START_PIN       0u
#define BTN_ACK_PIN         1u
#define BUTTON_DEBOUNCE_MS  30u

/* button numbers used by the rest of the code */
enum { BTN_START = 0, BTN_ACK = 1, BTN_COUNT = 2 };

void    buttons_init(void);
uint8_t button_pressed(uint8_t btn, uint32_t now_ms);   /* 1 once per debounced press */

#ifdef __cplusplus
}
#endif

#endif /* BUTTON_H */
