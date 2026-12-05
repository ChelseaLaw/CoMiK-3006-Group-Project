/*
 * rtc_clock.h - Real-time clock for time-stamping records (C interface)
 * ECNG3006 Group Project (CoMik)
 *
 * Uses the SAMD21's built-in RTC (RTCZero library) driven by the MKR Zero's 32.768 kHz
 * crystal. The board has no clock battery, so after power is lost the time restarts at
 * 2000-01-01 and must be set again with the TIME command. Every record carries
 * clock_ok = 0 until the time has been set, so readings with an unknown time are never
 * mistaken for correctly time-stamped ones.
 *
 * The RTC keeps running through a reset (e.g. after uploading code) as long as power
 * stays on; clock_init() keeps that time and treats it as set if it is after 2020.
 *
 * Also provides the unique device ID used for traceability: "CMK-" followed by 8 hex
 * digits made from the SAMD21's 128-bit factory serial number.
 */
#ifndef RTC_CLOCK_H
#define RTC_CLOCK_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void        clock_init(void);
uint8_t     clock_is_set(void);                   /* 1 = user set the time       */
uint8_t     clock_set_iso(const char *iso);       /* "YYYY-MM-DDTHH:MM:SS", 1 = ok */
uint32_t    clock_epoch(void);                    /* seconds since 1970-01-01    */
void        clock_iso(char *out, size_t size);    /* current time as text        */
void        clock_epoch_to_iso(uint32_t epoch, char *out, size_t size);

const char *device_id(void);                      /* "CMK-xxxxxxxx"              */

#ifdef __cplusplus
}
#endif

#endif /* RTC_CLOCK_H */
