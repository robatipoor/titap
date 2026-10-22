# titap — DigiSpark ATtiny85 TOTP Hardware Token (DS3231 + USB HID)

A **PlatformIO** firmware that turns a DigiSpark (ATtiny85) into a TOTP token:

1. Press the button.
2. It reads UTC from a **DS3231** RTC over I²C.
3. Computes a 6-digit **RFC 6238 TOTP** (HMAC-SHA1, 30-second step).
4. Types the code as a **USB HID keyboard** and presses Enter.

No drivers, no app, no Bluetooth — any OS that accepts a USB keyboard works.

<p align="center">
  <img src="titap.png" alt="titap — DigiSpark ATtiny85 TOTP hardware token" width="380">
</p>

---

## Hardware

| Part | Notes |
|------|-------|
| DigiSpark ATtiny85 (USB) | Needs the micronucleus bootloader. |
| DS3231 RTC module | Tiny I²C breakouts work; SQW pin unused. |
| CR2032 cell | Keeps time while unplugged. |
| Tactile push-button (SPST-NO) | Any momentary switch. |
| 10 kΩ resistor (optional) | Pull-down for noise immunity. |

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

P1 is the only free GPIO (P0/P2 = I²C, P3/P4 = USB, P5 = RESET) and it is
shared with the on-board LED, so the button is wired active-HIGH and there is
**no status LED** — all feedback is typed over USB HID.

---

## Setup

### 1. Install PlatformIO

```bash
uv tool install platformio
```

### 2. Seed the DS3231 with UTC (once)

```bash
pio run -e seed-rtc -t upload
```

Nothing to configure: the build detects your machine's UTC offset from the
system timezone — DST included — and the seeder is re-stamped on every build so
the compiled-in timestamp is the one from *this* build, not a cached earlier
one. Plug the DigiSpark into USB within 5 s when micronucleus asks. The RTC is
set at boot; open a blank text editor first, since the sketch types its report
after you press the button. Success looks like `# WRITE=OK`, `# READ=OK`,
`# DONE`; `# FAIL=1/2/3/4` means parse / write / read-back / RTC-not-responding.
The report echoes what it used — `# C=` the compile time, `# TZ=` the offset in
minutes, `# U=` the UTC it wrote — so a wrong clock is diagnosable from the
typed output alone.

### 3. Set your TOTP secret (once)

The firmware has no Base32 decoder — the key is compiled in as pre-decoded raw
bytes. A pre-build hook turns your secret into those bytes before every compile:

```bash
cp .env.example .env
# edit .env:
#   TITAP_TOTP_SECRET="otpauth://totp/Example:you?secret=JBSWY3DPEHPK3PXP&issuer=Example"
```

A bare Base32 secret or a full `otpauth://` URL both work (only `secret=` is
used). Resolution order is `$TITAP_TOTP_SECRET` → `.env`; there is **no
built-in default**, so `pio run -e firmware` fails until a key is configured,
and an invalid one aborts the build rather than shipping silently. Keys longer
than 64 bytes are rejected. Never commit `.env` — anyone with physical access
to the device can read the key back out.

### 4. Flash the firmware

```bash
pio run -e firmware -t upload
```

---

## Usage

Plug it in, wait ~3 s, focus the TOTP field, press the button — the 6-digit
code is typed, followed by Enter.

| Typed | Meaning |
|-------|---------|
| `123456` + Enter | Success — the current TOTP code. |
| `ERR_RTC` | DS3231 not answering or never seeded — check wiring / re-run `seed-rtc`. |

Tunables in `src/main.cpp`: `PIN_BUTTON` (1), `DEBOUNCE_MS` (50),
`POST_TYPE_COOLDOWN_MS` (1500), `SEND_ENTER_AFTER` (1).

The seeder's `BUILD_MACHINE_UTC_OFFSET_MINUTES` needs no editing — it is
detected from the build machine's system timezone and injected as a `-D`. The
`#define` in `src/set_rtc/main.cpp` is only a fallback for compiling that file
outside PlatformIO. `BUILD_TIME_CORRECTION_SECONDS` (usually 0) is still a
hand-edited constant there, for when the build/upload is consistently late.

---

## Layout

```
titap/
├── platformio.ini                  ← 3 environments: firmware, seed-rtc, test
├── scripts/
│   ├── generate_secret_header.py   ← secret → lib/secret/secret.h (pre-build hook)
│   ├── generate_build_tz.py        ← system timezone → seeder's UTC offset (pre-build hook)
│   └── generate_random_secret.py   ← generate a random Base32 secret
├── src/
│   ├── main.cpp                    ← firmware: button → RTC → TOTP → type
│   └── set_rtc/main.cpp            ← one-time DS3231 time seeder
├── lib/                            ← date_time, ds3231, hid_writer, secret, sha1, totp
└── test/                           ← test_totp, test_secret, test_vector
```

---

## Testing

```bash
pio test -e test
```

Host-side Unity tests for the crypto and the secret-header pipeline
(`test_totp`, `test_secret`). The `test` env compiles its own fixed built-in
test vector, so no `.env` is needed — though it does overwrite the gitignored
`lib/secret/secret.h`, which the next firmware build regenerates from your key.
`test_vector` is a standalone RFC 6238 conformance binary that you compile and
run by hand.

RTC error handling and build-hook regressions run without hardware (requires
Python 3 and `g++`):

```bash
python3 -m unittest discover -s test/host -v
```

---

## Limitations

- **One account** — the secret is compiled in. (Multiple accounts would need
  the DS3231's adjacent AT24C32 EEPROM.)
- **No challenge/response** — a one-way token, not FIDO/U2F.
- **UTC only** — seed the RTC with UTC; there is no on-device timezone handling.
- **No status LED** — P1 is shared with the button; feedback is typed text only.
- **`uint32_t` time** — overflows in 2106.

---

## License

MIT — see source headers.

Deeper design notes, troubleshooting, and the memory budget live in
[DEVELOPER_GUIDE.md](DEVELOPER_GUIDE.md).
