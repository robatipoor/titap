#include "ds3231.h"
#include <TinyWireM.h>
#include <avr/pgmspace.h>

#define DS3231_ADDR 0x68U
#define DS3231_REG_SECONDS 0x00U
#define DS3231_REG_CONTROL 0x0EU
#define DS3231_REG_STATUS 0x0FU

#define DS3231_CONTROL_EOSC 0x80U
#define DS3231_STATUS_OSF 0x80U

namespace
{

    /* The chip's Oscillator Stop Flag, snapshotted by DS3231::begin(). Set
     * means the time cannot be trusted — never seeded, or the backup cell died
     * while unplugged — and it is the only reliable such signal: a fresh
     * DS3231 reads back as a plausible 2000-01-01, which passes getTime()'s
     * range checks. getUnixTime() reads it directly; there is no accessor,
     * because "no usable time" (0) is the only thing any caller acts on.
     *
     * Pessimistic default: assume "no valid time" until begin() proves
     * otherwise, so a caller that forgets to call begin() fails closed. */
    bool oscillatorStopped = true;

    constexpr bool is_leap_year(uint16_t y)
    {
        // For the DS3231's supported range (2000–2099), divisibility by 4 is sufficient.
        return (y % 4U) == 0U;
    }

    constexpr uint8_t dec2bcd(uint8_t v)
    {
        return ((v / 10U) << 4) | (v % 10U);
    }

    constexpr uint8_t bcd2dec(uint8_t v)
    {
        return ((v >> 4) & 0x0FU) * 10U + (v & 0x0FU);
    }

    bool write_register(uint8_t reg, uint8_t value)
    {
        TinyWireM.beginTransmission(DS3231_ADDR);
        TinyWireM.write(reg);
        TinyWireM.write(value);
        return TinyWireM.endTransmission() == 0;
    }

    bool read_register(uint8_t reg, uint8_t &value)
    {
        TinyWireM.beginTransmission(DS3231_ADDR);
        TinyWireM.write(reg);
        if (TinyWireM.endTransmission() != 0)
            return false;

        TinyWireM.requestFrom(DS3231_ADDR, (uint8_t)1);
        if (TinyWireM.available() < 1)
            return false;

        value = TinyWireM.read();
        return true;
    }

    /* Flash-resident days-per-month table — saves 12 bytes SRAM.
     * February handled inline to avoid table lookup for leap-year check. */
    static const uint8_t s_days_in_month[] PROGMEM = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};

    uint8_t last_day_of_month(uint16_t year, uint8_t month)
    {
        if (month == 2U)
        {
            return is_leap_year(year) ? 29U : 28U;
        }
        return pgm_read_byte(&s_days_in_month[month - 1U]);
    }

    bool is_valid_date_time(const RtcDateTime &dateTime)
    {
        if (dateTime.year < 2000U || dateTime.year > 2099U)
            return false;
        if (dateTime.month < 1U || dateTime.month > 12U)
            return false;
        if (dateTime.day < 1U || dateTime.day > last_day_of_month(dateTime.year, dateTime.month))
            return false;
        if (dateTime.hour > 23U || dateTime.minute > 59U || dateTime.second > 59U)
            return false;
        return true;
    }

    /* Flash-resident cumulative days table — saves 24 bytes SRAM. */
    static const uint16_t s_days_before_month[] PROGMEM = {
        0U, 31U, 59U, 90U, 120U, 151U, 181U, 212U, 243U, 273U, 304U, 334U};

    uint32_t days_since_2000(uint16_t year, uint8_t month, uint8_t day)
    {
        // Days contributed by full years after 2000
        uint32_t days = (uint32_t)(year - 2000U) * 365UL;

        // Add leap days. In the 2000–2099 range, every year divisible by 4 is a leap year.
        if (year > 2000U)
        {
            days += (uint32_t)((year - 2001U) / 4U) + 1UL;
        }

        days += pgm_read_word(&s_days_before_month[month - 1U]);

        if (month > 2U && is_leap_year(year))
        {
            days += 1UL;
        }

        days += day - 1U;
        return days;
    }

    uint8_t day_of_week_sunday_1(uint16_t year, uint8_t month, uint8_t day)
    {
        uint32_t days = days_since_2000(year, month, day);
        // 2000-01-01 was a Saturday.
        // days = 0 -> Saturday (7), days = 1 -> Sunday (1)
        return (uint8_t)((days + 6UL) % 7UL + 1UL);
    }

    uint32_t dateTimeToUnix(const RtcDateTime &dateTime)
    {
        // Days from 1970-01-01 to 2000-01-01 is exactly 10957 days
        const uint32_t days = 10957UL + days_since_2000(dateTime.year, dateTime.month, dateTime.day);

        return (days * 86400UL) +
               ((uint32_t)dateTime.hour * 3600UL) +
               ((uint32_t)dateTime.minute * 60UL) +
               (uint32_t)dateTime.second;
    }

} // namespace

namespace DS3231
{

bool begin()
{
    TinyWireM.begin();

    /* Snapshot OSF (read-only — see the header). The chip sets this bit
     * whenever its oscillator has stopped, which is the only dependable way to
     * tell "never seeded / battery died" apart from a real time: an unseeded
     * DS3231 often reads back as a well-formed 2000-01-01, and that would sail
     * straight through getTime()'s range checks. */
    uint8_t status = 0U;
    if (!read_register(DS3231_REG_STATUS, status))
    {
        /* No ACK: no chip on the bus. Stay pessimistic so getUnixTime() keeps
         * reporting "no time" rather than trusting a stale flag. */
        oscillatorStopped = true;
        return false;
    }

    oscillatorStopped = (status & DS3231_STATUS_OSF) != 0U;
    return true;
}

bool commitTime()
{
    /* Both registers are read-modify-write so nothing else in them is
     * disturbed — control holds RS2/RS1/INTCN/A1IE/A2IE, status holds the
     * alarm flags A1F/A2F and the 32kHz EN32K bit. A blind write of 0x00 (the
     * old code's fallback) would silently switch those off. */

    /* EOSC = 0: keep the oscillator running from the backup cell. */
    uint8_t ctrl = 0U;
    if (!read_register(DS3231_REG_CONTROL, ctrl))
        return false;
    if (!write_register(DS3231_REG_CONTROL, ctrl & ~DS3231_CONTROL_EOSC))
        return false;

    /* OSF = 0: the time just written is real. Everything else is preserved. */
    uint8_t status = 0U;
    if (!read_register(DS3231_REG_STATUS, status))
        return false;
    if (!write_register(DS3231_REG_STATUS, status & ~DS3231_STATUS_OSF))
        return false;

    oscillatorStopped = false;
    return true;
}

bool setTime(const RtcDateTime &dateTime)
{
    if (!is_valid_date_time(dateTime))
    {
        return false;
    }

    TinyWireM.beginTransmission(DS3231_ADDR);
    TinyWireM.write(DS3231_REG_SECONDS);
    TinyWireM.write(dec2bcd(dateTime.second));
    TinyWireM.write(dec2bcd(dateTime.minute));
    TinyWireM.write(dec2bcd(dateTime.hour)); // Bit 6 cleared = 24-hour mode
    TinyWireM.write(day_of_week_sunday_1(dateTime.year, dateTime.month, dateTime.day));
    TinyWireM.write(dec2bcd(dateTime.day));
    TinyWireM.write(dec2bcd(dateTime.month));
    TinyWireM.write(dec2bcd((uint8_t)(dateTime.year - 2000U)));

    return TinyWireM.endTransmission() == 0;
}

bool getTime(RtcDateTime &dateTime)
{
    TinyWireM.beginTransmission(DS3231_ADDR);
    TinyWireM.write(DS3231_REG_SECONDS);
    if (TinyWireM.endTransmission() != 0)
        return false;

    TinyWireM.requestFrom(DS3231_ADDR, (uint8_t)7);
    if (TinyWireM.available() < 7)
        return false;

    uint8_t raw[7];
    for (uint8_t i = 0U; i < 7U; ++i)
    {
        raw[i] = TinyWireM.read();
    }

    dateTime.second = bcd2dec(raw[0] & 0x7FU);
    dateTime.minute = bcd2dec(raw[1] & 0x7FU);

    const uint8_t rawHour = raw[2];
    if (rawHour & 0x40U)
    { // 12-hour mode
        uint8_t hour12 = bcd2dec(rawHour & 0x1FU);
        if (hour12 == 12U)
            hour12 = 0U;                                // 12 AM is 0 hours
        dateTime.hour = hour12 + ((rawHour & 0x20U) ? 12U : 0U); // Add 12 if PM
    }
    else
    { // 24-hour mode
        dateTime.hour = bcd2dec(rawHour & 0x3FU);
    }

    dateTime.day = bcd2dec(raw[4] & 0x3FU);
    dateTime.month = bcd2dec(raw[5] & 0x1FU);
    dateTime.year = 2000U + bcd2dec(raw[6]);

    // Reject invalid/garbage data from the RTC
    return is_valid_date_time(dateTime);
}

uint32_t getUnixTime()
{
    /* OSF means the chip cannot vouch for its own time. Report "no time" —
     * a TOTP derived from a bogus date is worse than no code at all, and the
     * caller already has a way to say so ("ERR_RTC"). */
    if (oscillatorStopped)
    {
        return 0UL;
    }

    RtcDateTime dateTime;

    if (!getTime(dateTime))
    {
        return 0UL;
    }

    return dateTimeToUnix(dateTime);
}

} // namespace DS3231