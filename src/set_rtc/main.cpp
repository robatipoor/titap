/*
 * ============================================================================
 *  set_rtc — DS3231 time-setter with USB-HID debug output
 * ----------------------------------------------------------------------------
 *  Behavior:
 *    - RTC is set automatically at power-up from __DATE__/__TIME__.
 *    - Compile-machine local time is converted to UTC before writing.
 *    - Writing the RTC is unconditional.
 *    - Readback is always attempted after a successful write.
 *    - Debug output is typed only after the P1 button is pressed.
 *    - Every typed debug line starts with '#'.
 *
 *  Button wiring expected by this version:
 *
 *      P1 ---- Button ---- VCC
 *      P1 ---- 10k resistor ---- GND   recommended pull-down
 *
 *  Debug output is typed as a USB keyboard.
 *  Open a blank text editor, then press the P1 button.
 * ============================================================================
 */

#include <Arduino.h>
#include <string.h>
#include <stdlib.h>

#include "ds3231.h"
#include "HidWriter.h"
#include "DateTime.h"

/* ----------------------------------------------------------------------------
 * Build-machine timezone configuration
 *
 * Set this to the UTC offset of the BUILD MACHINE in whole minutes.
 *
 * Tehran / Iran standard time: +03:30 -> (3 * 60 + 30)
 * UTC:                         0
 * India:                       (5 * 60 + 30)
 * New York winter:             -(5 * 60)
 * --------------------------------------------------------------------------*/
#define BUILD_MACHINE_UTC_OFFSET_MINUTES (3 * 60 + 30)

/*
 * Optional correction in seconds.
 *
 * 0 is safest.
 * If your compile/upload is always, for example, 10 seconds late, use 10.
 */
#define BUILD_TIME_CORRECTION_SECONDS 0

/*
 * Button configuration.
 */
#define POST_BUTTON_PRESS_DELAY_MS 200

#define BUTTON_INPUT_PIN 1
#define BUTTON_PRESSED_LEVEL HIGH

#define BUTTON_DEBOUNCE_SAMPLE_COUNT 5
#define BUTTON_DEBOUNCE_REQUIRED_COUNT 4
#define BUTTON_DEBOUNCE_SAMPLE_INTERVAL_MS 5
#define BUTTON_POLL_INTERVAL_MS 10

/* ----------------------------------------------------------------------------
 * Failure codes
 *
 * failureCode = 0 means no failure.
 *
 * 1 = failed to parse __DATE__/__TIME__
 * 2 = failed to write DS3231 time
 * 3 = failed to read back DS3231 time
 * 4 = DS3231 did not respond on I2C
 * -------------------------------------------------------------------------*/
enum RtcFailureCode
{
    RtcFailureParse = 1,
    RtcFailureWrite = 2,
    RtcFailureRead = 3,
    RtcFailureNoDevice = 4
};

/* ----------------------------------------------------------------------------
 * RTC helper
 * -------------------------------------------------------------------------*/
static bool writeDateTimeToRtc(const RtcDateTime &dateTime)
{
    if (!DS3231::setTime(dateTime))
        return false;

    /*
     * commitTime() is used after a successful write so that a failed write
     * does not make stale RTC contents appear trustworthy.
     */
    return DS3231::commitTime();
}

/* ----------------------------------------------------------------------------
 * Button helper
 * -------------------------------------------------------------------------*/
static void waitUntilButtonIsPressed(void)
{
    /*
     * Button is connected from P1 to VCC.
     * Use INPUT and disable pull-up.
     *
     * Strongly recommended:
     *   external 10k pull-down resistor from P1 to GND.
     */
    pinMode(BUTTON_INPUT_PIN, INPUT);
    digitalWrite(BUTTON_INPUT_PIN, LOW);

    while (true)
    {
        if (digitalRead(BUTTON_INPUT_PIN) == BUTTON_PRESSED_LEVEL)
        {
            /*
             * Debounce:
             * require several consecutive pressed readings.
             */
            uint8_t stablePressCount = 0;

            for (uint8_t sampleIndex = 0;
                 sampleIndex < BUTTON_DEBOUNCE_SAMPLE_COUNT;
                 sampleIndex++)
            {
                HidWriter::delay(BUTTON_DEBOUNCE_SAMPLE_INTERVAL_MS);

                if (digitalRead(BUTTON_INPUT_PIN) == BUTTON_PRESSED_LEVEL)
                    stablePressCount++;
            }

            if (stablePressCount >= BUTTON_DEBOUNCE_REQUIRED_COUNT)
            {
                /* Small settle/focus delay. */
                HidWriter::delay(POST_BUTTON_PRESS_DELAY_MS);
                return;
            }
        }

        HidWriter::delay(BUTTON_POLL_INTERVAL_MS);
    }
}

/* ----------------------------------------------------------------------------
 * Debug output helpers
 * -------------------------------------------------------------------------*/
static void printOkOrError(bool succeeded)
{
    HidWriter::printStr(succeeded ? "OK" : "ERR");
    HidWriter::printChar('\n');
}

static void stopForever(void)
{
    while (true)
    {
        HidWriter::delay(1000);
    }
}

/* ----------------------------------------------------------------------------
 * Setup
 * -------------------------------------------------------------------------*/
void setup()
{
    RtcDateTime buildTime;
    RtcDateTime utcTime;
    RtcDateTime readbackTime;

    bool deviceResponded = false;
    bool buildTimeParsed = false;
    bool timeWritten = false;
    bool readbackAttempted = false;
    bool timeReadBack = false;

    /*
     * 0 means no failure.
     *
     * This deliberately avoids defining a special "none" error symbol.
     */
    uint8_t failureCode = 0;

    /*
     * Start I2C and check that the chip answers.
     *
     * begin() only reads the oscillator-stop flag here. Clearing it before
     * a successful write would make stale register contents look valid.
     */
    deviceResponded = DS3231::begin();

    if (!deviceResponded)
        failureCode = RtcFailureNoDevice;

    buildTimeParsed = parseBuildTimestamp(__DATE__, __TIME__, buildTime);

    if (buildTimeParsed)
    {
        utcTime = buildTime;

        convertLocalTimeToUtc(utcTime,
                              BUILD_MACHINE_UTC_OFFSET_MINUTES,
                              BUILD_TIME_CORRECTION_SECONDS);

        if (failureCode == 0)
        {
            timeWritten = writeDateTimeToRtc(utcTime);

            if (!timeWritten)
                failureCode = RtcFailureWrite;
        }

        if (failureCode == 0)
        {
            readbackAttempted = true;
            timeReadBack = DS3231::getTime(readbackTime);

            if (!timeReadBack)
                failureCode = RtcFailureRead;
        }
    }
    else
    {
        failureCode = RtcFailureParse;
    }

    /*
     * Initialize USB-HID keyboard.
     * Nothing is typed yet.
     */
    HidWriter::init();

    /*
     * Wait until the user presses P1.
     * No debug output is typed before this point.
     */
    waitUntilButtonIsPressed();

    /* All debug output lines start with '#' */
    DBG_PGM("# SET_RTC\n");
    DBG_PGM("# BTN=P1->VCC\n");

    if (!buildTimeParsed)
    {
        DBG_PGM("# ERR PARSE\n");
        HidWriter::delay(500);
        stopForever();
    }

    HidWriter::printDateTime(PSTR("# C="), buildTime);
    HidWriter::delay(100);

    DBG_PGM("# TZ=");
    HidWriter::printNum((int32_t)BUILD_MACHINE_UTC_OFFSET_MINUTES);
    HidWriter::printChar('\n');

    DBG_PGM("# EX=");
    HidWriter::printNum((int32_t)BUILD_TIME_CORRECTION_SECONDS);
    HidWriter::printChar('\n');

    HidWriter::printDateTime(PSTR("# U="), utcTime);
    HidWriter::delay(100);

    DBG_PGM("# PREP=");
    HidWriter::printNum(deviceResponded ? 1 : 0);
    HidWriter::printChar('\n');

    DBG_PGM("# WRITE=");
    printOkOrError(timeWritten);

    if (!readbackAttempted)
    {
        DBG_PGM("# READ=SKIP\n");
    }
    else
    {
        DBG_PGM("# READ=");
        printOkOrError(timeReadBack);

        if (timeReadBack)
        {
            HidWriter::printDateTime(PSTR("# R="), readbackTime);
            HidWriter::delay(100);
        }
    }

    if (failureCode != 0)
    {
        DBG_PGM("# FAIL=");
        HidWriter::printNum((int32_t)failureCode);
        HidWriter::printChar('\n');

        HidWriter::delay(500);
        stopForever();
    }

    DBG_PGM("# DONE\n");

    HidWriter::delay(2000);
}

void loop()
{
    /* One-shot sketch. */
}