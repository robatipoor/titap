/*
 * ============================================================================
 *  set_rtc — DS3231 time-setter with DigiKeyboard debug output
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
#include <DigiKeyboard.h>
#include <string.h>
#include <stdlib.h>

/* Include our standalone DS3231 driver class */
#include "ds3231.h"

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

/* Small delay between typed characters.
 * If characters are missing, increase this.
 * If output is too slow, set to 0.
 */
#define DEBUG_CHAR_DELAY_MS 5

#if DEBUG_CHAR_DELAY_MS > 0
#define DBG_DELAY(ms) DigiKeyboard.delay(ms)
#else
#define DBG_DELAY(ms)
#endif

/* ----------------------------------------------------------------------------
 * Debug keyboard helpers
 * -------------------------------------------------------------------------*/

static void printChar(char c)
{
    char tmp[2] = {c, '\0'};
    DigiKeyboard.print(tmp);
    DBG_DELAY(DEBUG_CHAR_DELAY_MS);
}

static void printStr(const char *s)
{
    while (*s)
    {
        printChar(*s);
        s++;
    }
}

static void printNum(int32_t v)
{
    uint32_t u;

    if (v < 0)
    {
        printChar('-');
        /* Safe for INT32_MIN. */
        u = (uint32_t)(-(v + 1));
        u++;
    }
    else
    {
        u = (uint32_t)v;
    }

    if (u == 0)
    {
        printChar('0');
        return;
    }

    char buf[10];
    uint8_t n = 0;

    while (u > 0)
    {
        buf[n++] = (char)('0' + (u % 10));
        u /= 10;
    }

    while (n > 0)
    {
        printChar(buf[--n]);
    }
}

static void print2(uint8_t v)
{
    printChar((char)('0' + (v / 10)));
    printChar((char)('0' + (v % 10)));
}

static void printDateTime(
    const char *label,
    uint16_t year,
    uint8_t month,
    uint8_t day,
    uint8_t hour,
    uint8_t minute,
    uint8_t second)
{
    printStr(label);

    printNum((int32_t)year);
    printChar('-');
    print2(month);
    printChar('-');
    print2(day);
    printChar(' ');

    print2(hour);
    printChar(':');
    print2(minute);
    printChar(':');
    print2(second);
    printChar('\n');

    DigiKeyboard.delay(100);
}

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
    DigiKeyboard.delay(FIXED_DELAY_BEFORE_DEBUG_MS);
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
                DigiKeyboard.delay(5);

                if (digitalRead(BUTTON_PIN) == BUTTON_PRESSED)
                    stable++;
            }

            if (stable >= 4)
                break;
        }

        DigiKeyboard.delay(10);
    }

    /* Small settle delay. */
    DigiKeyboard.delay(200);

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

    DigiKeyboard.sendKeyStroke(0);
    DigiKeyboard.delay(500);

    printStr("SET_RTC\n");
    printStr("BTN=P1->VCC\n");

    if (!parseOk)
    {
        printStr("ERR PARSE\n");
        DigiKeyboard.delay(500);

        while (true)
        {
            DigiKeyboard.delay(1000);
        }
    }

    printDateTime("C=", compileYear, compileMonth, compileDay,
                  compileHour, compileMinute, compileSecond);

    printStr("TZ=");
    printNum((int32_t)(TIMEZONE_OFFSET_MINUTES));
    printChar('\n');

    printStr("EX=");
    printNum(EXTRA_SECONDS);
    printChar('\n');

    printDateTime("U=", year, month, day, hour, minute, second);

    printStr("PREP=");
    printNum(prepOk ? 1 : 0);
    printChar('\n');

#if ACTUALLY_WRITE_TIME
    printStr("WRITE=");
    printStr(writeOk ? "OK" : "ERR");
    printChar('\n');
#else
    printStr("WRITE=SKIP\n");
#endif

#if VERIFY_READBACK
    if (error == 2)
    {
        printStr("READ=SKIP\n");
    }
    else
    {
        printStr("READ=");
        printStr(readOk ? "OK" : "ERR");
        printChar('\n');

        if (readOk)
        {
            printDateTime("R=", readYear, readMonth, readDay,
                          readHour, readMinute, readSecond);
        }
    }
#else
    printStr("READ=SKIP\n");
#endif

    if (error != 0)
    {
        printStr("FAIL=");
        printNum(error);
        printChar('\n');

        DigiKeyboard.delay(500);

        while (true)
        {
            DigiKeyboard.delay(1000);
        }
    }

    printStr("DONE\n");

    DigiKeyboard.delay(2000);
}

void loop()
{
    /* One-shot sketch. */
}