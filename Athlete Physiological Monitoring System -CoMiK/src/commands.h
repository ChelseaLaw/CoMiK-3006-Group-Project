/*
 * commands.h - Serial command interpreter and live data output (plain C)
 * ECNG3006 Group Project (CoMik) - requirements Q4, Q7, Q8
 *
 * One command per line, not case-sensitive. Replies start with "OK" or "ERR".
 * Unsolicited lines start with "LIVE " (measurements) or "EVT " (alarms, start/stop).
 *
 *   HELP                       list of commands
 *   INFO                       device ID, firmware, state, clock, SD card, session
 *   AUTH <pin>                 log in on this port (needed for everything marked *)
 *   LOGOUT                     log out on this port
 *   TIME                       show the clock
 *   TIME YYYY-MM-DDTHH:MM:SS   * set the clock
 *   START / STOP               * start / stop measuring (same as the SW2 button)
 *   STATUS                     * the current measurement, one record line
 *   LIVE ON | OFF              * live measurements once a second (on after AUTH)
 *   ACK                        * silence the alarm (same as the SW3 button)
 *   GET                        current settings (the PIN is never shown)
 *   SET <key> <value>          * change a setting, only while stopped (see settings.h)
 *   LIST                       * stored sessions and file sizes, only while stopped
 *   READ <n> [count] [CSV|JSON] * stored records of session n (last `count`, 0 = all),
 *                                each checked against its CRC, only while stopped
 *
 * Security (Q4): measurement data (LIVE, STATUS, READ, LIST) is only sent to a port
 * after AUTH with the correct PIN. Three wrong PINs lock that port for 30 s. Logging in
 * on one port does not log in the other. Everything is lost on reset.
 * Traceability (Q4): every record carries the device ID, session, sequence number,
 * time, clock_ok flag and a CRC (see record.h).
 */
#ifndef COMMANDS_H
#define COMMANDS_H

#include <stdint.h>
#include "comms.h"
#include "record.h"

#ifdef __cplusplus
extern "C" {
#endif

/* firmware version and PIN lockout rules (decision D09) */
#define FIRMWARE_VERSION   "1.1"
#define AUTH_MAX_TRIES     3u
#define AUTH_LOCK_MS       30000u

void    commands_init(void);
void    commands_handle(port_t port, char *line);

/* Send to every port that is logged in and has live output on. */
void    commands_broadcast(const char *text);
void    commands_broadcast_record(const record_t *r);  /* "LIVE " + record in FORMAT */

#ifdef __cplusplus
}
#endif

#endif /* COMMANDS_H */
