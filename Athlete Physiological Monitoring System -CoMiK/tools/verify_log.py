#!/usr/bin/env python3
"""
verify_log.py - check the CRC of every record in a CoMik log file or serial capture.

Works on:
  - SD card files Snnnn.CSV and Snnnn.JSN (copy them from the card to the PC)
  - text saved from the serial monitor: lines starting with "LIVE " or "OK " are
    accepted, other lines (EVT, OK END, ...) are skipped
  - readable OUTPUT TEXT lines ("LIVE #   12  14:03:22 ...") cannot be CRC-checked;
    they are counted and skipped. Use SET OUTPUT CSV or JSON for a capture to verify.

Usage:
  python verify_log.py S0003.CSV
  python verify_log.py S0003.JSN capture.txt

CRC rule (same as the firmware, record.c): CRC-16/CCITT-FALSE (poly 0x1021, init
0xFFFF) over the CSV text of the record without the last ",crc" field. JSON records
are checked by rebuilding that CSV text from their fields.
"""
import json
import sys

# record fields in CSV order (the CRC comes last)
FIELDS = ["seq", "time", "device", "session", "bpm", "bpm_ok",
          "pnn50", "pnn50_ok", "alarm", "cause", "clock_ok"]
HEADER = ",".join(FIELDS + ["crc"])


# CRC-16/CCITT-FALSE, same as crc16_update() in record.c
def crc16(data: bytes) -> int:
    crc = 0xFFFF
    for b in data:
        crc ^= b << 8
        for _ in range(8):
            crc = ((crc << 1) ^ 0x1021) & 0xFFFF if crc & 0x8000 else (crc << 1) & 0xFFFF
    return crc


# CSV record: split off the CRC and check it against the rest of the line
def check_csv(line: str):
    body, _, crc = line.rpartition(",")
    parts = body.split(",")
    if len(parts) != len(FIELDS):
        return False, "wrong number of fields"
    return (len(crc) == 4 and crc16(body.encode()) == int(crc, 16)), parts


# JSON record: rebuild the CSV text from the fields and check the CRC on that
def check_json(line: str):
    try:
        r = json.loads(line)
        body = ",".join([str(r["seq"]), r["time"], r["device"], str(r["session"]),
                         f'{r["bpm"]:.1f}', str(r["bpm_ok"]), f'{r["pnn50"]:.1f}',
                         str(r["pnn50_ok"]), str(r["alarm"]), r["cause"], str(r["clock_ok"])])
        return crc16(body.encode()) == int(r["crc"], 16), body.split(",")
    except (ValueError, KeyError, TypeError) as e:
        return False, str(e)


# check every file given on the command line and print a summary for each
def main(paths):
    total_ok = total_bad = 0
    for path in paths:
        ok = bad = text = 0
        with open(path, encoding="ascii", errors="replace") as f:
            for n, raw in enumerate(f, 1):
                line = raw.strip()
                # remove the LIVE / OK prefix from serial monitor captures
                for prefix in ("LIVE ", "OK "):
                    if line.startswith(prefix):
                        line = line[len(prefix):]
                if line.startswith("#") and line[1:6].strip().isdigit():
                    text += 1                     # readable TEXT record: no full fields
                    continue
                if not line or line.startswith("#") or line == HEADER:
                    continue
                if line.startswith("{"):
                    good, info = check_json(line)
                elif line[0].isdigit():
                    good, info = check_csv(line)
                else:
                    continue                      # EVT, OK END, other messages
                if good:
                    ok += 1
                else:
                    bad += 1
                    print(f"{path}:{n}: DAMAGED  {line[:100]}")
        print(f"{path}: {ok} records OK, {bad} damaged"
              + (f", {text} readable TEXT lines skipped (use OUTPUT CSV/JSON to verify)" if text else ""))
        total_ok += ok
        total_bad += bad
    return 0 if total_bad == 0 else 1


if __name__ == "__main__":
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(2)
    sys.exit(main(sys.argv[1:]))
