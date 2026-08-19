/*
 * ds3231.cpp — DS3231 RTC driver (TinyWireM backend).
 *
 * Register map (DS3231 datasheet §8):
 *   0x00 seconds (bit 7 = CH, always 0 on DS3231 — battery-backed)
 *   0x01 minutes
 *   0x02 hours   (bit 6 = 12-hour flag; bit 5 = PM in 12-hour mode)
 *   0x03 day-of-week (1..7, we ignore this)
 *   0x04 date (1..31)
 *   0x05 month   (bit 7 = century, treated as 19xx/20xx boundary by lib)
 *   0x06 year    (00..99 → 2000..2099 for our purposes)
 *
 * We always write 24-hour mode in setTime(); for safety, getTime() also
 * parses 12-hour mode in case the chip was previously set by another tool.
 *
 * Unix timestamp conversion:
 *   - Days since epoch computed by walking years (1970..year-1) and
 *     months (Jan..month-1), adding leap days where applicable.
 *   - uint32_t overflow happens in 2106 — fine for this device.
 */
#include "ds3231.h"
#include <TinyWireM.h>

#define DS3231_I2C_ADDR 0x68

/* getUnixTime() returns 0 for any year before this: a freshly shipped chip
 * defaults to 2000, and an unseeded clock is just as unusable as a missing
 * one for TOTP purposes. */
#define DS3231_MIN_SANE_YEAR 2024

uint8_t DS3231::bcdToDec(uint8_t bcd)
{
    return ((bcd >> 4) * 10) + (bcd & 0x0F);
}

uint8_t DS3231::decToBcd(uint8_t dec)
{
    return ((dec / 10) << 4) | (dec % 10);
}

void DS3231::begin()
{
    TinyWireM.begin();
}

bool DS3231::getTime(uint16_t &year, uint8_t &month, uint8_t &day,
                     uint8_t &hour, uint8_t &minute, uint8_t &second)
{
    TinyWireM.beginTransmission(DS3231_I2C_ADDR);
    TinyWireM.write((uint8_t)0x00); /* Set register pointer to seconds. */
    if (TinyWireM.endTransmission() != 0)
        return false;

    TinyWireM.requestFrom((uint8_t)DS3231_I2C_ADDR, (uint8_t)7);
    if (TinyWireM.available() < 7)
        return false;

    second = bcdToDec(TinyWireM.read() & 0x7F);
    minute = bcdToDec(TinyWireM.read());

    uint8_t hourReg = TinyWireM.read();
    if (hourReg & 0x40)
    {
        /* 12-hour mode — normalise to 24-hour. */
        hour = bcdToDec(hourReg & 0x1F);
        bool pm = (hourReg & 0x20) != 0;
        if (hour == 12)
            hour = 0; /* 12 AM → 0 */
        if (pm)
            hour += 12; /* PM add 12 (12 PM → 12) */
    }
    else
    {
        hour = bcdToDec(hourReg & 0x3F);
    }

    (void)TinyWireM.read(); /* day-of-week, ignored */
    day = bcdToDec(TinyWireM.read());
    uint8_t monthReg = TinyWireM.read();
    month = bcdToDec(monthReg & 0x1F); /* century bit ignored */
    year = 2000 + bcdToDec(TinyWireM.read());

    return true;
}

uint32_t DS3231::getUnixTime()
{
    uint16_t year;
    uint8_t month, day, hour, minute, second;
    if (!getTime(year, month, day, hour, minute, second))
        return 0;

    /* Sanity-check: a real date should be at least DS3231_MIN_SANE_YEAR.
     * (This conflates "chip missing / I2C error" with "clock not seeded" —
     * both return 0, and the caller treats 0 as "not usable".) */
    if (year < DS3231_MIN_SANE_YEAR)
        return 0;

    uint32_t days = 0;

    /* Whole years from 1970 to year-1. */
    for (uint16_t y = 1970; y < year; y++)
    {
        days += isLeapYear(y) ? 366 : 365;
    }

    /* Whole months in the current year, up to (month-1). */
    static const uint8_t daysInMonth[12] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    for (uint8_t m = 1; m < month; m++)
    {
        days += daysInMonth[m - 1];
        if (m == 2 && isLeapYear(year))
            days += 1;
    }

    /* Days in current month (date-1, because 1970-01-01 == day 0). */
    days += (day - 1);

    return days * 86400UL + (uint32_t)hour * 3600UL + (uint32_t)minute * 60UL + (uint32_t)second;
}

bool DS3231::setTime(uint16_t year, uint8_t month, uint8_t day,
                     uint8_t hour, uint8_t minute, uint8_t second)
{
    TinyWireM.beginTransmission(DS3231_I2C_ADDR);
    TinyWireM.write((uint8_t)0x00);
    TinyWireM.write(decToBcd(second));
    TinyWireM.write(decToBcd(minute));
    TinyWireM.write(decToBcd(hour)); /* 24-hour mode (bit 6 = 0) */
    TinyWireM.write((uint8_t)1);     /* day-of-week, arbitrary */
    TinyWireM.write(decToBcd(day));
    TinyWireM.write(decToBcd(month)); /* century bit 0 → 20xx */
    TinyWireM.write(decToBcd((uint8_t)(year - 2000)));
    if (TinyWireM.endTransmission() != 0)
        return false;

    /* The DS3231 latches timekeeping registers at the 1 Hz tick, so a burst
     * write crossing that boundary can leave the seconds field skewed by one.
     * Rewriting the seconds register after the burst latches the final value. */
    TinyWireM.beginTransmission(DS3231_I2C_ADDR);
    TinyWireM.write((uint8_t)0x00);
    TinyWireM.write(decToBcd(second));
    return TinyWireM.endTransmission() == 0;
}
