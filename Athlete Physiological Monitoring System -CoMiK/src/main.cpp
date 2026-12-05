/*
 * main.cpp - Athlete pulse monitor: BPM, pNN50, alarm, SD storage, serial link
  * Athlete Physiological Monitoring System - CoMiK
  * Reads the pulse from the finger sensor, works out heart rate (BPM) and pNN50,
  * sounds an alarm when they go out of range, stores readings on the SD card and
  * sends them to the PC over the serial link.
  *
 * ECNG3006 Group Project (CoMik), Arduino MKR Zero
 *
 * Program model: cyclic executive (foreground/background).
 *   Foreground: the TC3 timer interrupt samples the sensor every 10 ms (sampler.c).
 *   Background: loop() below runs the tasks in a fixed order, each one short and
 *   non-blocking, then sleeps until the next interrupt (__WFI). Any interrupt (timer,
 *   1 ms system tick, UART or USB data) wakes it up.
 * Sampling in the interrupt keeps the 10 ms timing exact even when an SD write or a
 * long serial reply takes tens of milliseconds; the samples just wait in the queue.
 *
 * Module overview:
 *   sampler     timer interrupt + ADC, sample queue, IR emitter, ADC calibration
 *   bpm         beat detection and BPM from A0
 *   pnn50       pNN50 from successive beat intervals
 *   alarm       BPM / pNN50 limit checks, acknowledge, auto clear
 *   monitor     START/STOP state, records every second, links everything together
 *   record      record formats (CSV, JSON) and CRC-16
 *   storage     SD card files (both formats), settings files
 *   settings    user settings with range checks
 *   rtc_clock   real-time clock for time stamps, device ID
 *   comms       hardware UART (Serial1, pins 13/14) and USB serial line I/O
 *   commands    command interpreter, PIN login, live output
 *   debug_view  bench-test views on the USB monitor
 *   status_led, buzzer, button   outputs and inputs
 *
 * Pins: A0 PPG_OUT, A1 S_RAW, A2 AMB, D0 SW2 START/STOP, D1 SW3 ALARM-ACK,
 *       D2 red LED, D3 yellow LED, D4 green LED, D5 buzzer, D7 IR emitter,
 *       D13 UART RX, D14 UART TX, built-in micro-SD slot.
 */
#include <Arduino.h>
#include "comms.h"
#include "commands.h"
#include "monitor.h"
#include "debug_view.h"

/* buffer that holds one typed command line until Enter is pressed */
static char cmd_line[COMMS_LINE_MAX];

/*
 * setup() runs once at power-up or reset.
 * Order matters: serial first so we can see any start-up messages, then the
 * hardware and saved settings, then the command handler and bench views.
 */
void setup(void)
{
    comms_init();          /* serial ports first, so start-up messages can be seen */
    monitor_init();        /* pins, ADC + timer, clock, SD card, saved settings     */
    commands_init();
    dbg_init();

    {
        /* SR-F01: say whether every interface came up and whether it is ready to
         * monitor (no SD card or clock not set is reported, not hidden) */
        /* build the start-up line (SD card, clock, settings) and send it to both ports */
        static char ready[200];
        monitor_ready_report(ready, sizeof ready);
        comms_sendf(PORT_UART, "EVT %s fw=%s - type HELP", ready, FIRMWARE_VERSION);
        comms_send(PORT_USB, "=== CoMik athlete monitor - type HELP (commands) or h (bench keys) ===");
        comms_sendf(PORT_USB, "EVT %s fw=%s", ready, FIRMWARE_VERSION);
    }
}

/*
 * loop() runs forever. Each pass does a few short jobs in the same order and
 * then the processor sleeps until the next interrupt wakes it up.
 */
void loop(void)
{
    port_t port;

    /* 1. commands from the UART and USB ports (one complete line at a time) */
    while (comms_poll(&port, cmd_line, sizeof cmd_line)) commands_handle(port, cmd_line);

    /* 2. sampling queue, beat detection, records, storage, alarm, LEDs, buzzer */
    monitor_poll(millis());

    /* 3. nothing left to do: sleep until the next interrupt (saves power, Q6) */
    __WFI();
}
