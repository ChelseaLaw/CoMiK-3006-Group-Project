/*
 * comms.cpp - Serial ports (C interface, see comms.h).
 * C++ only because Arduino's Serial and Serial1 objects are C++.
 */
#include <Arduino.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "comms.h"

/* one receive buffer per port, so typing on both ports at once does not mix lines */
static char    rx_buf[PORT_COUNT][COMMS_LINE_MAX];
static uint8_t rx_len[PORT_COUNT];
static uint8_t rx_overflow[PORT_COUNT];

/* port number -> Arduino serial object (Serial1 = UART pins, Serial = USB) */
static Stream *stream_of(port_t p) { return (p == PORT_UART) ? (Stream *)&Serial1 : (Stream *)&Serial; }

/*
 * Start both serial ports. We wait up to 2 s for a USB serial monitor so the
 * start-up messages are not missed, but carry on without one.
 */
extern "C" void comms_init(void)
{
    uint32_t t0;
    Serial1.begin(COMMS_BAUD);              /* hardware UART: pins 13 (RX) and 14 (TX), 8N1 */
    Serial.begin(COMMS_BAUD);               /* native USB: baud value is ignored */
    t0 = millis();
    while (!Serial.dtr() && (millis() - t0) < 2000u) { }   /* give a USB monitor 2 s */
}

/* UART is always treated as open; USB only when a monitor has the port open (DTR) */
extern "C" uint8_t comms_port_open(port_t port)
{
    return (port == PORT_UART) ? 1u : (uint8_t)(Serial.dtr() ? 1u : 0u);
}

/* Add received characters to the port's line buffer; 1 when Enter completes a line. */
static uint8_t collect(port_t p, char *line, size_t size)
{
    Stream *s = stream_of(p);
    while (s->available() > 0) {
        int c = s->read();
        /* Enter: the line is complete (or thrown away if it was too long) */
        if (c == '\r' || c == '\n') {
            uint8_t n = rx_len[p], over = rx_overflow[p];
            rx_len[p] = 0u;
            rx_overflow[p] = 0u;
            if (over) { comms_send(p, "ERR line too long"); continue; }
            if (n == 0u) continue;                        /* empty line, or CR of CR+LF */
            if ((size_t)n >= size) n = (uint8_t)(size - 1u);
            memcpy(line, rx_buf[p], n);
            line[n] = '\0';
            return 1u;
        }
        if (c == 8 || c == 127) {                         /* backspace */
            if (rx_len[p] > 0u) rx_len[p]--;
            continue;
        }
        if (c < 32 || c > 126) continue;                  /* ignore other control bytes */
        /* normal character: add it, or mark the line as too long */
        if (rx_len[p] < COMMS_LINE_MAX - 1u) rx_buf[p][rx_len[p]++] = (char)c;
        else rx_overflow[p] = 1u;
    }
    return 0u;
}

/* Check the UART first, then USB. Returns 1 with the line and the port it came from. */
extern "C" uint8_t comms_poll(port_t *port, char *line, size_t size)
{
    if (collect(PORT_UART, line, size)) { *port = PORT_UART; return 1u; }
    if (collect(PORT_USB, line, size))  { *port = PORT_USB;  return 1u; }
    return 0u;
}

/* Send one line with CR+LF on the end. */
extern "C" void comms_send(port_t port, const char *text)
{
    if (port == PORT_USB && !Serial.dtr()) return;    /* nobody listening on USB */
    stream_of(port)->print(text);
    stream_of(port)->print("\r\n");
}

/* Same as comms_send but with printf-style formatting. */
extern "C" void comms_sendf(port_t port, const char *fmt, ...)
{
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    comms_send(port, buf);
}
