# DigiSpark ATtiny85 — TOTP Hardware Token (DS3231 + USB HID)

A complete, production-grade **PlatformIO** firmware that turns a $2 DigiSpark
(ATtiny85) into a TOTP token:

1. Press the button.
2. The DigiSpark reads the current UTC time from a **DS3231** RTC over I²C.
3. Computes a 6-digit **RFC 6238 TOTP** (HMAC-SHA1, 30-second step).
4. Types the code into the focused input via **USB HID keyboard** and presses Enter.

No drivers, no app, no Bluetooth — works on any OS that accepts USB keyboards.

---

## Table of Contents

1. [Hardware](#hardware)
2. [Software Setup](#software-setup)
3. [Usage](#usage)
4. [Project Layout](#project-layout)
5. [Memory Budget](#memory-budget-attiny85-8-kb-flash-512-b-sram)
6. [Limitations & Next Steps](#limitations--next-steps)

---

## Hardware

### Bill of Materials

| Part                          | Notes                                          |
|-------------------------------|------------------------------------------------|
| DigiSpark ATtiny85 (USB)      | Must have the micronucleus bootloader.         |
| DS3231 RTC module             | Tiny RTC I²C breakouts work; SQW pin unused.   |
| CR2032 cell (for DS3231)      | Keeps time when USB unplugged.                 |
| Tactile push-button (SPST-NO) | Any momentary switch.                          |
| 10 kΩ resistor (optional)     | External pull-up if P5 is unreliable.          |

### Wiring

```
   DigiSpark          DS3231 module        Button
   ──────────         ──────────────       ──────
   P0  ─────────────── SDA
   P2  ─────────────── SCL
   5V  ─────────────── VCC
   GND ─────────────── GND ────────────────┐
   P5  ────────────────────────────────────┘  (button to GND)
   P1  → on-board LED (no wiring)
```

> **About pin P5.** P5 is the ATtiny85's `RESET` line. Most DigiSpark boards
> ship with the `RSTDISBL` fuse already cleared so P5 works as a digital
> input. If your board resets when the button is pressed, either:
> - Move the button to a different pin (and update `PIN_BUTTON` in `src/main.cpp`), or
> - Burn the high fuse to `0x5F` with `avrdude` (disables reset permanently —
>   you then need a high-voltage programmer to reflash).

### ATtiny85 Pin Map

```
                ┌─────┐
        P5 (A0) ─┤1   8├─ VCC
   USB- D4 (P4) ─┤2   7├─ P2 (SCL) ── DS3231
   USB+ D3 (P3) ─┤3   6├─ P1 (LED)
           GND  ─┤4   5├─ P0 (SDA) ── DS3231
                └─────┘
```

---

## Software Setup

### 1. Install PlatformIO

```bash
pip install platformio
```

### 2. Set Your TOTP Secret

Edit `src/main.cpp`:

```cpp
#define TOTP_SECRET_BASE32   "JBSWY3DPEHPK3PXP"
```

To get the Base32 secret from an `otpauth://` QR code, paste the QR image
into <https://stefansundin.github.io/qrgen/> and copy the `secret=...` value.

> **Security note.** The secret is compiled into the firmware. Anyone with
> physical access to the DigiSpark can read it back. Treat the device as
> sensitive as a hardware security key — don't lend it, don't lose it.

### 3. Seed the DS3231 with UTC Time (One-Time)

```bash
# 1. Edit src_set_rtc/main.cpp and set TIMEZONE_OFFSET_HOURS for your location.
#    e.g. Tehran = 3.5, London = 0, New York (winter) = -5
# 2. Flash the RTC setter:
pio run -e set_rtc -t upload
```

When prompted by micronucleus, **plug the DigiSpark into USB within 5 seconds**.

LED behavior:
- **solid ON** → success, DS3231 is now seeded with UTC time.
- **fast-blink** → I²C error, check wiring.

### 4. Flash the Main Firmware

```bash
pio run -e digispark-tiny -t upload
# plug in when prompted
```

The LED will blink twice on boot → device is ready.

---

## Usage

1. Plug the DigiSpark into any USB port.
2. Wait for the **2 blinks** (ready signal).
3. Focus a TOTP input field (web page, terminal, app).
4. Press the button.
5. The 6-digit code is typed, followed by Enter.

### LED Status Cheat-Sheet

| Pattern                       | Meaning                                |
|-------------------------------|----------------------------------------|
| 2 short blinks at boot        | Ready                                  |
| LED solid ON (brief)          | Typing the code now                    |
| 3 long blinks                 | DS3231 not responding — check wiring   |
| Continuous fast blinking      | Base32 secret is invalid               |

### Tunable Options (in `src/main.cpp`)

| Define                 | Default            | Effect                                |
|------------------------|--------------------|---------------------------------------|
| `TOTP_SECRET_BASE32`   | `"JBSWY3DPEHPK3PXP"` | Your TOTP secret                    |
| `PIN_BUTTON`           | `5`                | Button input pin                      |
| `PIN_LED`              | `1`                | Status LED pin                        |
| `DEBOUNCE_MS`          | `50`               | Button debounce window                |
| `POST_TYPE_COOLDOWN`   | `1500`             | Anti-double-trigger delay after type  |
| `SEND_ENTER_AFTER`     | `1`                | 1 = press Enter after code; 0 = don't |
---

## Memory Budget (ATtiny85: 8 KB Flash, 512 B SRAM)

| Region | Usage          | Notes                                              |
|--------|----------------|----------------------------------------------------|
| Flash  | ~5–6 KB        | USB stack + DigiKeyboard dominate. Fits comfortably.|
| SRAM   | ~33 B static   | Decoded secret + state.                            |
| SRAM   | ~180 B stack   | Peak during HMAC-SHA1 (sliding-window SHA-1).      |
| SRAM   | ~300 B free    | USB scratch + DigiKeyboard buffers.                |

The SHA-1 implementation uses the 16-word sliding-window optimisation
(64 B vs the textbook 320 B schedule) specifically to fit the 512 B SRAM
budget.

---

## Limitations & Next Steps

- **One account only.** The secret is hardcoded. To support multiple
  accounts, store secrets in the DS3231's adjacent AT24C32 EEPROM
  (I²C addr 0x50) and add a "long-press to cycle account" mode.
- **No challenge/response.** This is a one-way token, not FIDO/U2F.
- **UTC only.** The DS3231 must be set to UTC. There is no on-device TZ
  awareness — if you set local time, TOTP will be wrong.
- **P5 caveat.** See the note in *Wiring* above.
- **32-bit time_t.** Overflows in 2106. Not a real concern for this device.

---

## License

MIT — see source headers.
