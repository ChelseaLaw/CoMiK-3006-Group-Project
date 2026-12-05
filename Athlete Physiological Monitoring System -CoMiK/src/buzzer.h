/*
 * buzzer.h - Piezo buzzer BZ1 (PT-2040PO) on D5 via R18 470 R
 * ECNG3006 Group Project (CoMik)
 *
 * The PT-2040PO is a passive piezo: it needs an AC square wave, which Arduino's tone()
 * makes. tone() can only be called from C++, so buzzer.cpp is a 3-function C++ wrapper
 * with a C interface; every other module stays plain C.
 * Peak pin current = 3.3 V / 470 R = 7 mA (MKR pin limit 7 mA).
 */
#ifndef BUZZER_H
#define BUZZER_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* buzzer pin and tone frequency */
#define BUZZER_PIN  5u
#define BUZZER_HZ   4000u        /* PT-2040PO resonant frequency */

void    buzzer_init(void);
void    buzzer_set(uint8_t on);  /* only changes the output when the state changes */
uint8_t buzzer_is_on(void);

#ifdef __cplusplus
}
#endif

#endif /* BUZZER_H */
