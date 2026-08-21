#ifndef DEBUG_PRINTER_H
#define DEBUG_PRINTER_H

#include <Arduino.h>

#ifndef DBG_CHAR_DELAY_MS
#define DBG_CHAR_DELAY_MS 5
#endif

class DebugPrinter {
public:
    static void init();
    static void printChar(char c);
    static void printPgm(const char* str);
    static void printStr(const char* str);
    static void printUNum(uint32_t u);
    static void printNum(int32_t v);
    static void print2(uint8_t v);
    static void print4(uint16_t v);
    static void printDateTime(const char* label, uint16_t y, uint8_t m, uint8_t d, 
                              uint8_t h, uint8_t i, uint8_t s);
};

// Helper macros to force strings into Flash memory
#define DBG_PGM(str) DebugPrinter::printPgm(PSTR(str))
#define DBG_NUM(val) DebugPrinter::printNum(val)

#endif