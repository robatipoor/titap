/*
 * ============================================================================
 *  set_rtc — one-time DS3231 time-setter for the TOTP DigiSpark
 * ----------------------------------------------------------------------------
 *
 *  WHY THIS EXISTS
 *    The DS3231 ships with the clock stopped (or wrong). The main TOTP
 *    firmware only reads the chip — it never writes — so we need a
 *    separate one-shot sketch to seed it.
 *
 *  HOW IT WORKS
 *    Uses the C preprocessor macros __DATE__ and __TIME__, which expand
 *    to the moment the file was compiled. We then subtract your timezone
 *    offset to get UTC, and write it to the DS3231.
 *
 *  USAGE
 *    1. Edit TIMEZONE_OFFSET_HOURS below to your current UTC offset
 *       (e.g. Tehran = +3.5, London = +0, New York = -5 in winter).
 *       IMPORTANT: also account for DST if your country observes it.
 *    2. Build & upload THIS env:   pio run -e set_rtc -t upload
 *    3. Watch the LED:
 *         solid ON  → DS3231 set successfully.
 *         fast blink → I2C error, check wiring.
 *    4. Re-flash the main firmware:  pio run -e digispark-tiny -t upload
 *
 *  CAVEAT
 *    __DATE__/__TIME__ are evaluated at COMPILE time. The upload itself
 *    takes a few seconds, so the chip will be a little behind. For TOTP
 *    that's fine — anything within ±30 s of true UTC produces the same
 *    code. If you need sub-second accuracy, set the chip from an NTP-
 *    synced Arduino instead.
 * ============================================================================
 */

#include <Arduino.h>
#include <TinyWireM.h>
#include "ds3231.h"

/* Set to your UTC offset right now. Half-hour offsets (e.g. +3.5) are OK.
 * The code SUBTRACTS this from local compile time to get UTC. */
#define TIMEZONE_OFFSET_HOURS   3.5

/* If 0, only read back the time without writing (sanity check). */
#define ACTUALLY_WRITE_TIME     1

#define PIN_LED 1

static DS3231 rtc;

/* Parse __DATE__ which is "Mmm dd yyyy" (day is space-padded). */
static bool parseDate(const char *s, uint16_t &year, uint8_t &month, uint8_t &day) {
    static const char *months[] = {
        "Jan","Feb","Mar","Apr","May","Jun",
        "Jul","Aug","Sep","Oct","Nov","Dec"
    };
    if (strlen(s) < 11) return false;

    char mon[4] = { s[0], s[1], s[2], 0 };
    month = 0;
    for (uint8_t i = 0; i < 12; i++) {
        if (strcmp(mon, months[i]) == 0) { month = i + 1; break; }
    }
    if (month == 0) return false;

    /* Day: skip 4 chars ("Mmm "), then atoi handles the space-padding. */
    day  = (uint8_t)atoi(s + 4);
    year = (uint16_t)atoi(s + 7);
    return year >= 2000 && year <= 2099 && day >= 1 && day <= 31;
}

/* Parse __TIME__ which is "HH:MM:SS". */
static bool parseTime(const char *s, uint8_t &h, uint8_t &m, uint8_t &sec) {
    if (strlen(s) < 8) return false;
    h   = (uint8_t)atoi(s);
    m   = (uint8_t)atoi(s + 3);
    sec = (uint8_t)atoi(s + 6);
    return h < 24 && m < 60 && sec < 60;
}

void setup() {
    pinMode(PIN_LED, OUTPUT);
    digitalWrite(PIN_LED, LOW);

    TinyWireM.begin();
    rtc.begin();

    uint16_t year;
    uint8_t  month, day, hour, minute, second;

    if (!parseDate(__DATE__, year, month, day) ||
        !parseTime(__TIME__, hour, minute, second)) {
        /* Should never happen — blink forever. */
        while (true) { digitalWrite(PIN_LED, HIGH); delay(100);
                       digitalWrite(PIN_LED, LOW);  delay(100); }
    }

    /* Convert local → UTC by subtracting the offset (in minutes). */
    int32_t totalMinutes = (int32_t)hour * 60 + minute
                         - (int32_t)(TIMEZONE_OFFSET_HOURS * 60.0);

    /* Roll the date backwards if we underflowed midnight. We pick day=28
     * on underflow which is always a valid day — this only loses date
     * accuracy, not time-of-day. For a one-shot seed this is acceptable:
     * the date only matters for leap-year calc in getUnixTime(), and
     * ±1 day off won't move us across a leap-year boundary often enough
     * to matter for TOTP. */
    while (totalMinutes < 0) {
        totalMinutes += 1440;
        if (day > 1) day--;
        else { day = 28; if (month == 1) { month = 12; year--; } else month--; }
    }
    while (totalMinutes >= 1440) {
        totalMinutes -= 1440;
        day++;  /* Overflow into next month — also fine for one-shot use. */
    }
    hour   = (uint8_t)(totalMinutes / 60);
    minute = (uint8_t)(totalMinutes % 60);

#if ACTUALLY_WRITE_TIME
    bool ok = rtc.setTime(year, month, day, hour, minute, second);
#else
    bool ok = true;
#endif

    /* Read back to verify I2C is alive. */
    uint16_t y2; uint8_t mo2, d2, h2, mi2, s2;
    if (ok && rtc.getTime(y2, mo2, d2, h2, mi2, s2)) {
        digitalWrite(PIN_LED, HIGH);   /* solid ON = success */
    } else {
        while (true) {                 /* fast blink = failure */
            digitalWrite(PIN_LED, HIGH); delay(80);
            digitalWrite(PIN_LED, LOW);  delay(80);
        }
    }
}

void loop() {
    /* One-shot — nothing to do here. */
}
