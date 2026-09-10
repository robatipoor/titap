#ifndef RTC_DATE_TIME_H
#define RTC_DATE_TIME_H

#include <Arduino.h>

struct RtcDateTime
{
    uint16_t year;
    uint8_t month;
    uint8_t day;
    uint8_t hour;
    uint8_t minute;
    uint8_t second;

    RtcDateTime(uint16_t initialYear = 2000,
                uint8_t initialMonth = 1,
                uint8_t initialDay = 1,
                uint8_t initialHour = 0,
                uint8_t initialMinute = 0,
                uint8_t initialSecond = 0)
        : year(initialYear),
          month(initialMonth),
          day(initialDay),
          hour(initialHour),
          minute(initialMinute),
          second(initialSecond)
    {
    }
};

/*
 * Calendar/date/time utility functions.
 */
bool isAsciiDigit(char character);

uint8_t getDaysInMonth(uint16_t year, uint8_t month);

void goToPreviousDay(RtcDateTime &dateTime);

void goToNextDay(RtcDateTime &dateTime);

bool parseCalendarDate(const char *dateText, RtcDateTime &dateTime);

bool parseClockTime(const char *timeText, RtcDateTime &dateTime);

bool parseBuildTimestamp(const char *buildDate,
                         const char *buildTime,
                         RtcDateTime &dateTime);

void convertLocalTimeToUtc(RtcDateTime &dateTime,
                           int32_t utcOffsetMinutes,
                           int32_t correctionSeconds);

#endif // DATE_TIME_UTILS_H