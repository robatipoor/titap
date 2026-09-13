#include "hid_writer.h"
#include <DigiKeyboard.h>
#include <avr/pgmspace.h>

void hid_writer_init(void) {
    DigiKeyboard.sendKeyStroke(0);
    DigiKeyboard.delay(500);
}

void hid_writer_print_char(char c) {
    // The static buffer is now guaranteed to be the ONLY one in RAM,
    // no matter how many files include hid_writer.h
    static char char_buf[2] = {0, 0};
    char_buf[0] = c;
    DigiKeyboard.print(char_buf);

    DigiKeyboard.update();

    #if DBG_CHAR_DELAY_MS > 0
    DigiKeyboard.delay(DBG_CHAR_DELAY_MS);
    #endif
}

void hid_writer_print_pgm(const char* str) {
    char c;
    while ((c = pgm_read_byte(str++)) != 0) {
        hid_writer_print_char(c);
    }
}

void hid_writer_print_str(const char* str) {
    while (*str) {
        hid_writer_print_char(*str++);
    }
}

void hid_writer_print_uint(uint32_t u) {
    static char num_buf[12]; // Safe, single instance in RAM
    if (u == 0) {
        hid_writer_print_char('0');
        return;
    }

    uint8_t n = 0;
    while (u > 0) {
        num_buf[n++] = '0' + (u % 10);
        u /= 10;
    }

    while (n > 0) {
        hid_writer_print_char(num_buf[--n]);
    }
}

void hid_writer_print_num(int32_t v) {
    if (v < 0) {
        hid_writer_print_char('-');
        uint32_t u = (uint32_t)(-(v + 1));
        u++;
        hid_writer_print_uint(u);
    } else {
        hid_writer_print_uint((uint32_t)v);
    }
}

void hid_writer_print_two_digits(uint8_t v) {
    hid_writer_print_char('0' + (v / 10));
    hid_writer_print_char('0' + (v % 10));
}

void hid_writer_print_four_digits(uint16_t v) {
    hid_writer_print_two_digits(v / 100);
    hid_writer_print_two_digits(v % 100);
}

void hid_writer_print_date_time(const char* label,
                                const rtc_date_time_t* date_time) {
    hid_writer_print_pgm(label);
    hid_writer_print_four_digits(date_time->year); hid_writer_print_char('-');
    hid_writer_print_two_digits(date_time->month); hid_writer_print_char('-');
    hid_writer_print_two_digits(date_time->day); hid_writer_print_char(' ');
    hid_writer_print_two_digits(date_time->hour); hid_writer_print_char(':');
    hid_writer_print_two_digits(date_time->minute); hid_writer_print_char(':');
    hid_writer_print_two_digits(date_time->second); hid_writer_print_char('\n');
}

void hid_writer_update(void) {
    DigiKeyboard.update();
}

void hid_writer_delay(long ms) {
    DigiKeyboard.delay(ms);
}

void hid_writer_send_key_stroke(uint8_t key) {
    DigiKeyboard.sendKeyStroke(key);
}
