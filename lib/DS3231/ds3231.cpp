/*
 * ============================================================================
 *  ds3231.cpp — Lightweight DS3231 driver implementation
 * ============================================================================
 */

#include "ds3231.h"
#include <TinyWireM.h>
#include <avr/pgmspace.h>

#define DS3231_ADDR 0x68

#ifndef I2C_WRITE
#define I2C_WRITE(x) TinyWireM.write(x)
#endif
#ifndef I2C_READ
#define I2C_READ() TinyWireM.read()
#endif

void DS3231::begin() {
    TinyWireM.begin();
    
    /* Clear the Oscillator Stop Flag (OSF) in status register 0x0F.
     * This ensures the RTC time is considered valid and running. */
    TinyWireM.beginTransmission(DS3231_ADDR);
    I2C_WRITE(0x0F);
    I2C_WRITE(0x00);
    TinyWireM.endTransmission();
}

bool DS3231::setTime(uint16_t year, uint8_t month, uint8_t day,
                     uint8_t hour, uint8_t minute, uint8_t second) {
    TinyWireM.beginTransmission(DS3231_ADDR);
    I2C_WRITE(0x00); /* Start at seconds register */
    
    I2C_WRITE(dec2bcd(second) & 0x7F);
    I2C_WRITE(dec2bcd(minute) & 0x7F);
    I2C_WRITE(dec2bcd(hour) & 0x3F); /* 24-hour mode */
    I2C_WRITE(0x01);                 /* Day of week (dummy value) */
    I2C_WRITE(dec2bcd(day) & 0x3F);
    I2C_WRITE(dec2bcd(month) & 0x1F);
    I2C_WRITE(dec2bcd((uint8_t)(year - 2000)));
    
    return TinyWireM.endTransmission() == 0;
}

bool DS3231::getTime(uint16_t &year, uint8_t &month, uint8_t &day,
                     uint8_t &hour, uint8_t &minute, uint8_t &second) {
    TinyWireM.beginTransmission(DS3231_ADDR);
    I2C_WRITE(0x00);
    if (TinyWireM.endTransmission() != 0) return false;

    TinyWireM.requestFrom(DS3231_ADDR, (uint8_t)7);
    if (TinyWireM.available() < 7) return false;

    second = bcd2dec(I2C_READ() & 0x7F);
    minute = bcd2dec(I2C_READ() & 0x7F);
    hour   = bcd2dec(I2C_READ() & 0x3F);
    I2C_READ(); /* Discard day of week */
    day   = bcd2dec(I2C_READ() & 0x3F);
    month = bcd2dec(I2C_READ() & 0x1F);
    year  = 2000 + bcd2dec(I2C_READ());
    
    return true;
}

uint32_t DS3231::getUnixTime() {
    uint16_t year;
    uint8_t month, day, hour, minute, second;
    
    if (!getTime(year, month, day, hour, minute, second)) {
        return 0; /* Return 0 on I2C failure */
    }
    
    /* Sanity check to prevent crashes if RTC returns garbage data */
    if (month < 1 || month > 12 || day < 1 || day > 31 || 
        hour > 23 || minute > 59 || second > 59) {
        return 0; 
    }
    
    return dateTimeToUnix(year, month, day, hour, minute, second);
}

uint8_t DS3231::dec2bcd(uint8_t v) {
    return ((v / 10) << 4) | (v % 10);
}

uint8_t DS3231::bcd2dec(uint8_t v) {
    return ((v >> 4) * 10) + (v & 0x0F);
}

bool DS3231::isLeapYear(uint16_t y) {
    return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0);
}

uint32_t DS3231::dateTimeToUnix(uint16_t year, uint8_t month, uint8_t day,
                                uint8_t hour, uint8_t minute, uint8_t second) {
    /* Days from 1970-01-01 to 2000-01-01 is exactly 10957 days */
    uint32_t days = 10957; 
    
    for (uint16_t y = 2000; y < year; y++) {
        days += isLeapYear(y) ? 366 : 365;
    }
    
    /* Resides in Flash (PROGMEM): a 12-entry uint16_t table would otherwise
     * cost 24 bytes of the ATtiny85's 512-byte SRAM permanently. */
    static const uint16_t daysBeforeMonth[] PROGMEM = {
        0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334
    };

    days += pgm_read_word(&daysBeforeMonth[month - 1]);
    if (month > 2 && isLeapYear(year)) {
        days += 1;
    }
    days += day - 1;
    
    return (days * 86400UL) + (hour * 3600UL) + (minute * 60UL) + second;
}