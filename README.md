# titap — DigiSpark ATtiny85 TOTP Hardware Token (DS3231 + USB HID)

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
5. [Testing](#testing)
6. [Memory Budget](#memory-budget-attiny85-8-kb-flash-512-b-sram)
7. [Limitations & Next Steps](#limitations--next-steps)

---

## Hardware

### Bill of Materials

| Part                          | Notes                                          |
|-------------------------------|------------------------------------------------|
| DigiSpark ATtiny85 (USB)      | Must have the micronucleus bootloader.         |
| DS3231 RTC module             | Tiny RTC I²C breakouts work; SQW pin unused.   |
| CR2032 cell (for DS3231)      | Keeps time when USB unplugged.                 |
| Tactile push-button (SPST-NO) | Any momentary switch.                          |
| 10 kΩ resistor (optional)     | External pull-down for noise immunity.         |

### Wiring

```
┌───────────┐                       ┌───────────────┐
│           │ P0 ────────────────── │ SDA           │
│           │                       │               │
│           │ P2 ────────────────── │ SCL           │
│   MCU     │                       │      DS3231   │
│           │ 5V ────────────────── │ VCC           │
│ Digispark │                       │               │
│ Attiny85  │ GND ───────────────── │ GND           │
│           │                       └───────────────┘
│           │
│           │ 5V ─────────────────────────────────── VCC (Button)
│           │
│           │ P1 ─────────┬───────────────────────── OUT (Button)
│           │             │
│           │             └──[ 10kΩ ]─────────────── GND
└───────────┘
```

> **About P1 and the on-board LED.** The DigiSpark has only six pins:
> P0/P2 = I²C, P3/P4 = USB, P5 = RESET, leaving **P1** as the only usable
> GPIO. The button takes P1 and is wired active-HIGH (button → 5V), so the
> on-board LED cannot be used: this firmware has **no status blinking at
> all** — all feedback is typed as text over USB HID (see *Usage*).
> If you ever need a second GPIO, burn the `RSTDISBL` fuse so P5 becomes a
> plain GPIO and move the button there (`PIN_BUTTON` in `src/main.cpp`).

---

## Software Setup

### 1. Install PlatformIO

```bash
pip install platformio
```

### 2. Set Your TOTP Secret

Edit `src/main.cpp`:

```cpp
static const char TOTP_SECRET_PROGMEM[] PROGMEM = "ZYNPBWLGBBCIHDIMOF4F2YF5M4";
```

To get the Base32 secret from an `otpauth://` QR code, paste the QR image
into <https://stefansundin.github.io/qrgen/> and copy the `secret=...` value.
The decoder accepts lowercase letters, spaces, dashes and `=` padding;
the raw key may be up to 20 bytes (160-bit).

> **Security note.** The secret is compiled into the firmware. Anyone with
> physical access to the DigiSpark can read it back. Treat the device as
> sensitive as a hardware security key — don't lend it, don't lose it.

### 3. Seed the DS3231 with UTC Time (One-Time)

```bash
# 1. Edit src/set_rtc/main.cpp and set TIMEZONE_OFFSET_MINUTES to your
#    build machine's UTC offset in whole minutes.
#    e.g. Tehran = 3*60+30, London = 0, New York (winter) = -(5*60)
# 2. Open a blank text editor window (the device will type its report into it).
# 3. Flash the RTC setter:
pio run -e seed-rtc -t upload
```

When prompted by micronucleus, **plug the DigiSpark into USB within 5 seconds**.

The device sets the RTC immediately at boot, waits ~3 s (plus up to 10 s
for a button press), then types its report into the focused text editor:

- `WRITE=OK` + `READ=OK` + `DONE` → success, DS3231 now keeps UTC time.
- `FAIL=2` → DS3231 write failed (check wiring); `FAIL=3` → read-back failed;
  `FAIL=1` → internal compile-timestamp parse error (should never happen).

### 4. Flash the Main Firmware

```bash
pio run -e firmware -t upload
# plug in when prompted
```

There is no ready signal — after ~3 s of USB enumeration the device sits
silent until you press the button or an error occurs.

---

## Usage

1. Plug the DigiSpark into any USB port and wait ~3 seconds.
2. Focus a TOTP input field (web page, terminal, app).
3. Press and release the button.
4. The 6-digit code is typed, followed by Enter.

### Typed-Message Cheat-Sheet

All feedback is typed over USB HID into whatever field has focus:

| Message typed | Meaning                                        |
|---------------|------------------------------------------------|
| `123456` + Enter | Success — the current TOTP code.            |
| `ERR_SECRET` (repeats every second) | Base32 secret invalid — fix `TOTP_SECRET_PROGMEM` in `src/main.cpp`. |
| `ERR_RTC` | DS3231 not responding or never seeded — check I²C wiring / re-run the `seed-rtc` env. |

### Tunable Options

In `src/main.cpp`:

| Define                   | Default              | Effect                                  |
|--------------------------|----------------------|-----------------------------------------|
| `TOTP_SECRET_PROGMEM`    | `"ZYNPBWLGBBCIHDIMOF4F2YF5M4"` | Your Base32 TOTP secret        |
| `PIN_BUTTON`             | `1`                  | Button input pin (P1, active-HIGH)      |
| `DEBOUNCE_MS`            | `50`                 | Button debounce window                  |
| `POST_TYPE_COOLDOWN_MS`  | `1500`               | Anti-double-trigger delay after typing  |
| `SEND_ENTER_AFTER`       | `1`                  | 1 = press Enter after code; 0 = don't   |

In `src/set_rtc/main.cpp` (one-time seeding):

| Define                        | Default        | Effect                                   |
|-------------------------------|----------------|------------------------------------------|
| `TIMEZONE_OFFSET_MINUTES`     | `3*60+30`      | Build machine's UTC offset in minutes    |
| `EXTRA_SECONDS`               | `0`            | Compensation for slow compile→upload time|
| `ACTUALLY_WRITE_TIME`         | `1`            | 0 = read-only test run                   |
| `VERIFY_READBACK`             | `1`            | Read the time back and report it         |

---

## Project Layout

```
titap/
├── platformio.ini          ← Build configuration (3 environments)
├── src/
│   ├── main.cpp            ← Main firmware: button → RTC → TOTP → type
│   └── set_rtc/
│       └── main.cpp        ← One-time helper: seeds the DS3231 with UTC time
├── lib/                    ← Self-contained libraries (one folder each)
│   ├── Base32/             ← Decodes the secret string
│   ├── DS3231/             ← I²C driver for the clock chip
│   ├── HidWriter/          ← Shared USB-HID text printer (wraps DigiKeyboard)
│   ├── SHA1/               ← SHA-1 + HMAC-SHA1 from scratch
│   └── TOTP/               ← RFC 6238 one-time-password math
└── test/
    ├── test_totp/          ← Unity unit tests (host-side)
    └── test_vector/        ← Standalone RFC 6238 conformance check
```

---

## Testing

The crypto is pure C++ with no Arduino dependencies and runs on your desktop:

```bash
pio test -e test
```

Two suites run: Unity unit tests (`test_totp`) against RFC 6238 Appendix B /
RFC 4226 Appendix D vectors, and a standalone conformance check
(`test_vector`). Tests are compiled with the host toolchain only — they are
never linked into the firmware binary.

---

## Memory Budget (ATtiny85: 8 KB Flash, 512 B SRAM)

Measured with PlatformIO's size checker (`pio run`):

| Region | Firmware env | Seed-RTC env | Notes                                     |
|--------|--------------|--------------|-------------------------------------------|
| Flash  | 6230 / 6650 B (94%) | 5664 B | USB stack + DigiKeyboard dominate.        |
| Static RAM (.data+.bss) | 424 / 512 B (83%) | 230 B | Secret, buffers, USB descriptors. |

Only ~88 B of SRAM remain for the stack at runtime, which is why the code:

- stores strings and the secret in Flash (`PROGMEM`),
- keeps SHA-1/HMAC work buffers as statics instead of stack arrays,
- uses the 16-word sliding-window SHA-1 schedule (64 B vs the textbook
  320 B),
- disables interrupts during HMAC computation so the USB ISR can't clash
  with peak stack usage.

---

## Limitations & Next Steps

- **One account only.** The secret is hardcoded. To support multiple
  accounts, store secrets in the DS3231's adjacent AT24C32 EEPROM
  (I²C addr 0x50) and add a "long-press to cycle account" mode.
- **No challenge/response.** This is a one-way token, not FIDO/U2F.
- **UTC only.** The DS3231 must be set to UTC. There is no on-device TZ
  awareness — if you set local time, TOTP will be wrong.
- **No status LED.** P1 is shared between the button and the onboard LED;
  feedback is typed text only (see *Typed-Message Cheat-Sheet*).
- **32-bit time_t.** Overflows in 2106. Not a real concern for this device.

---

## License

MIT — see source headers.
