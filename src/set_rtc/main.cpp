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
#include "hid_writer.h"
#include "date_time.h"

/* ----------------------------------------------------------------------------
 * Build-machine timezone
 *
 * The UTC offset of the BUILD MACHINE in whole minutes. __DATE__/__TIME__ are
 * the compiler's LOCAL time, so this is what converts them to UTC.
 *
 * A normal build detects this from the system timezone and injects it as a -D
 * (scripts/generate_build_tz.py), so there is nothing to edit here — the
 * fallback below applies only to a build that bypasses that hook, e.g.
 * compiling this file by hand:
 *
 *     Tehran / Iran   +03:30 -> (3 * 60 + 30)
 *     UTC              0
 *     India           +05:30 -> (5 * 60 + 30)
 *     New York (EST)  -05:00 -> -(5 * 60)
 * --------------------------------------------------------------------------*/
#ifndef BUILD_MACHINE_UTC_OFFSET_MINUTES
#define BUILD_MACHINE_UTC_OFFSET_MINUTES (3 * 60 + 30)
#endif

/*
 * Injected by the same hook, and deliberately never read.
 *
 * SCons decides what to rebuild from file CONTENT, so it cannot see that
 * __DATE__/__TIME__ depend on the clock: with nothing here it reuses an object
 * file whose baked-in time is minutes or days old, and the RTC gets seeded with
 * the time of the previous compile rather than this one. Because this value
 * changes on every build, the compile command line changes and the file is
 * recompiled — which is what refreshes __DATE__/__TIME__.
 */
#ifndef BUILD_STAMP
#define BUILD_STAMP 0
#endif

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
 * failure_code = 0 means no failure.
 *
 * 1 = failed to parse __DATE__/__TIME__
 * 2 = failed to write DS3231 time
 * 3 = failed to read back DS3231 time
 * 4 = DS3231 did not respond on I2C
 * -------------------------------------------------------------------------*/
typedef enum
{
    RTC_FAILURE_PARSE = 1,
    RTC_FAILURE_WRITE = 2,
    RTC_FAILURE_READ = 3,
    RTC_FAILURE_NO_DEVICE = 4
} rtc_failure_code_t;

/* ----------------------------------------------------------------------------
 * RTC helper
 * -------------------------------------------------------------------------*/
static bool write_date_time_to_rtc(const rtc_date_time_t *date_time)
{
    if (!ds3231_set_time(date_time))
        return false;

    /*
     * ds3231_commit_time() is used after a successful write so that a failed
     * write does not make stale RTC contents appear trustworthy.
     */
    return ds3231_commit_time();
}

/* ----------------------------------------------------------------------------
 * Button helper
 * -------------------------------------------------------------------------*/
static void wait_until_button_is_pressed(void)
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
            uint8_t stable_press_count = 0;

            for (uint8_t sample_index = 0;
                 sample_index < BUTTON_DEBOUNCE_SAMPLE_COUNT;
                 sample_index++)
            {
                hid_writer_delay(BUTTON_DEBOUNCE_SAMPLE_INTERVAL_MS);

                if (digitalRead(BUTTON_INPUT_PIN) == BUTTON_PRESSED_LEVEL)
                    stable_press_count++;
            }

            if (stable_press_count >= BUTTON_DEBOUNCE_REQUIRED_COUNT)
            {
                /* Small settle/focus delay. */
                hid_writer_delay(POST_BUTTON_PRESS_DELAY_MS);
                return;
            }
        }

        hid_writer_delay(BUTTON_POLL_INTERVAL_MS);
    }
}

/* ----------------------------------------------------------------------------
 * Debug output helpers
 * -------------------------------------------------------------------------*/
static void print_ok_or_error(bool succeeded)
{
    hid_writer_print_str(succeeded ? "OK" : "ERR");
    hid_writer_print_char('\n');
}

static void stop_forever(void)
{
    while (true)
    {
        hid_writer_delay(1000);
    }
}

/* ----------------------------------------------------------------------------
 * Setup
 * -------------------------------------------------------------------------*/
void setup()
{
    rtc_date_time_t build_time;
    rtc_date_time_t utc_time;
    rtc_date_time_t readback_time;

    /* Initialised up front so nothing here is ever indeterminate: a plain
     * struct has no default constructor to fall back on. */
    rtc_date_time_init(&build_time, 2000, 1, 1, 0, 0, 0);
    rtc_date_time_init(&utc_time, 2000, 1, 1, 0, 0, 0);
    rtc_date_time_init(&readback_time, 2000, 1, 1, 0, 0, 0);

    bool device_responded = false;
    bool build_time_parsed = false;
    bool time_written = false;
    bool readback_attempted = false;
    bool time_read_back = false;

    /*
     * 0 means no failure.
     *
     * This deliberately avoids defining a special "none" error symbol.
     */
    uint8_t failure_code = 0;

    /*
     * Start I2C and check that the chip answers.
     *
     * ds3231_begin() only reads the oscillator-stop flag here. Clearing it
     * before a successful write would make stale register contents look
     * valid.
     */
    device_responded = ds3231_begin();

    if (!device_responded)
        failure_code = RTC_FAILURE_NO_DEVICE;

    build_time_parsed = date_time_parse_build_timestamp(__DATE__, __TIME__,
                                                        &build_time);

    if (build_time_parsed)
    {
        utc_time = build_time;

        date_time_convert_local_to_utc(&utc_time,
                                       BUILD_MACHINE_UTC_OFFSET_MINUTES,
                                       BUILD_TIME_CORRECTION_SECONDS);

        if (failure_code == 0)
        {
            time_written = write_date_time_to_rtc(&utc_time);

            if (!time_written)
                failure_code = RTC_FAILURE_WRITE;
        }

        if (failure_code == 0)
        {
            readback_attempted = true;
            time_read_back = ds3231_get_time(&readback_time);

            if (!time_read_back)
                failure_code = RTC_FAILURE_READ;
        }
    }
    else
    {
        failure_code = RTC_FAILURE_PARSE;
    }

    /*
     * Initialize USB-HID keyboard.
     * Nothing is typed yet.
     */
    hid_writer_init();

    /*
     * Wait until the user presses P1.
     * No debug output is typed before this point.
     */
    wait_until_button_is_pressed();

    /* All debug output lines start with '#' */
    DBG_PGM("# SET_RTC\n");
    DBG_PGM("# BTN=P1->VCC\n");

    if (!build_time_parsed)
    {
        DBG_PGM("# ERR PARSE\n");
        hid_writer_delay(500);
        stop_forever();
    }

    hid_writer_print_date_time(PSTR("# C="), &build_time);
    hid_writer_delay(100);

    DBG_PGM("# TZ=");
    hid_writer_print_num((int32_t)BUILD_MACHINE_UTC_OFFSET_MINUTES);
    hid_writer_print_char('\n');

    DBG_PGM("# EX=");
    hid_writer_print_num((int32_t)BUILD_TIME_CORRECTION_SECONDS);
    hid_writer_print_char('\n');

    hid_writer_print_date_time(PSTR("# U="), &utc_time);
    hid_writer_delay(100);

    DBG_PGM("# PREP=");
    hid_writer_print_num(device_responded ? 1 : 0);
    hid_writer_print_char('\n');

    DBG_PGM("# WRITE=");
    print_ok_or_error(time_written);

    if (!readback_attempted)
    {
        DBG_PGM("# READ=SKIP\n");
    }
    else
    {
        DBG_PGM("# READ=");
        print_ok_or_error(time_read_back);

        if (time_read_back)
        {
            hid_writer_print_date_time(PSTR("# R="), &readback_time);
            hid_writer_delay(100);
        }
    }

    if (failure_code != 0)
    {
        DBG_PGM("# FAIL=");
        hid_writer_print_num((int32_t)failure_code);
        hid_writer_print_char('\n');

        hid_writer_delay(500);
        stop_forever();
    }

    DBG_PGM("# DONE\n");

    hid_writer_delay(2000);
}

void loop()
{
    /* One-shot sketch. */
}
