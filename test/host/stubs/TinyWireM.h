#pragma once
#include <stdint.h>
#include <vector>

// Model TinyWireM's error-code API, including available() reporting the
// requested byte count even when requestFrom() fails.
struct FakeWire {
    uint8_t registers[256] = {};
    bool present = true;
    int fail_read_register = -1;
    uint8_t pointer = 0;
    uint8_t remaining = 0;
    std::vector<uint8_t> tx;

    void begin() {}
    void beginTransmission(uint8_t) { tx.clear(); }
    void write(uint8_t value) { tx.push_back(value); }
    uint8_t endTransmission() {
        if (!present) return 1;
        pointer = tx.at(0);
        for (unsigned i = 1; i < tx.size(); ++i)
            registers[pointer++] = tx[i];
        return 0;
    }
    uint8_t requestFrom(uint8_t, uint8_t count) {
        remaining = count;
        return !present || pointer == fail_read_register ? 1 : 0;
    }
    int available() { return remaining; }
    uint8_t read() { --remaining; return registers[pointer++]; }
};
extern FakeWire TinyWireM;
