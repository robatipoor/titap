#include "ds3231.h"
#include <TinyWireM.h>
#include <cassert>
#include <cstring>

FakeWire TinyWireM;

static void reset() {
    TinyWireM = FakeWire();
    // 2024-02-29 23:59:58 UTC
    const uint8_t time[] = {0x58, 0x59, 0x23, 5, 0x29, 0x02, 0x24};
    memcpy(TinyWireM.registers, time, sizeof(time));
    assert(ds3231_begin());
}

int main() {
    assert(ds3231_get_unix_time() == 0); // begin is required
    reset();
    assert(ds3231_get_unix_time() == 1709251198UL);
    TinyWireM.registers[15] = 0x80; // oscillator stops after startup
    assert(ds3231_get_unix_time() == 0);
    TinyWireM.registers[15] = 0;
    assert(ds3231_get_unix_time() == 1709251198UL);

    TinyWireM.present = false;
    assert(!ds3231_begin());
    assert(ds3231_get_unix_time() == 0);
    TinyWireM.present = true; // late connection must recover
    assert(ds3231_get_unix_time() == 1709251198UL);

    TinyWireM.fail_read_register = 15;
    assert(!ds3231_begin());
    assert(ds3231_get_unix_time() == 0);
    reset();
    TinyWireM.fail_read_register = 0;
    rtc_date_time_t dt;
    assert(!ds3231_get_time(&dt));
    assert(ds3231_get_unix_time() == 0);
    reset();
    TinyWireM.registers[5] |= 0x80; // century bit is outside supported range
    assert(!ds3231_get_time(&dt));
    reset();
    TinyWireM.registers[0] = 0x1A; // malformed BCD that formerly became 20
    assert(!ds3231_get_time(&dt));
    reset();
    TinyWireM.registers[6] = 0xA0;
    assert(!ds3231_get_time(&dt));

    const uint8_t invalid_hours[] = {0x40, 0x60, 0x53, 0x73};
    for (uint8_t hour : invalid_hours) {
        reset();
        TinyWireM.registers[2] = hour;
        assert(!ds3231_get_time(&dt));
    }
    const uint8_t hours[] = {0x52, 0x72, 0x41, 0x61};
    const uint8_t expected[] = {0, 12, 1, 13};
    for (unsigned i = 0; i < sizeof(hours); ++i) {
        reset();
        TinyWireM.registers[2] = hours[i];
        assert(ds3231_get_time(&dt));
        assert(dt.hour == expected[i]);
    }

    reset();
    TinyWireM.registers[14] = 0x9F;
    TinyWireM.registers[15] = 0x8B;
    assert(ds3231_commit_time());
    assert(TinyWireM.registers[14] == 0x1F);
    assert(TinyWireM.registers[15] == 0x0B);
    rtc_date_time_init(&dt, 2000, 1, 1, 0, 0, 0);
    assert(ds3231_set_time(&dt));
    assert(ds3231_get_unix_time() == 946684800UL);
    rtc_date_time_init(&dt, 2099, 12, 31, 23, 59, 59);
    assert(ds3231_set_time(&dt));
    assert(ds3231_get_unix_time() == 4102444799UL);
}
