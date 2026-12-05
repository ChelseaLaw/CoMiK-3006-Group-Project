# CoMik athlete pulse monitor — firmware

Arduino MKR Zero firmware that measures pulse rate (BPM) and pNN50 from the IR sensor, sounds an alarm when they go out of range, stores time-stamped records on the SD card in CSV and JSON, and reports live data and stored data over the board's hardware UART.

Open this folder on its own in VS Code (File → Open Folder), then PlatformIO: Build → Upload → Serial Monitor.

## What it covers

| Req | How |
|---|---|
| Q1 calibration / error | ADC offset and gain correction in hardware (`SET ADCOFS`, `SET ADCGAIN`), measured 3.3 V rail (`SET VCC`); BPM error allowance `UNC` used by the alarm; bench views `v`, `s`, `w` for the calibration tests |
| Q2 BPM + storage | BPM every beat; one record every `INTERVAL` s written to `Snnnn.CSV` and/or `Snnnn.JSN` on the SD card (`FORMAT BOTH`, the default, writes both), time-stamped by the on-chip real-time clock |
| Q3 pNN50 | 30 s rolling window, updated every 5 s, valid with ≥ 20 beat pairs |
| Q4 live, verifiable, secured, traceable | one record per second on the UART (`LIVE …`) only after `AUTH <pin>`; every record has device ID, session, sequence number, time, `clock_ok` and a CRC-16 |
| Q5 audible alarm | BPM < BPMLO − UNC or > BPMHI + UNC (2 beats), pNN50 < PNNLO − PNNUNC while BPM ≤ PNNGATE (2 updates); 4 kHz beeping + red LED; SW3 / `ACK` silences |
| Q6 power / power loss | when stopped: IR emitter, sampling timer and buzzer off, files closed, CPU sleeps between interrupts; when running each record is flushed immediately, damaged lines are detected by CRC, settings kept in two alternating files |
| Q7 examine stored data | `LIST`, `READ <session> [count] [CSV|JSON]` over the UART (each line checked against its CRC) |
| Q8 user settings | `SET INTERVAL`, `SET COUNT`, `SET FORMAT CSV\|JSON\|BOTH` (which files are stored), all saved on the SD card |
| SR-F01 start-up report | first line after power-up: `EVT READY sd=OK clock=NOT_SET settings=loaded store=BOTH output=TEXT …`, or `EVT READY_NO_STORAGE sd=MISSING …` when the card is missing; repeated by `INFO` while stopped |

## Wiring added to the existing circuit

Everything already on the board stays the same (A0 PPG_OUT, A1 S_RAW, A2 AMB, D7 IR emitter, D2/D3/D4 LEDs, D5 buzzer, D1 SW3).

| What | Connection |
|---|---|
| SW2 START/STOP | push button from **D0** to GND (internal pull-up). If your SW2 is on another pin, change `BTN_START_PIN` in `src/button.h`. |
| UART link (Serial1) | 3.3 V USB-UART adapter: adapter **TX → pin 13 (RX)**, adapter **RX → pin 14 (TX)**, **GND → GND**. Do **not** connect the adapter's VCC. 115200 baud, 8N1. |
| SD card | micro-SD card (FAT16/FAT32) in the MKR Zero's built-in slot. |

## First use

1. Insert the SD card, upload, open the serial monitor (USB) or a terminal on the UART adapter at 115200 baud.
2. `AUTH 1234` (the default PIN), then `SET PIN <your 4–8 digit PIN>` straight away.
3. `TIME 2026-11-27T09:00:00` — set the clock after every power-up (the board has no clock battery; records show `clock_ok=0` until it is set).
4. Choose settings, e.g. `SET INTERVAL 5`, `SET COUNT 0`, `SET FORMAT BOTH`, `SET OUTPUT TEXT`. `GET` shows them all.
5. Press SW2 or type `START`. Live records arrive once a second. Press SW2 or type `STOP` to end the session.
6. `LIST`, then `READ 1` (or `READ 1 20 JSON` for the last 20 records as JSON).

Upgrading from firmware 1.0: the old `FORMAT` setting (which meant the output look) is ignored when the settings file is loaded, so storage starts as `BOTH` and output as `TEXT`. Type `GET` once to check.

Forgotten PIN: take the SD card out, delete `CFG_A.TXT` and `CFG_B.TXT` on a PC; the board goes back to the defaults.

## Commands (one per line, not case-sensitive; * = AUTH needed)

| Command | Purpose |
|---|---|
| `HELP`, `INFO` | commands; device ID, state, clock, SD card, session, lost samples |
| `AUTH <pin>`, `LOGOUT` | log in / out on this port (3 wrong PINs lock the port for 30 s) |
| `TIME` / `TIME YYYY-MM-DDTHH:MM:SS`* | show / set the clock |
| `START`*, `STOP`* | start / stop measuring (same as SW2) |
| `STATUS`* | current measurement as one record |
| `LIVE ON` / `LIVE OFF`* | live records once a second (on after AUTH) |
| `ACK`* | silence the alarm (same as SW3) |
| `GET` | settings (PIN never shown) |
| `SET <key> <value>`* | change a setting (only while stopped) — keys below |
| `LIST`* | sessions on the card (only while stopped) |
| `READ <n> [count] [TEXT\|CSV\|JSON]`* | records of session n in the chosen look (default: `OUTPUT`), each CRC-checked; damaged lines marked `#BAD` (only while stopped). Reads whichever file the session has |

| Key | Meaning | Range (default) |
|---|---|---|
| INTERVAL | seconds between stored records | 1–3600 (5) |
| COUNT | records stored per session, 0 = no limit | 0–1000000 (0) |
| FORMAT | files stored for each session | CSV / JSON / BOTH (BOTH) |
| OUTPUT | how live data, STATUS and READ look | TEXT / CSV / JSON (TEXT) |
| BPMLO, BPMHI | BPM alarm limits | 30–200 (70), 40–250 (130) |
| UNC | BPM measurement uncertainty added to the limits | 0–20 (3) |
| PNNLO | pNN50 alarm limit, %, 0 = off | 0–100.0 (5.0) |
| PNNUNC | pNN50 uncertainty, % | 0–20.0 (0.0) |
| PNNGATE | pNN50 alarm only at or below this BPM | 40–250 (100) |
| ADCOFS, ADCGAIN, VCC | ADC calibration | ±200 (0), 1843–2253 (2048), 3000–3600 mV (3300) |
| PIN | access PIN | 4–8 digits (1234) |

Lines the board sends by itself: `LIVE <record>`, `EVT ALARM BPM_HIGH 135.2 BPM`, `EVT ALARM_ACK`, `EVT ALARM_CLEAR`, `EVT LOG_FULL`, `EVT SD_ERROR`, `EVT STARTED/STOPPED (button)`.

## Record format

Readable output (`OUTPUT TEXT`, the default) for people at a terminal. A column legend is repeated every 20 live lines; invalid values show as `--.-`, and `?` after the time means the clock was not set:

```
#  seq  time       pulse       HRV             state              | source  (? after time = clock not set)
LIVE #   12  14:03:22   BPM  72.3   pNN50  23.5 %   OK                 | CMK-1A2B3C4D S3 crc EB89
LIVE #   13  14:03:23   BPM  --.-   pNN50  --.- %   NO VALID PULSE     | CMK-1A2B3C4D S3 crc AF52
LIVE #   40  14:03:50   BPM 135.2   pNN50  23.5 %   ALARM BPM_HIGH     | CMK-1A2B3C4D S3 crc B596
```

TEXT lines show the CRC but cannot be checked by `verify_log.py`. For a capture you want to verify, use `SET OUTPUT CSV` or `SET OUTPUT JSON`. The stored files are always CSV/JSON:

```
CSV : 12,2026-11-25T14:03:22,CMK-1A2B3C4D,3,72.3,1,23.5,1,0,none,1,EB89
JSON: {"seq":12,"time":"2026-11-25T14:03:22","device":"CMK-1A2B3C4D","session":3,"bpm":72.3,"bpm_ok":1,"pnn50":23.5,"pnn50_ok":1,"alarm":0,"cause":"none","clock_ok":1,"crc":"EB89"}
```

`seq` = seconds since START, so a stored record matches the live line sent at the same second (same CRC). The CRC is CRC-16/CCITT-FALSE over the CSV text without `,crc`. Check any file or serial capture on a PC with `python tools/verify_log.py S0003.CSV S0003.JSN capture.txt`.

## Bench views (USB serial monitor, after AUTH)

The bench views are quiet after login, so they don't mix with the live records. Type one letter + Enter: `b` BPM lines, `f` filtered wave with beat marks, `v` voltage table, `w` wave bars, `s` 1 s summary, `0/1/2` select A0/A1/A2, `t` timing figures, `q` quiet, `e` IR on/off, `i` invert beat polarity, `z` buzzer test, `k` ack, `l` LED self-test, `r/y/g` LED modes, `h` help. `f`, `v`, `w`, `s` sample the sensor even when not measuring.

## Calibration (Q1)

1. Measure the 3.3 V pin with the DMM → `SET VCC <mV>`.
2. A0 to GND, view `v`: the A0 code is the offset error → `SET ADCOFS <code>`.
3. A0 to a known voltage near 3 V (DMM), view `v`: `ADCGAIN = 2048 × ideal code ÷ measured code` (ideal = V ÷ VCC × 4095) → `SET ADCGAIN <value>`. Repeat step 3 to confirm.
4. BPM: ≥ 10 paired readings against a counted pulse or a commercial oximeter; set `UNC` to the measured error (rounded up).

## Program model and timing

Cyclic executive: the TC3 timer interrupt reads A0 every 10 ms into a 64-sample queue (about 40 µs per interrupt); `loop()` handles commands, drains the queue (beat detection and the 5 s pNN50 task), updates the alarm and switches the buzzer **before** the 1 s record/SD task (so a slow SD write cannot delay the alarm past the 100 ms deadline), then updates the LEDs and sleeps (`__WFI`) until the next interrupt. Because sampling is interrupt-driven, an SD write or a long reply only delays processing, never the sample timing. The ADC is only used inside the interrupt (shared-resource rule); the sample queue has one writer (interrupt) and one reader (loop). Key `t` shows the longest interrupt, the deepest queue and lost samples for the performance analysis.

## Tests

- `test_pc/test_logic.c`: 61 PC tests of CRC, all record formats including the readable TEXT line, damaged/half-written line detection, settings checks and saving (including loading a 1.0 settings file), all alarm rules, and slow-pulse (35 BPM) detection for the real 45 BPM limit.
  `gcc -Wall -Isrc test_pc/test_logic.c src/record.c src/settings.c src/alarm.c src/bpm.c -lm -o test_logic && ./test_logic`
- On hardware, suggested checks: power cut during a session then `READ` (at most the last line marked `#BAD`); remove the SD card while running (`EVT SD_ERROR`, red LED blinks, measuring continues); wrong PIN ×3 (lock); `COUNT 10` (`EVT LOG_FULL` after 10 records); alarm tests by temporarily setting `BPMHI` below your resting rate.

## Files

| File | Purpose |
|---|---|
| `src/main.cpp` | setup and the main loop |
| `src/monitor.c/.h` | START/STOP, records, storage and live timing, alarm, LEDs |
| `src/sampler.c/.h` | 10 ms timer interrupt, ADC, sample queue, IR emitter, calibration |
| `src/bpm.c/.h`, `src/pnn50.c/.h` | beat detection / BPM, pNN50 |
| `src/alarm.c/.h` | alarm rules |
| `src/record.c/.h` | CSV / JSON records, CRC-16 |
| `src/storage.cpp/.h` | SD card files |
| `src/settings.c/.h` | settings, ranges, saved text format |
| `src/comms.cpp/.h`, `src/commands.c/.h` | UART + USB lines, command interpreter, PIN login |
| `src/rtc_clock.cpp/.h` | real-time clock, device ID |
| `src/debug_view.c/.h` | bench views |
| `src/status_led.c/.h`, `src/buzzer.cpp/.h`, `src/button.c/.h` | LEDs, buzzer, buttons |
| `tools/verify_log.py` | PC CRC checker |
