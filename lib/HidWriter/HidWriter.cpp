#include "HidWriter.h"
#include <DigiKeyboard.h>
#include <avr/pgmspace.h>

void HidWriter::init() {
    DigiKeyboard.sendKeyStroke(0);
    DigiKeyboard.delay(500);
}

void HidWriter::printChar(char c) {
    // The static buffer is now guaranteed to be the ONLY one in RAM, 
    // no matter how many files include HidWriter.h
    static char _charBuf[2] = {0, 0}; 
    _charBuf[0] = c;
    DigiKeyboard.print(_charBuf);
    
    DigiKeyboard.update(); 
    
    #if DBG_CHAR_DELAY_MS > 0
    DigiKeyboard.delay(DBG_CHAR_DELAY_MS);
    #endif
}

void HidWriter::printPgm(const char* str) {
    char c;
    while ((c = pgm_read_byte(str++)) != 0) {
        printChar(c);
    }
}

void HidWriter::printStr(const char* str) {
    while (*str) {
        printChar(*str++);
    }
}

void HidWriter::printUNum(uint32_t u) {
    static char _numBuf[12]; // Safe, single instance in RAM
    if (u == 0) {
        printChar('0');
        return;
    }
    
    uint8_t n = 0;
    while (u > 0) {
        _numBuf[n++] = '0' + (u % 10);
        u /= 10;
    }
    
    while (n > 0) {
        printChar(_numBuf[--n]);
    }
}

void HidWriter::printNum(int32_t v) {
    if (v < 0) {
        printChar('-');
        uint32_t u = (uint32_t)(-(v + 1));
        u++;
        printUNum(u);
    } else {
        printUNum((uint32_t)v);
    }
}

void HidWriter::print2(uint8_t v) {
    printChar('0' + (v / 10));
    printChar('0' + (v % 10));
}

void HidWriter::print4(uint16_t v) {
    print2(v / 100);
    print2(v % 100);
}

void HidWriter::printDateTime(const char* label, uint16_t y, uint8_t m, uint8_t d,
                                 uint8_t h, uint8_t i, uint8_t s) {
    printPgm(label);
    print4(y); printChar('-'); print2(m); printChar('-'); print2(d); printChar(' ');
    print2(h); printChar(':'); print2(i); printChar(':'); print2(s); printChar('\n');
}

void HidWriter::update() {
    DigiKeyboard.update();
}

void HidWriter::delay(long ms) {
    DigiKeyboard.delay(ms);
}

void HidWriter::sendKeyStroke(uint8_t key) {
    DigiKeyboard.sendKeyStroke(key);
}