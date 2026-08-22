/*
 * ============================================================================
 *  set_rtc — DS3231 time-setter with USB-HID debug output (HidWriter)
 * ----------------------------------------------------------------------------
 *  Button wiring expected by this version:
 *
 *      P1 ---- Button ---- VCC
 *      P1 ---- 10k resistor ---- GND   (recommended pull-down)
 *
 *  Debug output is typed as a USB keyboard.
 *  Open a blank text editor before uploading/running this sketch.
 *
 *  LED is not used.
 * ============================================================================
 */

#include <Arduino.h>
#include <string.h>
#include <stdlib.h>

/* Include our standalone DS3231 driver class */
#include "ds3231.h"

/* Shared USB-HID debug printer (lib/HidWriter) */
#include "HidWriter.h"

/* ----------------------------------------------------------------------------
 * Set this to the UTC offset of the BUILD MACHINE in whole minutes.
 *
 * Tehran / Iran standard time: +03:30 -> (3 * 60 + 30)
 * UTC:                         0
 * India:                       (5 * 60 + 30)
 * New York winter:             -(5 * 60)
 * --------------------------------------------------------------------------*/
#define TIMEZONE_OFFSET_MINUTES (3 * 60 + 30)

/* Optional correction in seconds.
 * 0 is safest.
 * If your compile/upload is always, for example, 10 seconds late, use 10.
 */
#define EXTRA_SECONDS 0

/* Set to 0 if you only want to test reading without writing. */
#define ACTUALLY_WRITE_TIME 1

/* Set to 0 if readback falsely fails but RTC time is written correctly. */
#define VERIFY_READBACK 1

/* Fixed delay before debug typing.
 * This gives you time to focus the text editor.
 * The RTC is already set before this delay.
 */
#define FIXED_DELAY_BEFORE_DEBUG_MS 3000

/* Wait for P1 button before typing debug output.
 * The RTC is already set before this wait.
 *
 * 10000 = wait up to 10 seconds.
 * 0     = do not wait for button.
 */
#define WAIT_FOR_P1_BUTTON_TIMEOUT_MS 10000

#define BUTTON_PIN 1

/* Your button connects P1 to VCC, so pressed = HIGH. */
#define BUTTON_PRESSED HIGH

/* Small delay between typed characters, used by HidWriter.
 * If characters are missing, increase this.
 * If output is too slow, set to 0.
 */
#define DBG_CHAR_DELAY_MS 5

/* ----------------------------------------------------------------------------
 * Date/time parsing and calendar helpers
 * -------------------------------------------------------------------------*/

static bool asciiDigit(char c)
{
    return c >= '0' && c <= '9';
}

static uint8_t daysInMonth(uint16_t y, uint8_t m)
{
    static const uint8_t dim[12] = {
        31, 28, 31, 30, 31, 30,
        31, 31, 30, 31, 30, 31
    };

    if (m < 1 || m > 12)
        return 0;

    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0))
        return 29;

    return dim[m - 1];
}

static bool parseDate(const char *s, uint16_t &year, uint8_t &month, uint8_t &day)
{
    static const char * const months[] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };

    if (!s || strlen(s) < 11 || strchr(s, '?') != 0)
        return false;

    char mon[4] = {s[0], s[1], s[2], 0};

    month = 0;
    for (uint8_t i = 0; i < 12; i++)
    {
        if (strcmp(mon, months[i]) == 0)
        {
            month = i + 1;
            break;
        }
    }

    if (month == 0)
        return false;

    day = (uint8_t)atoi(s + 4);
    year = (uint16_t)atoi(s + 7);

    if (year < 2000 || year > 2099)
        return false;

    uint8_t maxDay = daysInMonth(year, month);
    if (day < 1 || day > maxDay)
        return false;

    return true;
}

static bool parseTime(const char *s, uint8_t &h, uint8_t &m, uint8_t &sec)
{
    if (!s || strlen(s) < 8 || strchr(s, '?') != 0)
        return false;

    if (!asciiDigit(s[0]) || !asciiDigit(s[1]) || s[2] != ':' ||
        !asciiDigit(s[3]) || !asciiDigit(s[4]) || s[5] != ':' ||
        !asciiDigit(s[6]) || !asciiDigit(s[7]))
    {
        return false;
    }

    h = (uint8_t)atoi(s);
    m = (uint8_t)atoi(s + 3);
    sec = (uint8_t)atoi(s + 6);

    return h < 24 && m < 60 && sec < 60;
}

static void previousDay(uint16_t &y, uint8_t &m, uint8_t &d)
{
    if (d > 1)
    {
        d--;
        return;
    }

    if (m == 1)
    {
        m = 12;
        y--;
    }
    else
    {
        m--;
    }

    d = daysInMonth(y, m);
}

static void nextDay(uint16_t &y, uint8_t &m, uint8_t &d)
{
    if (d < daysInMonth(y, m))
    {
        d++;
        return;
    }

    d = 1;

    if (m == 12)
    {
        m = 1;
        y++;
    }
    else
    {
        m++;
    }
}

/* ----------------------------------------------------------------------------
 * DS3231 Object
 * -------------------------------------------------------------------------*/
static DS3231 rtc;

/* ----------------------------------------------------------------------------
 * Wait before typing debug output.
 *
 * The RTC has already been set before this function.
 * This wait only helps you focus the text editor.
 * -------------------------------------------------------------------------*/

static void waitBeforeDebugOutput()
{
#if FIXED_DELAY_BEFORE_DEBUG_MS > 0
    HidWriter::delay(FIXED_DELAY_BEFORE_DEBUG_MS);
#endif

#if WAIT_FOR_P1_BUTTON_TIMEOUT_MS > 0

    /*
     * Button is connected from P1 to VCC.
     * Use INPUT and disable pull-up.
     *
     * Strongly recommended:
     *   external 10k pull-down resistor from P1 to GND.
     */
    pinMode(BUTTON_PIN, INPUT);
    digitalWrite(BUTTON_PIN, LOW);

    uint16_t maxLoops = WAIT_FOR_P1_BUTTON_TIMEOUT_MS / 10;

    for (uint16_t i = 0; i < maxLoops; i++)
    {
        if (digitalRead(BUTTON_PIN) == BUTTON_PRESSED)
        {
            /*
             * Debounce:
             * require several consecutive HIGH readings.
             */
            uint8_t stable = 0;

            for (uint8_t j = 0; j < 5; j++)
            {
                HidWriter::delay(5);

                if (digitalRead(BUTTON_PIN) == BUTTON_PRESSED)
                    stable++;
            }

            if (stable >= 4)
                break;
        }

        HidWriter::delay(10);
    }

    /* Small settle delay. */
    HidWriter::delay(200);

#endif
}

void setup()
{
    uint16_t compileYear = 0;
    uint8_t compileMonth = 1;
    uint8_t compileDay = 1;
    uint8_t compileHour = 0;
    uint8_t compileMinute = 0;
    uint8_t compileSecond = 0;

    uint16_t year = 0;
    uint8_t month = 1;
    uint8_t day = 1;
    uint8_t hour = 0;
    uint8_t minute = 0;
    uint8_t second = 0;

    uint16_t readYear = 0;
    uint8_t readMonth = 1;
    uint8_t readDay = 1;
    uint8_t readHour = 0;
    uint8_t readMinute = 0;
    uint8_t readSecond = 0;

    bool parseOk = false;
    bool prepOk = false;
    bool writeOk = false;
    bool readOk = false;

    /*
     * Error codes:
     *   0 = OK
     *   1 = parse __DATE__/__TIME__ failed
     *   2 = DS3231 write failed
     *   3 = DS3231 read failed
     */
    uint8_t error = 0;

    /* 
     * Initialize I2C and clear the DS3231 oscillator stop flag.
     * This replaces the old TinyWireM.begin() and ds3231Prepare() calls.
     */
    rtc.begin();
    prepOk = true;

    parseOk =
        parseDate(__DATE__, compileYear, compileMonth, compileDay) &&
        parseTime(__TIME__, compileHour, compileMinute, compileSecond);

    if (parseOk)
    {
        year = compileYear;
        month = compileMonth;
        day = compileDay;
        hour = compileHour;
        minute = compileMinute;
        second = compileSecond;

        int32_t totalSeconds =
            ((int32_t)hour * 3600L) +
            ((int32_t)minute * 60L) +
            (int32_t)second;

        totalSeconds += EXTRA_SECONDS;

        /* Convert local compile time to UTC. */
        totalSeconds -= ((int32_t)(TIMEZONE_OFFSET_MINUTES)) * 60L;

        while (totalSeconds < 0)
        {
            totalSeconds += 86400L;
            previousDay(year, month, day);
        }

        while (totalSeconds >= 86400L)
        {
            totalSeconds -= 86400L;
            nextDay(year, month, day);
        }

        hour = (uint8_t)(totalSeconds / 3600L);
        minute = (uint8_t)((totalSeconds / 60L) % 60);
        second = (uint8_t)(totalSeconds % 60L);

#if ACTUALLY_WRITE_TIME
        /* Use our DS3231 class to write the time */
        writeOk = rtc.setTime(year, month, day, hour, minute, second);
        if (!writeOk)
            error = 2;
#else
        writeOk = true;
#endif

#if VERIFY_READBACK
        if (error == 0)
        {
            /* Use our DS3231 class to read back the time */
            readOk = rtc.getTime(
                readYear,
                readMonth,
                readDay,
                readHour,
                readMinute,
                readSecond);

            if (!readOk)
                error = 3;
        }
#endif
    }
    else
    {
        error = 1;
    }

    /*
     * RTC has already been set above.
     * Now wait for button/focus before typing debug output.
     */
    waitBeforeDebugOutput();

    HidWriter::init();

    DBG_PGM("SET_RTC\n");
    DBG_PGM("BTN=P1->VCC\n");

    if (!parseOk)
    {
        DBG_PGM("ERR PARSE\n");
        HidWriter::delay(500);

        while (true)
        {
            HidWriter::delay(1000);
        }
    }

    HidWriter::printDateTime(PSTR("C="), compileYear, compileMonth, compileDay,
                                compileHour, compileMinute, compileSecond);
    HidWriter::delay(100);

    DBG_PGM("TZ=");
    HidWriter::printNum((int32_t)(TIMEZONE_OFFSET_MINUTES));
    HidWriter::printChar('\n');

    DBG_PGM("EX=");
    HidWriter::printNum(EXTRA_SECONDS);
    HidWriter::printChar('\n');

    HidWriter::printDateTime(PSTR("U="), year, month, day, hour, minute, second);
    HidWriter::delay(100);

    DBG_PGM("PREP=");
    HidWriter::printNum(prepOk ? 1 : 0);
    HidWriter::printChar('\n');

#if ACTUALLY_WRITE_TIME
    DBG_PGM("WRITE=");
    HidWriter::printStr(writeOk ? "OK" : "ERR");
    HidWriter::printChar('\n');
#else
    DBG_PGM("WRITE=SKIP\n");
#endif

#if VERIFY_READBACK
    if (error == 2)
    {
        DBG_PGM("READ=SKIP\n");
    }
    else
    {
        DBG_PGM("READ=");
        HidWriter::printStr(readOk ? "OK" : "ERR");
        HidWriter::printChar('\n');

        if (readOk)
        {
            HidWriter::printDateTime(PSTR("R="), readYear, readMonth, readDay,
                                        readHour, readMinute, readSecond);
            HidWriter::delay(100);
        }
    }
#else
    DBG_PGM("READ=SKIP\n");
#endif

    if (error != 0)
    {
        DBG_PGM("FAIL=");
        HidWriter::printNum(error);
        HidWriter::printChar('\n');

        HidWriter::delay(500);

        while (true)
        {
            HidWriter::delay(1000);
        }
    }

    DBG_PGM("DONE\n");

    HidWriter::delay(2000);
}

void loop()
{
    /* One-shot sketch. */
}