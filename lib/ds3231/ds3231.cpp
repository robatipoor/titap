#include "ds3231.h"
#include <TinyWireM.h>
#include <avr/pgmspace.h>

#define DS3231_ADDR 0x68U
#define DS3231_REG_SECONDS 0x00U
#define DS3231_REG_CONTROL 0x0EU
#define DS3231_REG_STATUS 0x0FU

#define DS3231_CONTROL_EOSC 0x80U
#define DS3231_STATUS_OSF 0x80U

/* The chip's Oscillator Stop Flag, snapshotted by ds3231_begin(). Set
 * means the time cannot be trusted — never seeded, or the backup cell died
 * while unplugged — and it is the only reliable such signal: a fresh
 * DS3231 reads back as a plausible 2000-01-01, which passes
 * ds3231_get_time()'s range checks. ds3231_get_unix_time() reads it
 * directly; there is no accessor, because "no usable time" (0) is the only
 * thing any caller acts on.
 *
 * Pessimistic default: assume "no valid time" until ds3231_begin() proves
 * otherwise, so a caller that forgets to call begin fails closed. */
static bool g_oscillator_stopped = true;

static constexpr bool is_leap_year(uint16_t y)
{
    // For the DS3231's supported range (2000–2099), divisibility by 4 is sufficient.
    return (y % 4U) == 0U;
}

static constexpr uint8_t dec_to_bcd(uint8_t v)
{
    return ((v / 10U) << 4) | (v % 10U);
}

static constexpr uint8_t bcd_to_dec(uint8_t v)
{
    return ((v >> 4) & 0x0FU) * 10U + (v & 0x0FU);
}

static bool ds3231_write_register(uint8_t reg, uint8_t value)
{
    TinyWireM.beginTransmission(DS3231_ADDR);
    TinyWireM.write(reg);
    TinyWireM.write(value);
    return TinyWireM.endTransmission() == 0;
}

static bool ds3231_read_register(uint8_t reg, uint8_t *value)
{
    TinyWireM.beginTransmission(DS3231_ADDR);
    TinyWireM.write(reg);
    if (TinyWireM.endTransmission() != 0)
        return false;

    TinyWireM.requestFrom(DS3231_ADDR, (uint8_t)1);
    if (TinyWireM.available() < 1)
        return false;

    *value = TinyWireM.read();
    return true;
}

static uint8_t last_day_of_month(uint16_t year, uint8_t month)
{
    static const uint8_t days_in_month[] PROGMEM = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month == 2U)
    {
        return is_leap_year(year) ? 29U : 28U;
    }
    return pgm_read_byte(&days_in_month[month - 1U]);
}

static bool is_valid_date_time(const rtc_date_time_t *date_time)
{
    if (date_time->year < 2000U || date_time->year > 2099U)
        return false;
    if (date_time->month < 1U || date_time->month > 12U)
        return false;
    if (date_time->day < 1U ||
        date_time->day > last_day_of_month(date_time->year, date_time->month))
        return false;
    if (date_time->hour > 23U || date_time->minute > 59U ||
        date_time->second > 59U)
        return false;
    return true;
}

static uint32_t days_since_2000(uint16_t year, uint8_t month, uint8_t day)
{
    static const uint16_t days_before_month[] PROGMEM = {
        0U, 31U, 59U, 90U, 120U, 151U, 181U, 212U, 243U, 273U, 304U, 334U};

    // Days contributed by full years after 2000
    uint32_t days = (uint32_t)(year - 2000U) * 365UL;

    // Add leap days. In the 2000–2099 range, every year divisible by 4 is a leap year.
    if (year > 2000U)
    {
        days += (uint32_t)((year - 2001U) / 4U) + 1UL;
    }

    days += pgm_read_word(&days_before_month[month - 1U]);

    if (month > 2U && is_leap_year(year))
    {
        days += 1UL;
    }

    days += day - 1U;
    return days;
}

static uint8_t day_of_week_sunday_1(uint16_t year, uint8_t month, uint8_t day)
{
    uint32_t days = days_since_2000(year, month, day);
    // 2000-01-01 was a Saturday.
    // days = 0 -> Saturday (7), days = 1 -> Sunday (1)
    return (uint8_t)((days + 6UL) % 7UL + 1UL);
}

static uint32_t unix_time_from_date_time(const rtc_date_time_t *date_time)
{
    // Days from 1970-01-01 to 2000-01-01 is exactly 10957 days
    const uint32_t days =
        10957UL + days_since_2000(date_time->year, date_time->month,
                                  date_time->day);

    return (days * 86400UL) +
           ((uint32_t)date_time->hour * 3600UL) +
           ((uint32_t)date_time->minute * 60UL) +
           (uint32_t)date_time->second;
}

bool ds3231_begin(void)
{
    TinyWireM.begin();

    /* Snapshot OSF (read-only — see the header). The chip sets this bit
     * whenever its oscillator has stopped, which is the only dependable way
     * to tell "never seeded / battery died" apart from a real time: an
     * unseeded DS3231 often reads back as a well-formed 2000-01-01, and
     * that would sail straight through ds3231_get_time()'s range checks. */
    uint8_t status = 0U;
    if (!ds3231_read_register(DS3231_REG_STATUS, &status))
    {
        /* No ACK: no chip on the bus. Stay pessimistic so get_unix_time()
         * keeps reporting "no time" rather than trusting a stale flag. */
        g_oscillator_stopped = true;
        return false;
    }

    g_oscillator_stopped = (status & DS3231_STATUS_OSF) != 0U;
    return true;
}

bool ds3231_commit_time(void)
{
    /* Both registers are read-modify-write so nothing else in them is
     * disturbed — control holds RS2/RS1/INTCN/A1IE/A2IE, status holds the
     * alarm flags A1F/A2F and the 32kHz EN32K bit. A blind write of 0x00
     * (the old code's fallback) would silently switch those off. */

    /* EOSC = 0: keep the oscillator running from the backup cell. */
    uint8_t ctrl = 0U;
    if (!ds3231_read_register(DS3231_REG_CONTROL, &ctrl))
        return false;
    if (!ds3231_write_register(DS3231_REG_CONTROL, ctrl & ~DS3231_CONTROL_EOSC))
        return false;

    /* OSF = 0: the time just written is real. Everything else is preserved. */
    uint8_t status = 0U;
    if (!ds3231_read_register(DS3231_REG_STATUS, &status))
        return false;
    if (!ds3231_write_register(DS3231_REG_STATUS, status & ~DS3231_STATUS_OSF))
        return false;

    g_oscillator_stopped = false;
    return true;
}

bool ds3231_set_time(const rtc_date_time_t *date_time)
{
    if (!is_valid_date_time(date_time))
    {
        return false;
    }

    TinyWireM.beginTransmission(DS3231_ADDR);
    TinyWireM.write(DS3231_REG_SECONDS);
    TinyWireM.write(dec_to_bcd(date_time->second));
    TinyWireM.write(dec_to_bcd(date_time->minute));
    TinyWireM.write(dec_to_bcd(date_time->hour)); // Bit 6 cleared = 24-hour mode
    TinyWireM.write(day_of_week_sunday_1(date_time->year, date_time->month,
                                         date_time->day));
    TinyWireM.write(dec_to_bcd(date_time->day));
    TinyWireM.write(dec_to_bcd(date_time->month));
    TinyWireM.write(dec_to_bcd((uint8_t)(date_time->year - 2000U)));

    return TinyWireM.endTransmission() == 0;
}

bool ds3231_get_time(rtc_date_time_t *date_time)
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

    date_time->second = bcd_to_dec(raw[0] & 0x7FU);
    date_time->minute = bcd_to_dec(raw[1] & 0x7FU);

    const uint8_t raw_hour = raw[2];
    if (raw_hour & 0x40U)
    { // 12-hour mode
        uint8_t hour_12 = bcd_to_dec(raw_hour & 0x1FU);
        if (hour_12 == 12U)
            hour_12 = 0U; // 12 AM is 0 hours
        date_time->hour = hour_12 + ((raw_hour & 0x20U) ? 12U : 0U); // +12 if PM
    }
    else
    { // 24-hour mode
        date_time->hour = bcd_to_dec(raw_hour & 0x3FU);
    }

    date_time->day = bcd_to_dec(raw[4] & 0x3FU);
    date_time->month = bcd_to_dec(raw[5] & 0x1FU);
    date_time->year = 2000U + bcd_to_dec(raw[6]);

    // Reject invalid/garbage data from the RTC
    return is_valid_date_time(date_time);
}

uint32_t ds3231_get_unix_time(void)
{
    /* OSF means the chip cannot vouch for its own time. Report "no time" —
     * a TOTP derived from a bogus date is worse than no code at all, and the
     * caller already has a way to say so ("ERR_RTC"). */
    if (g_oscillator_stopped)
    {
        return 0UL;
    }

    /* Initialised up front so the object is never indeterminate, including
     * on the path where ds3231_get_time() fails and we return 0. */
    rtc_date_time_t date_time;
    rtc_date_time_init(&date_time, 2000, 1, 1, 0, 0, 0);

    if (!ds3231_get_time(&date_time))
    {
        return 0UL;
    }

    return unix_time_from_date_time(&date_time);
}
