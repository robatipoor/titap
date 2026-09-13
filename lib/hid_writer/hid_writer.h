#ifndef HID_WRITER_H
#define HID_WRITER_H

#include <Arduino.h>

#include "date_time.h"

#ifndef DBG_CHAR_DELAY_MS
#define DBG_CHAR_DELAY_MS 5
#endif

/*
 * USB-HID printing helpers.
 *
 * Free functions, not a namespace: every function is stateless (the buffers
 * are function-local statics in the .cpp), so there is no object to hold.
 */

// Must be called once after USB enumeration, before any printing.
void hid_writer_init(void);

// Printing primitives (the only translation unit that includes
// DigiKeyboard.h is hid_writer.cpp — do not include it yourself,
// its symbols are header-defined and cannot be duplicated).
void hid_writer_print_char(char c);
void hid_writer_print_pgm(const char* str);
void hid_writer_print_str(const char* str);
void hid_writer_print_uint(uint32_t u);
void hid_writer_print_num(int32_t v);
void hid_writer_print_two_digits(uint8_t v);
void hid_writer_print_four_digits(uint16_t v);

// One "label YYYY-MM-DD HH:MM:SS\n" line, e.g. "# C=2026-09-10 14:13:25".
// The date/time comes in as a pointer — see lib/date_time.
void hid_writer_print_date_time(const char* label,
                                const rtc_date_time_t* date_time);

// Pass-throughs for the rest of the DigiKeyboard API (delays keep the
// USB connection alive while waiting).
void hid_writer_update(void);
void hid_writer_delay(long ms);
void hid_writer_send_key_stroke(uint8_t key);

// Helper macros to force strings into Flash memory
#define DBG_PGM(str) hid_writer_print_pgm(PSTR(str))
#define DBG_NUM(val) hid_writer_print_num(val)

#endif /* HID_WRITER_H */
