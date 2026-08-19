/*
 * ds3231.h — Minimal DS3231 RTC driver for ATtiny85.
 *
 *  - I2C address 0x68 (when SQW pin is left floating).
 *  - Uses TinyWireM (master-only, P0=SDA, P2=SCL on DigiSpark).
 *  - All time fields are in 24-hour format internally.
 *  - `getUnixTime()` returns seconds since 1970-01-01 UTC. The DS3231
 *    must be set to UTC for TOTP to be correct — there is no timezone
 *    awareness on the chip.
 */
#ifndef DS3231_H
#define DS3231_H

#include <stdint.h>

class DS3231
{
public:
    /* Initialise I2C bus. Call once at boot. */
    void begin();

    /* Read current date/time from the DS3231.
     * Returns false if the chip does not ACK on the bus. */
    bool getTime(uint16_t &year, uint8_t &month, uint8_t &day,
                 uint8_t &hour, uint8_t &minute, uint8_t &second);

    /* Compute Unix timestamp (UTC) from the DS3231.
     * Returns 0 if the chip does not respond, or if the clock is not seeded
     * (any year before DS3231_MIN_SANE_YEAR = 2024). Both conditions are
     * conflated — caller MUST treat 0 as "not usable". */
    uint32_t getUnixTime();

    /* Set the DS3231 to the given UTC time. Used by the `set_rtc` env. */
    bool setTime(uint16_t year, uint8_t month, uint8_t day,
                 uint8_t hour, uint8_t minute, uint8_t second);

private:
    static uint8_t bcdToDec(uint8_t bcd);
    static uint8_t decToBcd(uint8_t dec);
    static bool isLeapYear(uint16_t y)
    {
        return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
    }
};

#endif /* DS3231_H */
