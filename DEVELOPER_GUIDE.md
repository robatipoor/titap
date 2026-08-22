# titap — Developer Guide

Everything you need to understand, build, and debug this project. Read this
top to bottom once; keep it as a reference.

> **What it is, in one line:** a $2 **DigiSpark** (ATtiny85) that types your
> 2-factor-authentication (TOTP) code into your computer when you press a
> button. No phone, no app, no Bluetooth — it shows up as a USB keyboard.

---

## 1. The Big Picture (Data Flow)

When you press the button, this happens, in order:

```
[Button press]
      │
      ▼
┌─────────────────┐   ┌─────────────────┐   ┌─────────────────────┐
│ DS3231 RTC chip │──▶│ read UTC time   │──▶│ compute 6-digit TOTP │
│ (over I²C)      │   │ (Unix seconds)  │   │ (RFC 6238 / HMAC-SHA1)│
└─────────────────┘   └─────────────────┘   └─────────────────────┘
                                                     │
                                                     ▼
                                          ┌─────────────────────┐
                                          │ type digits via USB │
                                          │ HID keyboard + Enter │
                                          └─────────────────────┘
```

The three hardest ideas behind it:

1. **TOTP = "the code changes every 30 seconds."** Both your phone app and
   this device compute the *same* code from (a) your shared secret and
   (b) the current UTC time. If the device's clock is correct, the codes match.
2. **The DS3231 is the "clock."** It keeps time (with a battery) even when
   USB is unplugged. The device never talks to the internet — it reads UTC
   from this tiny I²C chip.
3. **USB HID = "pretend to be a keyboard."** The ATtiny85's USB pins
   (P3/P4) emulate a keyboard, so the OS just sees keystrokes. That's why
   there are no drivers.

---

## 2. Repository Layout

```
titap/
├── platformio.ini          ← Build configuration (3 "environments")
├── src/
│   ├── main.cpp            ← Main firmware: button → RTC → TOTP → type
│   └── set_rtc/
│       └── main.cpp        ← One-time helper: seeds the DS3231 with UTC time
├── lib/                    ← Self-contained libraries (one folder each)
│   ├── Base32/             ← base32.cpp/h  — decodes the secret string
│   ├── DS3231/             ← ds3231.cpp/h  — I²C driver for the clock chip
│   ├── HidWriter/          ← hidwriter.cpp/h — shared USB-HID text printer
│   ├── SHA1/               ← sha1.cpp/h    — SHA-1 + HMAC-SHA1 from scratch
│   └── TOTP/               ← totp.cpp/h    — RFC 6238 one-time-password math
└── test/
    ├── test_totp/          ← Unity unit tests for TOTP::compute (host-side)
    └── test_vector/        ← Standalone RFC 6238 conformance check
```

| File | Role in one sentence |
|------|----------------------|
| `src/main.cpp` | The app. Reads time, computes code, types it. |
| `src/set_rtc/main.cpp` | A separate "installer" sketch that writes UTC time to the DS3231 once. |
| `lib/Base32` | Decodes your Base32 `secret=` string into raw key bytes. |
| `lib/DS3231` | Talks to the clock chip over I²C; converts calendar → Unix time. |
| `lib/HidWriter` | Types text over USB HID; the only file allowed to include `DigiKeyboard.h`. |
| `lib/SHA1` | The crypto. SHA-1 hash + HMAC-SHA1, written to fit in 512 B RAM. |
| `lib/TOTP` | Combines secret + time → 6-digit code, per RFC 6238. |

> `src/set_rtc/` is **not** part of the main app. It's a different program
> that runs once to set the clock, then you flash the real app back over it.
> See §6.

---

## 3. The Startup Sequence (`setup()` in `src/main.cpp`)

Read this in order — it's the whole app's skeleton:

1. **Configure the button pin.** Plain `INPUT` — no internal pull-up,
   explicitly disabled. The button wires P1 to 5V (active-HIGH) because the
   P1 LED circuit interferes with the internal pull-up; an external 10 kΩ
   pull-down to GND is recommended for noise immunity.
2. **Wait 2000 ms** so the host PC enumerates the USB keyboard, then flush
   HID state (`HidWriter::init()`).
3. **Decode the secret** (`Base32::decode` from a PROGMEM copy). If it's
   malformed → type `ERR_SECRET` every second forever (there is no code to
   type without a secret). There is **no compile-time guard** — if you ship
   the default test secret, the build will happily succeed.
4. **Start I²C + DS3231.** Not fatal at boot if the chip is missing — you
   might plug it in later; the error is reported per-button-press.

> ⚠️ The stock secret `ZYNPBWLGBBCIHDIMOF4F2YF5M4` in `src/main.cpp`
> (`TOTP_SECRET_PROGMEM`) is a public placeholder. Replace it with the
> `secret=` value from your account's QR code before flashing.

---

## 4. The Main Loop (`loop()` in `src/main.cpp`)

`loop()` runs forever. Each pass:

1. **`HidWriter::update()`** — must be called constantly or the host drops
   the USB device after ~500 ms of silence.
2. **Debounced button read** (`buttonHeld()`). The button is *active-HIGH*
   (pressed = reads `HIGH`), so it needs debouncing to ignore mechanical
   bounce.
3. **Wait for release.** The code fires on *press-and-release*, so holding
   the button doesn't spam codes.
4. **Read time:** `rtc.getUnixTime()`. `0` means "RTC broken or unseeded" →
   type `ERR_RTC`, pause, give up until the next press.
5. **Compute:** with interrupts disabled, `TOTP::compute(secret, len, unixTime)`
   → `TOTP::format()` into a global 7-byte buffer.
6. **Type it** via `HidWriter::printStr()` (this is the keyboard emulation).
7. Optionally press **Enter** (HID keycode `0x28`, gated by `SEND_ENTER_AFTER`).
8. **Cooldown** 1.5 s so switch bounce can't double-fire.

### The button debouncer (classic "change + settle" pattern)

```cpp
if (reading != lastReading) { lastChangeMs = now; lastReading = reading; }
if ((now - lastChangeMs) > DEBOUNCE_MS) stableState = reading;
return stableState == HIGH;
```

Ignore the current reading until it has *stayed the same* for 50 ms. This is
the textbook Arduino debounce — remember it, you'll see it everywhere.

---

## 5. Deep Dive: Each Library

### 5.1 `lib/Base32` — the secret decoder

Your secret is given to you as a **Base32** string (that's what the QR code's
`secret=` value is). This file turns it back into raw bytes:

```
"JBSWY3DPEHPK3PXP"   ──decode──▶  10 raw key bytes
```

- Every 8 output bits come from 8 input characters' worth of 5-bit groups.
- Ignores spaces/dashes/underscores/`=` padding (so users can paste ugly
  strings); lowercase letters are accepted.
- Returns the number of bytes, or `-1` on invalid input or if the output
  buffer would overflow.

### 5.2 `lib/DS3231` — the clock chip driver

The DS3231 stores time in **BCD** format (each digit is 4 bits: `0x37` = 37).
Two helpers convert:

- `bcd2dec(0x37)` → 37
- `dec2bcd(37)` → 0x37

Key functions:

| Function | What it does |
|----------|--------------|
| `begin()` | Starts the I²C bus (P0 = SDA, P2 = SCL) and clears the oscillator-stopped flag (status register 0x0F) so the clock reads as valid. |
| `getTime()` | Reads 7 BCD registers over I²C (sec, min, hr, dow, day, mon, yr). Returns `false` if the chip doesn't ACK. |
| `getUnixTime()` | Calls `getTime()`, sanity-checks the fields (month 1–12, day 1–31, h<24, m<59, s<59), then converts calendar → Unix seconds. Returns `0` on I²C failure **or** garbage data — both mean "not usable". |
| `setTime()` | Writes UTC to the chip in one burst starting at the seconds register. Returns `true` only if the bus ACKs. |

The Unix conversion starts from a fixed constant (10957 days from
1970-01-01 to 2000-01-01), walks each year adding 365/366 days
(`isLeapYear`), adds the precomputed days-before-month table plus a leap-day
fix, then scales to seconds. Simple and slow — exactly right for a chip
that only needs it once per button press.

> `uint32_t` timestamps overflow in 2106. Nobody here will care.

### 5.3 `lib/HidWriter` — the shared text printer

Every typed character goes through here. It wraps DigiKeyboard with:

- `printChar/printPgm/printStr/printNum/printDateTime` — small printing
  primitives; `printPgm` streams strings straight out of Flash.
- `update()/delay()` — pass-throughs that keep the USB connection alive
  while waiting (never use bare `delay()`).
- `DBG_PGM("text")` / `DBG_NUM(x)` macros used by both sketches.

Only `HidWriter.cpp` includes `DigiKeyboard.h` — its symbols are
header-defined and cannot be duplicated, so nothing else may include it.
Per-character pacing comes from `DBG_CHAR_DELAY_MS` (default 5 ms).

### 5.4 `lib/SHA1` — the crypto (read this carefully)

**Why it's weird:** ATtiny85 has only **512 bytes of SRAM**. A textbook
SHA-1 keeps an 80-word "message schedule" = 320 bytes. That's more than half
the RAM. So this implementation uses the **16-word sliding window** (64 B).

**Design constraint — "exactly two blocks":** the code is *not* a general
SHA-1 streaming API (no `init/update/final`). It processes messages that fit
in exactly **two 64-byte blocks**. That's always true here because the only
messages HMAC hashes are the 8-byte counter and the 20-byte inner digest.

The math:

```
HMAC(K, m) = SHA1( (K ⊕ opad) || SHA1( (K ⊕ ipad) || m ) )
```

- `ipad = 0x36`, `opad = 0x5C`.
- Key ≤ 64 bytes is zero-padded into a 64-byte block and XORed in place
  (the buffer is reused: `k_block ⊕ ipad`, hash, then `⊕ ipad ⊕ opad` to
  get `K ⊕ opad` back — clever memory reuse on a 512 B part).
- Guards: `msg_len` is clamped to 55 bytes so the padding never overflows
  its block; keys longer than 64 bytes are clamped too (never reached — the
  firmware decodes the secret into a 20-byte buffer).

### 5.5 `lib/TOTP` — the 6-digit code (RFC 6238)

```
T  = floor(unixTime / 30)              ← the "30-second window" number
counter = T as 8-byte big-endian
mac = HMAC-SHA1(secret, counter)
offset = mac[19] & 0x0F                 ← dynamic truncation
bin = 4 bytes at mac[offset..], top bit masked off
code = bin mod 1,000,000               ← last 6 digits
```

- `format()` zero-pads to always 6 digits (`1234` → `"001234"`) using manual
  division, because `printf` is too heavy for this chip.

---

## 6. `platformio.ini` — Three Programs, One File Tree

PlatformIO lets one project build **multiple environments**. This project
builds two AVR programs and one native test run, all sharing `lib/`:

| Env            | What it builds                          | When you use it |
|----------------|-----------------------------------------|-----------------|
| `firmware`     | The TOTP app (`src/` minus `set_rtc/`)  | All the time. Default env. |
| `seed-rtc`     | Only `src/set_rtc/main.cpp`             | Once, to set the clock. |
| `test`         | Native (host) unit tests under `test/`  | Development, no hardware. |

```ini
[env:firmware]
extends = avr_common
build_src_filter = +<*> -<set_rtc/>   # "everything, except set_rtc/"
[env:seed-rtc]
extends = avr_common
build_src_filter = +<set_rtc/>        # "only set_rtc/"
[env:test]
platform  = native
test_framework = unity
```

`build_src_filter` is just a **source-file filter** — a way to build
different subsets of the same tree.

Common settings every AVR env inherits from `[avr_common]`:

- `board = digispark-tiny`, `framework = arduino`, `platform = atmelavr`.
- `upload_protocol = micronucleus` — DigiSpark's bootloader. **You must plug
  the USB in within ~5 seconds of the uploader asking.**
- `-DUSB_VID/-DUSB_PID` — must match the keyboard library's USB descriptor.
- `-mcall-prologues`, `-Os`, `-flto`, section GC — squeeze the code size.
- `board_upload.maximum_size = 6650` — hard flash budget (bootloader eats the
  rest of the 8 KB).

---

## 7. Memory Constraints (Why the Code Looks the Way It Does)

Measured with `pio run`'s size checker:

| Resource | Budget | Firmware env | Seed-RTC env | Consequence |
|----------|--------|--------------|--------------|-------------|
| Flash    | 6650 B | 6230 B (94%) | 5664 B       | Almost no room — every addition is a real decision. |
| Static SRAM (.data+.bss) | 512 B | 424 B (83%) | 230 B | ~88 B left for stack + ISR frames on the main app. |

Because of this, the code does things that look odd to a desktop developer:

- **No `printf` / `String`** — both drag in way too much code + RAM. Manual
  digit formatting instead.
- **No dynamic allocation** (`new`/`malloc`) — fixed-size buffers only.
- **Strings live in Flash** — `PROGMEM` + `pgm_read_byte` everywhere
  (`TOTP_SECRET_PROGMEM`, error strings, labels).
- **Block-at-a-time SHA-1** — no streaming state; 2-block-only messages.
- **Buffer reuse** — the HMAC `k_block` is XORed in place for ipad→opad.
- **Static work buffers** — SHA-1 schedule/context and HMAC buffers are
  `static`, not stack arrays, so peak stack stays shallow.
- **Interrupts off during HMAC** — the USB ISR can't be allowed to nest on
  top of the deepest call chain when free headroom is ~88 B.

Rule of thumb for this project: *if a change adds more than ~100 bytes of
flash or a big stack array, think twice and measure.*

---

## 8. How to Debug

The DigiSpark has **no serial port** — that's the #1 shock for people coming
from regular Arduinos. There is no `Serial.print()`. And because the button
owns P1, there is **no status LED either**: the firmware never drives the
on-board LED. Your only feedback channel is the device *typing text* over
USB HID into whatever field has focus.

### 8.1 The typed-message language

Open a plain text editor before plugging in / pressing the button, then
match what gets typed:

| Typed message | Source | Meaning |
|---------------|--------|---------|
| `<6 digits>` + Enter | main app | Success — the current TOTP code. |
| `ERR_SECRET` (repeats ~every second forever) | main app `setup()` | Base32 decode failed → check `TOTP_SECRET_PROGMEM`. |
| `ERR_RTC` (once per button press) | main app `loop()` | DS3231 didn't answer or returned garbage → see §8.3. |
| `SET_RTC`, `BTN=P1->VCC` | seed-rtc banner | Report start; expected wiring reminder. |
| `C=<local>` / `U=<UTC>` | seed-rtc | Compile timestamp and its UTC conversion. |
| `TZ=210` / `EX=0` | seed-rtc | The offset minutes and extra seconds applied. |
| `WRITE=OK` / `WRITE=ERR` | seed-rtc | Register write ACKed or not. |
| `READ=OK` + `R=<time>` / `READ=ERR` | seed-rtc | Read-back verification result. |
| `FAIL=1/2/3` | seed-rtc | 1 = parse error, 2 = write failed, 3 = read-back failed. |
| `DONE` | seed-rtc | Everything OK. |

Note the seed-rtc flow: the RTC is written immediately at boot; the sketch
then waits ~3 s (plus up to 10 s for a button press) before typing, so you
have time to focus the editor. All timings are defines at the top of
`src/set_rtc/main.cpp`.

When you change behaviour, print a *new, distinct* message — typing is the
only debug channel you have.

### 8.2 Host-side unit tests (fast, no hardware)

The crypto is pure C++ with no Arduino dependencies, so it runs on your
desktop via the native `test` environment. Tests live under `test/` and are
compiled only with the host toolchain — they are **never linked into the
firmware**, so the DigiSpark flash binary is unaffected by them.

```bash
pio test -e test
```

Two suites run:

- `test_totp` — Unity tests for `TOTP::compute` (RFC 6238 Appendix B vectors,
  RFC 4226 Appendix D counter-0 vector, 30-second window edges, single-byte /
  empty / 64-byte secrets, `uint32_t` boundary timestamps, result range).
- `test_vector` — standalone RFC 6238 conformance check for HMAC-SHA1 + TOTP
  (has its own `main()`, so it also compiles standalone).

For a quick single-file check without PlatformIO:

```bash
# verify HMAC-SHA1 / TOTP against the official RFC 6238 test vectors
g++ -O2 -I lib/SHA1 -I lib/TOTP test/test_vector/vector_test.cpp \
    lib/SHA1/sha1.cpp lib/TOTP/totp.cpp -o /tmp/vtest && /tmp/vtest
```

(Vectors like `T=59 → 287082`, `T=1111111109 → 081804` are in RFC 6238.
Expected results must match *exactly* — that's the proof the crypto is right.)

### 8.3 Hardware-level checks (when the device types `ERR_RTC`)

`ERR_RTC` means *the chip didn't answer on I²C* (or returned nonsense).
Things to check:

1. **Wiring** — SDA→P0, SCL→P2, VCC→5V, GND→GND. Swap no lines.
2. **Pull-ups** — many DS3231 breakouts need 4.7 kΩ on SDA/SCL to VCC.
3. **Battery** — a dead CR2032 can make the chip not start its oscillator.
4. **Address** — the driver hardcodes `0x68` as `DS3231_ADDR`
   (`lib/DS3231/ds3231.cpp`). Some modules ship with an address jumper; if
   you moved it, update the constant.
5. **Re-seed** — re-run the `seed-rtc` env and watch its report: you want
   `WRITE=OK`, `READ=OK`, `DONE`.
6. **I²C bus lock** — if a read was interrupted the chip can hold SCL low;
   power-cycle (unplug USB) to reset.

### 8.4 If the code it types is *wrong* (but the device works)

A 6-digit code appears, yet it's rejected. Checklist:

1. **Clock wrong** → re-run `set_rtc` and double-check
   `TIMEZONE_OFFSET_MINUTES` in `src/set_rtc/main.cpp` (your local UTC
   offset *right now*, DST included, relative to the build machine's clock).
2. **Secret mismatch** → the secret in `TOTP_SECRET_PROGMEM`
   (`src/main.cpp`) must match the account's QR code *exactly* (Base32 is
   case-insensitive, but no typos).
3. **Wrong window** → your phone app and the device must both be within ±30 s
   of true UTC. If the phone and the token disagree but each is internally
   consistent, it's the clock, not the math.
4. **Verify the math** → run the RFC 6238 vector test (§8.2). If it passes,
   the bug is in the clock/secret, not the crypto.

---

## 9. Common Tasks Cheat-Sheet

```bash
pio run -e firmware                     # build main app
pio run -e firmware -t upload           # build + flash (plug in within 5 s!)
pio run -e seed-rtc -t upload           # build + flash the time-setter
pio test -e test                        # host-side unit tests
pio run -t clean                        # full rebuild
```

---

*This guide complements `README.md`, which covers hardware/wiring, the BOM,
and user-facing operation. Source file headers contain the authoritative
design notes for each module.*
