/*
 * rtc_clock.cpp - Real-time clock and device ID (C interface, see rtc_clock.h).
 * C++ only because the RTCZero library is a C++ class.
 */
#include <Arduino.h>
#include <time.h>              /* RTCZero.h uses time_t without including this */
#include <RTCZero.h>
#include <stdio.h>
#include "rtc_clock.h"

/* fixed dates as seconds since 1970 (Unix time) */
#define EPOCH_2000  946684800UL        /* 2000-01-01 00:00:00 */
#define EPOCH_2020  1577836800UL       /* 2020-01-01 00:00:00 */

/* the RTC object, whether the user has set the time, and the device ID text */
static RTCZero rtc;
static uint8_t time_set = 0;
static char    id_text[16] = "";

/* days since 1970-01-01 for a calendar date (valid 1970..2099) */
static uint32_t days_from_date(uint32_t y, uint32_t m, uint32_t d)
{
    static const uint16_t before[12] = { 0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334 };
    uint32_t days = (y - 1970u) * 365u + (y - 1969u) / 4u;   /* leap days before year y */
    days += before[m - 1u] + (d - 1u);
    if (m > 2u && (y % 4u) == 0u) days++;                    /* this year's 29 Feb      */
    return days;
}

/*
 * Start the RTC. If it already has a time after 2020 (it kept running through a
 * reset) we treat the clock as set; otherwise start counting from 2000.
 */
extern "C" void clock_init(void)
{
    rtc.begin(false);                       /* false: keep the time across a reset */
    time_set = (rtc.getEpoch() >= EPOCH_2020) ? 1u : 0u;
    if (!time_set) rtc.setEpoch(EPOCH_2000); /* unknown time: count from 2000-01-01 */
}

extern "C" uint8_t clock_is_set(void) { return time_set; }

/*
 * TIME command: read "YYYY-MM-DDTHH:MM:SS", check every part is a real date and
 * time, then set the RTC. Returns 0 if the text is wrong.
 */
extern "C" uint8_t clock_set_iso(const char *iso)
{
    unsigned y, mo, d, h, mi, s;
    static const uint8_t mdays[12] = { 31, 29, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    char sep;

    if (sscanf(iso, "%4u-%2u-%2u%c%2u:%2u:%2u", &y, &mo, &d, &sep, &h, &mi, &s) != 7) return 0;
    if (sep != 'T' && sep != ' ') return 0;
    if (y < 2020u || y > 2099u || mo < 1u || mo > 12u || d < 1u || d > mdays[mo - 1u] ||
        (mo == 2u && d == 29u && (y % 4u) != 0u) || h > 23u || mi > 59u || s > 59u)
        return 0;

    /* convert the date to seconds since 1970 and load it into the RTC */
    rtc.setEpoch(days_from_date(y, mo, d) * 86400UL + h * 3600UL + mi * 60UL + s);
    time_set = 1u;
    return 1;
}

/* current time in seconds since 1970 */
extern "C" uint32_t clock_epoch(void) { return rtc.getEpoch(); }

/* seconds since 1970 -> "YYYY-MM-DDTHH:MM:SS" text */
extern "C" void clock_epoch_to_iso(uint32_t epoch, char *out, size_t size)
{
    static const uint8_t mdays[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    uint32_t days = epoch / 86400UL, secs = epoch % 86400UL;
    uint32_t y = 1970u, m = 0u;

    for (;;) {                                              /* whole years */
        uint32_t ylen = (y % 4u == 0u) ? 366u : 365u;
        if (days < ylen) break;
        days -= ylen;
        y++;
    }
    for (;;) {                                              /* whole months */
        uint32_t mlen = mdays[m] + ((m == 1u && y % 4u == 0u) ? 1u : 0u);
        if (days < mlen) break;
        days -= mlen;
        m++;
    }
    snprintf(out, size, "%04lu-%02lu-%02luT%02lu:%02lu:%02lu",
             (unsigned long)y, (unsigned long)(m + 1u), (unsigned long)(days + 1u),
             (unsigned long)(secs / 3600UL), (unsigned long)((secs / 60UL) % 60UL),
             (unsigned long)(secs % 60UL));
}

/* current time as text, used for every record */
extern "C" void clock_iso(char *out, size_t size) { clock_epoch_to_iso(rtc.getEpoch(), out, size); }

/* SAMD21 unique 128-bit serial number: four words at fixed flash addresses
 * (datasheet section "Serial Number"). Folded into 32 bits for a short ID. */
extern "C" const char *device_id(void)
{
    if (id_text[0] == '\0') {
        uint32_t w = *(volatile uint32_t *)0x0080A00CUL ^ *(volatile uint32_t *)0x0080A040UL ^
                     *(volatile uint32_t *)0x0080A044UL ^ *(volatile uint32_t *)0x0080A048UL;
        snprintf(id_text, sizeof id_text, "CMK-%08lX", (unsigned long)w);
    }
    return id_text;
}
