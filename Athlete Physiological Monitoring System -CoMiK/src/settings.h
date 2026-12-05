/*
 * settings.h - User settings: storage interval, record count, format, alarm limits,
 *              calibration and PIN (plain C, no Arduino calls)
 * ECNG3006 Group Project (CoMik)
 *
 * Requirement Q8: the user chooses the storage interval (INTERVAL), the number of
 * records to store per session (COUNT) and the storage format (FORMAT: CSV, JSON or
 * BOTH). BOTH is the default and is the setting that meets Q2 ("at least two formats").
 * OUTPUT separately chooses how live data and READ replies look on the terminal:
 * TEXT (readable columns, default), CSV or JSON (for saving and CRC-checking on a PC).
 *
 * In the saved file FORMAT is written as STORE=, so a settings file from firmware 1.0
 * (where FORMAT meant the output look) is not misread: its FORMAT line is ignored.
 *
 * Settings are saved on the SD card as readable "key=value" text with a CRC line at the
 * end, in two alternating files (CFG_A.TXT / CFG_B.TXT). If power fails while one file
 * is being written, its CRC fails and the other (previous) file is used (Q6).
 *
 * Keys (names used by the SET command, value ranges checked by settings_set):
 *   INTERVAL  storage interval, seconds                       1 .. 3600     (5)
 *   COUNT     records stored per session, 0 = no limit        0 .. 1000000  (0)
 *   FORMAT    files written for each session            CSV | JSON | BOTH   (BOTH)
 *   OUTPUT    look of live data, STATUS and READ        TEXT | CSV | JSON   (TEXT)
 *   BPMLO     lower BPM alarm limit                           30 .. 200     (70)
 *   BPMHI     upper BPM alarm limit                           40 .. 250     (130)
 *   UNC       BPM measurement uncertainty added to the limits 0 .. 20       (3)
 *   PNNLO     lower pNN50 alarm limit, %, 0 = off             0.0 .. 100.0  (5.0)
 *   PNNUNC    pNN50 uncertainty subtracted from PNNLO, %      0.0 .. 20.0   (0.0)
 *   PNNGATE   pNN50 alarm only while BPM is at or below this  40 .. 250     (100)
 *   ADCOFS    ADC offset correction, codes                    -200 .. 200   (0)
 *   ADCGAIN   ADC gain correction, 2048 = x1.000              1843 .. 2253  (2048)
 *   VCC       measured 3.3 V rail, mV (code -> mV)            3000 .. 3600  (3300)
 *   PIN       access PIN, 4-8 digits                                        (1234)
 */
#ifndef SETTINGS_H
#define SETTINGS_H

#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* size of the settings text and the longest PIN */
#define SETTINGS_TEXT_MAX  400u
#define PIN_MAX_LEN        8u

/* all user settings (defaults in settings_defaults()) */
typedef struct {
    uint32_t save_seq;       /* increases on every save (picks the newest file)  */
    uint16_t interval_s;
    uint32_t max_records;
    uint8_t  format;         /* storage: FMT_CSV / FMT_JSON / FMT_BOTH (record.h) */
    uint8_t  output;         /* display: FMT_TEXT / FMT_CSV / FMT_JSON           */
    uint16_t bpm_lo, bpm_hi, unc_bpm;
    uint16_t pnn_lo_x10, pnn_unc_x10, pnn_gate_bpm;
    int16_t  adc_offset;
    uint16_t adc_gain;
    uint16_t vcc_mv;
    char     pin[PIN_MAX_LEN + 1u];
} settings_t;

void   settings_defaults(settings_t *s);

/* Change one setting. key is case-insensitive. Returns 1 if accepted; otherwise 0 and
 * a short reason in err. The settings are left unchanged when the value is rejected. */
int    settings_set(settings_t *s, const char *key, const char *value, char *err, size_t errsize);

/* "key=value" lines. with_secret = 0 leaves the PIN out (for display), 1 puts it in and
 * ends with "crc=XXXX" (for the SD card). Returns the length, 0 if it did not fit. */
size_t settings_to_text(const settings_t *s, char *out, size_t size, uint8_t with_secret);

/* Load from the saved text. Returns 1 only if every line is valid and the CRC matches;
 * s is unchanged otherwise. */
int    settings_from_text(settings_t *s, const char *text);

#ifdef __cplusplus
}
#endif

#endif /* SETTINGS_H */
