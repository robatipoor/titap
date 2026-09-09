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

The firmware has **no Base32 decoder**: the key is compiled in as pre-decoded
raw bytes. You can set your secret in **three ways** (choose one):

#### Option A: Environment Variable (Recommended for CI/CD)

```bash
export TOTP_SECRET="JBSWY3DPEHPK3PXP"
pio run -e firmware -t upload
```

#### Option B: platformio.ini Custom Option

Add to `[env:firmware]` in `platformio.ini`:

```ini
[env:firmware]
custom_totp_secret = JBSWY3DPEHPK3PXP
```

Then just run:

```bash
pio run -e firmware -t upload
```

#### Option C: Manual Script

Run the script directly to generate `lib/Secret/secret.h`:

```bash
# A bare Base32 secret:
python3 generate_secret.py "JBSWY3DPEHPK3PXP"

# Or a whole otpauth:// URL (only secret= is used):
python3 generate_secret.py "otpauth://totp/Example:you?secret=JBSWY3DPEHPK3PXP&issuer=Example"
```

The script validates the Base32 alphabet (with typo hints for `0/O`, `1/I`),
round-trip re-encodes the bytes to check them, then writes
`lib/Secret/secret.h` — a `TOTP_SECRET_RAW[]` byte array plus
`TOTP_SECRET_LEN`. `src/main.cpp` already `#include`s that header, so you just
rebuild and flash.

To get a secret out of a QR code, paste the image into
<https://stefansundin.github.io/qrgen/> and copy the `secret=...` value.

> **Security note.** The key is compiled into the firmware. Anyone with
> physical access to the DigiSpark can read it back, so treat the device like
> a hardware security key — don't lend it, don't lose it. The checked-in
> `lib/Secret/secret.h` holds a **public test secret**; generate your own and
> keep the file private before flashing a real device.

### 3. Seed the DS3231 with UTC Time (One-Time)

```bash
# 1. Edit src/set_rtc/main.cpp and set TIMEZONE_OFFSET_MINUTES to your
#    build machine's UTC offset in whole minutes.
#    e.g. Tehran = 3*60+30, London = 0, New York (winter) = -(5*60)
# 2. Flash the RTC setter:
pio run -e seed-rtc -t upload
```

When prompted by micronucleus, **plug the DigiSpark into USB within 5 seconds**.

The RTC is set immediately at boot. USB initializes next, then the sketch
**waits for a press of the P1 button** before typing its report — so focus a
blank text editor whenever you're ready, then press the button. Every report
line starts with `#`:

- `# WRITE=OK` + `# READ=OK` + `# DONE` → success, DS3231 now keeps UTC time.
- `# FAIL=2` → DS3231 write failed (check wiring); `# FAIL=3` → read-back
  failed; `# FAIL=1` → internal compile-timestamp parse error (should never
  happen).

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
| `ERR_RTC` | DS3231 not responding or never seeded — check I²C wiring / re-run the `seed-rtc` env. |

### Tunable Options

In `src/main.cpp`:

| Define                   | Default              | Effect                                  |
|--------------------------|----------------------|-----------------------------------------|
| `PIN_BUTTON`             | `1`                  | Button input pin (P1, active-HIGH)      |
| `DEBOUNCE_MS`            | `50`                 | Button debounce window                  |
| `POST_TYPE_COOLDOWN_MS`  | `1500`               | Anti-double-trigger delay after typing  |
| `SEND_ENTER_AFTER`       | `1`                  | 1 = press Enter after code; 0 = don't   |

The secret is **not** a `#define` here anymore — set it once via
`generate_secret.py` (Step 2), which writes `lib/Secret/secret.h`.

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
├── generate_secret.py      ← Generates lib/Secret/secret.h from your secret
├── generate_secret_prebuild.py ← PlatformIO hook for auto-generation before build
├── src/
│   ├── main.cpp            ← Main firmware: button → RTC → TOTP → type
│   └── set_rtc/
│       └── main.cpp        ← One-time helper: seeds the DS3231 with UTC time
├── lib/                    ← Self-contained libraries (one folder each)
│   ├── DS3231/             ← I²C driver for the clock chip
│   ├── HidWriter/          ← Shared USB-HID text printer (wraps DigiKeyboard)
│   ├── Secret/             ← Your key bytes as PROGMEM — generated, don't edit
│   ├── SHA1/               ← SHA-1 + HMAC-SHA1 from scratch
│   └── TOTP/               ← RFC 6238 one-time-password math
└── test/
    ├── test_secret/        ← Unity: hashes the real embedded secret
    ├── test_totp/          ← Unity unit tests (host-side)
    └── test_vector/        ← Standalone RFC 6238 conformance check
```

---

## Testing

The crypto is pure C++ with no Arduino dependencies and runs on your desktop:

```bash
pio test -e test
```

Three suites run:

- **`test_totp`** — Unity unit tests against RFC 6238 Appendix B / RFC 4226
  Appendix D vectors.
- **`test_secret`** — hashes the *actual* embedded key bytes from
  `lib/Secret/secret.h` against reference codes, so a mis-typed secret or a
  botched re-generation of the header fails here on the host before anything
  is flashed.
- **`test_vector`** — a standalone RFC 6238 conformance check.

Tests are compiled with the host toolchain only — they are never linked into
the firmware binary.

---

## Memory Budget (ATtiny85: 8 KB Flash, 512 B SRAM)

Measured with PlatformIO's size checker (`pio run`):

| Region | Firmware env | Seed-RTC env | Notes                                     |
|--------|--------------|--------------|-------------------------------------------|
| Flash  | 5938 / 6650 B (89%) | 5676 / 6650 B (85%) | USB stack + DigiKeyboard dominate.        |
| Static RAM (.data+.bss) | 395 / 512 B (77%) | 230 / 512 B (45%) | Secret, buffers, USB descriptors. |

Only ~117 B of SRAM remain for the stack at runtime, which is why the code:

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
