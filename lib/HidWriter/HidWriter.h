#ifndef HID_WRITER_H
#define HID_WRITER_H

#include <Arduino.h>

#include "DateTime.h"

#ifndef DBG_CHAR_DELAY_MS
#define DBG_CHAR_DELAY_MS 5
#endif

/*
 * USB-HID printing helpers.
 *
 * A namespace, not a class: every function is stateless (the buffers are
 * function-local statics in the .cpp), so there is no object to hold.
 */
namespace HidWriter
{
    // Must be called once after USB enumeration, before any printing.
    void init();

    // Printing primitives (the only translation unit that includes
    // DigiKeyboard.h is HidWriter.cpp — do not include it yourself,
    // its symbols are header-defined and cannot be duplicated).
    void printChar(char c);
    void printPgm(const char* str);
    void printStr(const char* str);
    void printUNum(uint32_t u);
    void printNum(int32_t v);
    void print2(uint8_t v);
    void print4(uint16_t v);

    // One "label YYYY-MM-DD HH:MM:SS\n" line, e.g. "# C=2026-09-10 14:13:25".
    // The date/time comes in as a single value — see lib/DateTime.
    void printDateTime(const char* label, const RtcDateTime &dateTime);

    // Pass-throughs for the rest of the DigiKeyboard API (delays keep the
    // USB connection alive while waiting).
    void update();
    void delay(long ms);
    void sendKeyStroke(uint8_t key);
}

// Helper macros to force strings into Flash memory
#define DBG_PGM(str) HidWriter::printPgm(PSTR(str))
#define DBG_NUM(val) HidWriter::printNum(val)

#endif