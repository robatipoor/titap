#include "DateTime.h"

#include <string.h>
#include <stdlib.h>
#include <avr/pgmspace.h>

bool isAsciiDigit(char character)
{
    return character >= '0' && character <= '9';
}

/* Flash-resident days-per-month table — saves 12 bytes SRAM. */
static const uint8_t s_daysPerMonth[] PROGMEM = {
    31, 28, 31, 30, 31, 30,
    31, 31, 30, 31, 30, 31
};

uint8_t getDaysInMonth(uint16_t year, uint8_t month)
{
    if (month < 1 || month > 12)
        return 0;

    if (month == 2 && ((year % 4 == 0 && year % 100 != 0) || year % 400 == 0))
        return 29;

    return pgm_read_byte(&s_daysPerMonth[month - 1]);
}

void goToPreviousDay(RtcDateTime &dateTime)
{
    if (dateTime.day > 1)
    {
        dateTime.day--;
        return;
    }

    if (dateTime.month == 1)
    {
        dateTime.month = 12;
        dateTime.year--;
    }
    else
    {
        dateTime.month--;
    }

    dateTime.day = getDaysInMonth(dateTime.year, dateTime.month);
}

void goToNextDay(RtcDateTime &dateTime)
{
    if (dateTime.day < getDaysInMonth(dateTime.year, dateTime.month))
    {
        dateTime.day++;
        return;
    }

    dateTime.day = 1;

    if (dateTime.month == 12)
    {
        dateTime.month = 1;
        dateTime.year++;
    }
    else
    {
        dateTime.month++;
    }
}

/* Flash-resident month name abbreviations — saves ~36 bytes SRAM. */
static const char* const s_monthNames[] PROGMEM = {
    "Jan", "Feb", "Mar", "Apr", "May", "Jun",
    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
};

bool parseCalendarDate(const char *dateText, RtcDateTime &dateTime)
{
    if (dateText == 0 || strlen(dateText) < 11 || strchr(dateText, '?') != 0)
        return false;

    char monthText[4] = {
        dateText[0],
        dateText[1],
        dateText[2],
        0
    };

    dateTime.month = 0;

    for (uint8_t monthIndex = 0; monthIndex < 12; monthIndex++)
    {
        /* Read month name from flash and compare in RAM. */
        const char* name = s_monthNames[monthIndex];
        uint8_t match = 1;
        for (uint8_t j = 0; j < 3; j++)
        {
            if (monthText[j] != pgm_read_byte(name + j))
            {
                match = 0;
                break;
            }
        }
        if (match)
        {
            dateTime.month = monthIndex + 1;
            break;
        }
    }

    if (dateTime.month == 0)
        return false;

    dateTime.day = (uint8_t)atoi(dateText + 4);
    dateTime.year = (uint16_t)atoi(dateText + 7);

    if (dateTime.year < 2000 || dateTime.year > 2099)
        return false;

    uint8_t maximumDay = getDaysInMonth(dateTime.year, dateTime.month);

    if (dateTime.day < 1 || dateTime.day > maximumDay)
        return false;

    return true;
}

bool parseClockTime(const char *timeText, RtcDateTime &dateTime)
{
    if (timeText == 0 || strlen(timeText) < 8 || strchr(timeText, '?') != 0)
        return false;

    if (!isAsciiDigit(timeText[0]) || !isAsciiDigit(timeText[1]) || timeText[2] != ':' ||
        !isAsciiDigit(timeText[3]) || !isAsciiDigit(timeText[4]) || timeText[5] != ':' ||
        !isAsciiDigit(timeText[6]) || !isAsciiDigit(timeText[7]))
    {
        return false;
    }

    dateTime.hour = (uint8_t)atoi(timeText);
    dateTime.minute = (uint8_t)atoi(timeText + 3);
    dateTime.second = (uint8_t)atoi(timeText + 6);

    return dateTime.hour < 24 && dateTime.minute < 60 && dateTime.second < 60;
}

bool parseBuildTimestamp(const char *buildDate,
                         const char *buildTime,
                         RtcDateTime &dateTime)
{
    return parseCalendarDate(buildDate, dateTime) &&
           parseClockTime(buildTime, dateTime);
}

void convertLocalTimeToUtc(RtcDateTime &dateTime,
                           int32_t utcOffsetMinutes,
                           int32_t correctionSeconds)
{
    int32_t secondsSinceMidnight =
        ((int32_t)dateTime.hour * 3600L) +
        ((int32_t)dateTime.minute * 60L) +
        ((int32_t)dateTime.second);

    secondsSinceMidnight += correctionSeconds;

    /*
     * Convert local build time to UTC.
     *
     * If the build machine is ahead of UTC, utcOffsetMinutes is positive.
     * Example: Tehran +03:30 = 210 minutes.
     */
    secondsSinceMidnight -= ((int32_t)utcOffsetMinutes) * 60L;

    while (secondsSinceMidnight < 0)
    {
        secondsSinceMidnight += 86400L;
        goToPreviousDay(dateTime);
    }

    while (secondsSinceMidnight >= 86400L)
    {
        secondsSinceMidnight -= 86400L;
        goToNextDay(dateTime);
    }

    dateTime.hour = (uint8_t)(secondsSinceMidnight / 3600L);
    dateTime.minute = (uint8_t)((secondsSinceMidnight / 60L) % 60);
    dateTime.second = (uint8_t)(secondsSinceMidnight % 60L);
}