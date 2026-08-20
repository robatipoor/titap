/*
 * ============================================================================
 *  ds3231.h — Lightweight DS3231 driver declarations
 * ============================================================================
 */

#ifndef DS3231_H
#define DS3231_H

#include <Arduino.h>

class DS3231 {
public:
    void begin();
    bool setTime(uint16_t year, uint8_t month, uint8_t day,
                 uint8_t hour, uint8_t minute, uint8_t second);
    bool getTime(uint16_t &year, uint8_t &month, uint8_t &day,
                 uint8_t &hour, uint8_t &minute, uint8_t &second);
    uint32_t getUnixTime();

private:
    uint8_t dec2bcd(uint8_t v);
    uint8_t bcd2dec(uint8_t v);
    bool isLeapYear(uint16_t y);
    uint32_t dateTimeToUnix(uint16_t year, uint8_t month, uint8_t day,
                            uint8_t hour, uint8_t minute, uint8_t second);
};

#endif // DS3231_H