#include "date_time.h"

#include <stdlib.h>
#include <string.h>

void rtc_date_time_init(rtc_date_time_t *date_time,
                        uint16_t year,
                        uint8_t month,
                        uint8_t day,
                        uint8_t hour,
                        uint8_t minute,
                        uint8_t second)
{
    date_time->year = year;
    date_time->month = month;
    date_time->day = day;
    date_time->hour = hour;
    date_time->minute = minute;
    date_time->second = second;
}

bool date_time_is_ascii_digit(char character)
{
    return character >= '0' && character <= '9';
}

uint8_t date_time_get_days_in_month(uint16_t year, uint8_t month)
{
    static const uint8_t days_per_month[12] = {
        31, 28, 31, 30, 31, 30,
        31, 31, 30, 31, 30, 31
    };

    if (month < 1 || month > 12)
        return 0;

    if (month == 2 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0))
        return 29;

    return days_per_month[month - 1];
}

void date_time_go_to_previous_day(rtc_date_time_t *date_time)
{
    if (date_time->day > 1)
    {
        date_time->day--;
        return;
    }

    if (date_time->month == 1)
    {
        date_time->month = 12;
        date_time->year--;
    }
    else
    {
        date_time->month--;
    }

    date_time->day = date_time_get_days_in_month(date_time->year,
                                                 date_time->month);
}

void date_time_go_to_next_day(rtc_date_time_t *date_time)
{
    if (date_time->day < date_time_get_days_in_month(date_time->year,
                                                     date_time->month))
    {
        date_time->day++;
        return;
    }

    date_time->day = 1;

    if (date_time->month == 12)
    {
        date_time->month = 1;
        date_time->year++;
    }
    else
    {
        date_time->month++;
    }
}

bool date_time_parse_calendar_date(const char *date_text,
                                   rtc_date_time_t *date_time)
{
    static const char *const month_names[12] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };

    if (date_text == 0 || strlen(date_text) < 11 || strchr(date_text, '?') != 0)
        return false;

    char month_text[4] = {
        date_text[0],
        date_text[1],
        date_text[2],
        0
    };

    date_time->month = 0;

    for (uint8_t month_index = 0; month_index < 12; month_index++)
    {
        if (strcmp(month_text, month_names[month_index]) == 0)
        {
            date_time->month = month_index + 1;
            break;
        }
    }

    if (date_time->month == 0)
        return false;

    date_time->day = (uint8_t)atoi(date_text + 4);
    date_time->year = (uint16_t)atoi(date_text + 7);

    if (date_time->year < 2000 || date_time->year > 2099)
        return false;

    uint8_t maximum_day = date_time_get_days_in_month(date_time->year,
                                                      date_time->month);

    if (date_time->day < 1 || date_time->day > maximum_day)
        return false;

    return true;
}

bool date_time_parse_clock_time(const char *time_text,
                                rtc_date_time_t *date_time)
{
    if (time_text == 0 || strlen(time_text) < 8 || strchr(time_text, '?') != 0)
        return false;

    if (!date_time_is_ascii_digit(time_text[0]) ||
        !date_time_is_ascii_digit(time_text[1]) || time_text[2] != ':' ||
        !date_time_is_ascii_digit(time_text[3]) ||
        !date_time_is_ascii_digit(time_text[4]) || time_text[5] != ':' ||
        !date_time_is_ascii_digit(time_text[6]) ||
        !date_time_is_ascii_digit(time_text[7]))
    {
        return false;
    }

    date_time->hour = (uint8_t)atoi(time_text);
    date_time->minute = (uint8_t)atoi(time_text + 3);
    date_time->second = (uint8_t)atoi(time_text + 6);

    return date_time->hour < 24 && date_time->minute < 60 &&
           date_time->second < 60;
}

bool date_time_parse_build_timestamp(const char *build_date,
                                     const char *build_time,
                                     rtc_date_time_t *date_time)
{
    return date_time_parse_calendar_date(build_date, date_time) &&
           date_time_parse_clock_time(build_time, date_time);
}

void date_time_convert_local_to_utc(rtc_date_time_t *date_time,
                                    int32_t utc_offset_minutes,
                                    int32_t correction_seconds)
{
    int32_t seconds_since_midnight =
        ((int32_t)date_time->hour * 3600L) +
        ((int32_t)date_time->minute * 60L) +
        ((int32_t)date_time->second);

    seconds_since_midnight += correction_seconds;

    /*
     * Convert local build time to UTC.
     *
     * If the build machine is ahead of UTC, utc_offset_minutes is positive.
     * Example: Tehran +03:30 = 210 minutes.
     */
    seconds_since_midnight -= ((int32_t)utc_offset_minutes) * 60L;

    while (seconds_since_midnight < 0)
    {
        seconds_since_midnight += 86400L;
        date_time_go_to_previous_day(date_time);
    }

    while (seconds_since_midnight >= 86400L)
    {
        seconds_since_midnight -= 86400L;
        date_time_go_to_next_day(date_time);
    }

    date_time->hour = (uint8_t)(seconds_since_midnight / 3600L);
    date_time->minute = (uint8_t)((seconds_since_midnight / 60L) % 60);
    date_time->second = (uint8_t)(seconds_since_midnight % 60L);
}
