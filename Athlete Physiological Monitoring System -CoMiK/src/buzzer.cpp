/*
 * buzzer.cpp - Piezo buzzer on D5 (C interface, see buzzer.h).
 * C++ only because Arduino's tone()/noTone() are C++ functions.
 */
#include <Arduino.h>
#include "buzzer.h"

/* remembers whether the tone is currently playing */
static uint8_t buzz_on = 0;

/* buzzer pin as output, silent at start-up */
extern "C" void buzzer_init(void)
{
    pinMode(BUZZER_PIN, OUTPUT);
    digitalWrite(BUZZER_PIN, LOW);
    buzz_on = 0;
}

/*
 * Turn the tone on or off. tone() is only called when the state changes, because
 * calling it every loop would keep restarting the waveform.
 */
extern "C" void buzzer_set(uint8_t on)
{
    if (on && !buzz_on) {
        tone(BUZZER_PIN, BUZZER_HZ);
        buzz_on = 1;
    } else if (!on && buzz_on) {
        noTone(BUZZER_PIN);
        digitalWrite(BUZZER_PIN, LOW);     /* leave the pin low (no DC on the piezo) */
        buzz_on = 0;
    }
}

extern "C" uint8_t buzzer_is_on(void) { return buzz_on; }
