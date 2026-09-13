/*
 * date_time.h — broken-down calendar time and the helpers that operate on it.
 *
 * rtc_date_time_t is a plain C aggregate: the DS3231 driver fills it, the
 * seeder parses __DATE__/__TIME__ into it, and the TOTP path turns it into
 * Unix seconds. All functions take it by pointer, so the type stays a POD
 * with no hidden construction cost.
 *
 * Only <stdint.h> is pulled in here, but `bool` is used below: fine as C++
 * (a keyword). If this header is ever included from a .c file it will also
 * need <stdbool.h>.
 */
#ifndef DATE_TIME_H
#define DATE_TIME_H

#include <stdint.h>

/* Broken-down calendar time, UTC. */
typedef struct
{
    uint16_t year;
    uint8_t month;
    uint8_t day;
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
} rtc_date_time_t;

/* Set every field of *date_time in one call. */
void rtc_date_time_init(rtc_date_time_t *date_time,
                        uint16_t year,
                        uint8_t month,
                        uint8_t day,
                        uint8_t hour,
                        uint8_t minute,
                        uint8_t second);

/*
 * Calendar/date/time utility functions.
 */
bool date_time_is_ascii_digit(char character);

uint8_t date_time_get_days_in_month(uint16_t year, uint8_t month);

void date_time_go_to_previous_day(rtc_date_time_t *date_time);

void date_time_go_to_next_day(rtc_date_time_t *date_time);

bool date_time_parse_calendar_date(const char *date_text,
                                   rtc_date_time_t *date_time);

bool date_time_parse_clock_time(const char *time_text,
                                rtc_date_time_t *date_time);

bool date_time_parse_build_timestamp(const char *build_date,
                                     const char *build_time,
                                     rtc_date_time_t *date_time);

void date_time_convert_local_to_utc(rtc_date_time_t *date_time,
                                    int32_t utc_offset_minutes,
                                    int32_t correction_seconds);

#endif /* DATE_TIME_H */
