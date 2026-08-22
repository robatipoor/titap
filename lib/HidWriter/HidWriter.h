#ifndef HID_WRITER_H
#define HID_WRITER_H

#include <Arduino.h>

#ifndef DBG_CHAR_DELAY_MS
#define DBG_CHAR_DELAY_MS 5
#endif

class HidWriter {
public:
    // Must be called once after USB enumeration, before any printing.
    static void init();

    // Printing primitives (the only translation unit that includes
    // DigiKeyboard.h is HidWriter.cpp — do not include it yourself,
    // its symbols are header-defined and cannot be duplicated).
    static void printChar(char c);
    static void printPgm(const char* str);
    static void printStr(const char* str);
    static void printUNum(uint32_t u);
    static void printNum(int32_t v);
    static void print2(uint8_t v);
    static void print4(uint16_t v);
    static void printDateTime(const char* label, uint16_t y, uint8_t m, uint8_t d,
                              uint8_t h, uint8_t i, uint8_t s);

    // Pass-throughs for the rest of the DigiKeyboard API (delays keep the
    // USB connection alive while waiting).
    static void update();
    static void delay(long ms);
    static void sendKeyStroke(uint8_t key);
};

// Helper macros to force strings into Flash memory
#define DBG_PGM(str) HidWriter::printPgm(PSTR(str))
#define DBG_NUM(val) HidWriter::printNum(val)

#endif