/*
 * comms.h - Serial communication: line input and output on two ports (C interface)
 * ECNG3006 Group Project (CoMik) - requirements Q4 and Q7
 *
 *   PORT_UART  the MKR Zero's built-in hardware UART "Serial1":
 *              pin 13 = RX, pin 14 = TX, 115200 baud, 8 data bits, no parity, 1 stop bit.
 *              Connect a 3.3 V USB-UART adapter: adapter TX -> pin 13, adapter RX -> pin 14,
 *              GND -> GND. Do NOT connect the adapter's VCC. This is the main data link.
 *   PORT_USB   the USB port ("Serial"), used for programming and bench testing. It accepts
 *              the same commands, plus one-letter debug keys (see debug_view.h).
 *
 * Commands are text lines ending in Enter (CR, LF or both). Each reply goes back to the
 * port the command came from. The main loop calls comms_poll() and never waits for input.
 */
#ifndef COMMS_H
#define COMMS_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define COMMS_BAUD      115200UL
#define COMMS_LINE_MAX  96u

typedef enum { PORT_UART = 0, PORT_USB = 1, PORT_COUNT = 2 } port_t;

void    comms_init(void);

/* Collect received characters. Returns 1 and fills line when a complete line has
 * arrived on either port (port says which). Call repeatedly until it returns 0. */
uint8_t comms_poll(port_t *port, char *line, size_t size);

/* Send one line (a line ending is added). USB output is skipped while no serial
 * monitor is open, so the program never waits for a missing PC. */
void    comms_send(port_t port, const char *text);
void    comms_sendf(port_t port, const char *fmt, ...);

uint8_t comms_port_open(port_t port);  /* UART: always 1; USB: a monitor is connected */

#ifdef __cplusplus
}
#endif

#endif /* COMMS_H */
