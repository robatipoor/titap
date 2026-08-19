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
├── platformio.ini          ← Build configuration (2 "environments")
├── src/
│   ├── main.cpp            ← Main firmware: button → RTC → TOTP → type
│   └── set_rtc/
│       └── main.cpp        ← One-time helper: seeds the DS3231 with UTC time
└── lib/                    ← Self-contained libraries (one folder each)
    ├── Base32/             ← base32.cpp/h — decodes the secret string
    ├── DS3231/             ← ds3231.cpp/h — I²C driver for the clock chip
    ├── SHA1/               ← sha1.cpp/h  — SHA-1 + HMAC-SHA1 from scratch
    └── TOTP/               ← totp.cpp/h  — RFC 6238 one-time-password math
```

| File | Role in one sentence |
|------|----------------------|
| `src/main.cpp` | The app. Reads time, computes code, types it. |
| `src/set_rtc/main.cpp` | A separate "installer" sketch that writes UTC time to the DS3231 once. |
| `lib/Base32` | Decodes your `JBSWY...` secret string into raw bytes. |
| `lib/DS3231` | Talks to the clock chip over I²C; converts calendar → Unix time. |
| `lib/SHA1` | The crypto. SHA-1 hash + HMAC-SHA1, written to fit in 512 B RAM. |
| `lib/TOTP` | Combines secret + time → 6-digit code, per RFC 6238. |

> `src/set_rtc/` is **not** part of the main app. It's a different program
> that runs once to set the clock, then you flash the real app back over it.
> See §6.

---

## 3. The Startup Sequence (`setup()` in `src/main.cpp`)

Read this in order — it's the whole app's skeleton:

1. **Configure pins.** Button = input with pull-up. The LED is set as an
   output *only if* it doesn't share P1 with the button (it's compiled out
   by default — see the pin map in `src/main.cpp`).
2. **Wait 200 ms** so the host PC enumerates the USB keyboard.
3. **Decode the secret** (`Base32::decode`). If it's malformed → blink
   forever (there is no code to type without a secret).
4. **Start I²C + DS3231.** Not fatal if the chip is missing — you might plug
   it in later; the error is reported per-button-press.
5. **Blink twice** = "I'm ready."

> ⚠️ **There is a compile-time guard at the top of `main.cpp`.** The build
> **refuses to compile** until you replace `TOTP_SECRET_BASE32` with your own
> secret. The default value `JBSWY3DPEHPK3PXP` is a well-known public test
> secret — shipping it would let anyone generate your codes. To get your real
> secret, scan your QR code and copy the `secret=...` value.

---

## 4. The Main Loop (`loop()` in `src/main.cpp`)

`loop()` runs forever. Each pass:

1. **`DigiKeyboard.update()`** — must be called constantly or the host drops
   the USB device after ~500 ms of silence.
2. **Debounced button read** (`buttonHeld()`). The button is *active-low*
   (pressed = reads `LOW`), so it needs debouncing to ignore mechanical
   bounce.
3. **Wait for release.** The code fires on *press-and-release*, so holding
   the button doesn't spam codes.
4. **Read time:** `rtc.getUnixTime()`. `0` means "RTC broken or unseeded" →
   blink 3 long ones and give up.
5. **Compute:** `TOTP::compute(secret, len, unixTime)` → `TOTP::format()`.
6. **Type it** via `DigiKeyboard.print()` (this is the keyboard emulation).
7. Optionally press **Enter** (`SEND_ENTER_AFTER`).
8. **Cooldown** 1.5 s so switch bounce can't double-fire.

### The button debouncer (classic "change + settle" pattern)

```cpp
if (reading != lastReading) { lastChangeMs = now; lastReading = reading; }
if ((now - lastChangeMs) > DEBOUNCE_MS) stableState = reading;
return stableState == LOW;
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

- Every 5 input characters = 8 output bits, so 5 chars → 1 byte.
- Ignores spaces/dashes/`=` padding (so users can paste ugly strings).
- Returns the number of bytes, or `-1` on invalid input or if the output
  buffer would overflow.

### 5.2 `lib/DS3231` — the clock chip driver

The DS3231 stores time in **BCD** format (each digit is 4 bits: `0x37` = 37).
Two helpers convert:

- `bcdToDec(0x37)` → 37
- `decToBcd(37)` → 0x37

Key functions:

| Function | What it does |
|----------|--------------|
| `begin()` | Starts the I²C bus (P0 = SDA, P2 = SCL). |
| `getTime()` | Reads 7 BCD registers over I²C (sec, min, hr, dow, day, mon, yr). |
| `getUnixTime()` | Converts calendar → Unix seconds. Returns `0` if the chip is missing **or** the year is before 2024 (`DS3231_MIN_SANE_YEAR`) — both mean "not usable". |
| `setTime()` | Writes UTC to the chip. Rewrites the seconds register afterwards to avoid a 1-second race at the chip's 1 Hz tick. |

The Unix conversion walks each year 1970→year−1 adding 365/366 days
(`isLeapYear`), then each month, then the days. It's slow and simple —
exactly right for a chip that only needs it once per button press.

> `uint32_t` timestamps overflow in 2106. Nobody here will care.

### 5.3 `lib/SHA1` — the crypto (read this carefully)

**Why it's weird:** ATtiny85 has only **512 bytes of SRAM**. A textbook
SHA-1 keeps an 80-word "message schedule" = 320 bytes. That's more than half
the RAM. So this implementation uses the **16-word sliding window** (64 B).

**Design constraint — "exactly two blocks":** the code is *not* a general
SHA-1 streaming API (no `init/update/final`). It processes messages that fit
in exactly **two 64-byte blocks**. That's always true here because the only
message HMAC hashes is the 8-byte TOTP counter.

The math:

```
HMAC(K, m) = SHA1( (K ⊕ opad) || SHA1( (K ⊕ ipad) || m ) )
```

- `ipad = 0x36`, `opad = 0x5C`.
- Key ≤ 64 bytes is padded into a 64-byte block and XORed in place (the
  buffer is reused: `k_block ⊕ ipad`, hash, then `⊕ ipad ⊕ opad` to get
  `opad` back — clever memory reuse on a 512 B part).
- Guards: `msg_len` is clamped to 55 bytes so the padding never overflows
  its block; the key is documented to always be ≤ 32 bytes (the secret
  buffer), well under the 64-byte limit.

### 5.4 `lib/TOTP` — the 6-digit code (RFC 6238)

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

## 6. `platformio.ini` — Two Programs, One File Tree

PlatformIO lets one project build **multiple environments**. This project has
two programs that share the same `lib/` folder:

| Env | What it builds | When you use it |
|-----|----------------|-----------------|
| `digispark-tiny` | The TOTP app (`src/` minus `set_rtc/`) | All the time. |
| `set_rtc` | Only `src/set_rtc/main.cpp` | Once, to set the clock. |

```ini
[env:digispark-tiny]
build_src_filter = +<*> -<set_rtc/>   # "everything, except set_rtc/"
[env:set_rtc]
build_src_filter = +<set_rtc/>        # "only set_rtc/"
```

`build_src_filter` is just a **source-file filter** — a way to build
different subsets of the same tree.

Common settings every env inherits:

- `board = digispark-tiny`, `framework = arduino`, `platform = atmelavr`.
- `upload_protocol = micronucleus` — DigiSpark's bootloader. **You must plug
  the USB in within ~5 seconds of the uploader asking.**
- `-DUSB_VID/-DUSB_PID` — must match the keyboard library's USB descriptor.
- `-mcall-prologues` — shrinks flash by using call-instruction tricks.
- `board_upload.maximum_size = 6650` — hard flash budget (bootloader eats the
  rest of the 8 KB).

---

## 7. Memory Constraints (Why the Code Looks the Way It Does)

| Resource | Budget | Current usage | Consequence |
|----------|--------|---------------|-------------|
| Flash    | 6650 B | ~6502 B (main) | Almost no room — every addition is a real decision. |
| SRAM     | 512 B  | 173 B static   | ~340 B left for the stack. |

Because of this, the code does things that look odd to a desktop developer:

- **No `printf` / `String`** — both drag in way too much code + RAM. Manual
  digit formatting instead.
- **No dynamic allocation** (`new`/`malloc`) — fixed-size buffers only.
- **Block-at-a-time SHA-1** — no streaming state; 2-block-only messages.
- **Buffer reuse** — the HMAC `k_block` is XORed in place for ipad→opad.
- **`static` locals** — the button debouncer keeps state in `static`
  variables inside the function instead of globals.

Rule of thumb for this project: *if a change adds more than ~100 bytes of
flash or a big stack array, think twice and measure.*

---

## 8. How to Debug

The DigiSpark has **no serial port** by default — that's the #1 shock for
people coming from regular Arduinos. There is no `Serial.print()`. Here is
the debug toolbox, in order of usefulness:

### 8.1 The LED language

> ⚠️ **Disabled by default.** P1 is shared between the LED and the button;
> the button wins, so the on-board LED is off unless you burn the `RSTDISBL`
> fuse and swap `PIN_LED`/`PIN_BUTTON` in `src/main.cpp`. With the LED off,
> the blink calls still run (so timing/loops behave the same) but nothing
> lights — you lose this debug channel, and the main app is silent until it
> either types a code or hangs.

When the LED is enabled, the device communicates through P1:

| Blink pattern | Meaning |
|---------------|---------|
| 2 short blinks at boot | Ready. |
| LED solid while typing | Typing now — don't unplug. |
| 3 long blinks | **DS3231 not responding / unseeded** → check I²C wiring (SDA=P0, SCL=P2, pull-ups), the battery, or re-run `set_rtc`. |
| Fast continuous blinking | Secret decode failed → check `TOTP_SECRET_BASE32` is valid Base32. |
| (set_rtc env) solid ON | Time written successfully. |
| (set_rtc env) fast blink | I²C write failed → wiring again. |

When you change behaviour, add a *new, distinct* blink pattern — it's the
cheapest debug channel you have. If the LED is disabled, use a different
observable (a longer cooldown pause, or typed debug text).

### 8.2 The "compile-time asserts" that act as tests

The secret guard is `static_assert` in `src/main.cpp`. If your build fails
with `static assertion failed: Replace TOTP_SECRET_BASE32...`, the fix is in
the message. When you edit code, the compiler is also your first "test" —
this project treats warnings/errors as blocking.

### 8.3 Host-side unit tests (fast, no hardware)

The crypto is pure C++ with no Arduino dependencies, so it runs on your
desktop via the `native` environment. The tests live under `test/` and are
compiled only with the host toolchain — they are **never linked into the
firmware**, so the DigiSpark flash binary is unaffected by them.

```bash
pio test -e native
```

Two suites run:

- `test_totp` — Unity tests for `TOTP::compute` (RFC 6238 Appendix B vectors,
  RFC 4226 Appendix D counter-0 vector, 30-second window edges, single-byte /
  empty / 64-byte secrets, `uint32_t` boundary timestamps, result range).
- `test_vector` — standalone RFC 6238 conformance check for HMAC-SHA1 + TOTP.

For a quick single-file check without PlatformIO:

```bash
# verify HMAC-SHA1 / TOTP against the official RFC 6238 test vectors
g++ -O2 -I lib/SHA1 -I lib/TOTP test/test_vector/vector_test.cpp \
    lib/SHA1/sha1.cpp lib/TOTP/totp.cpp -o /tmp/vtest && /tmp/vtest
```

(Vectors like `T=59 → 287082`, `T=1111111109 → 081804` are in RFC 6238.
Expected results must match *exactly* — that's the proof the crypto is right.)

### 8.4 simavr — a software-emulated ATtiny85 (full debugger)

PlatformIO supports **simavr**: it emulates the ATtiny85 on your PC so you
can set breakpoints and step through code without hardware.

```bash
pio pkg install --tool simavr        # first time only
pio debug -e digispark-tiny         # launches gdb against the emulator
```

Inside gdb:

```gdb
b setup          # breakpoint at the start
b loop
b TOTP::compute
c                # continue
p g_secretLen    # inspect a variable
```

Caveats: simavr emulates the CPU/RAM, **not** the USB HID or the real I²C
slave — so `DigiKeyboard` calls and the DS3231 are stubbed/mocked. Use it for
logic bugs (debounce state machine, TOTP math), not wiring problems.

### 8.5 Hardware-level checks (when the LED says "RTC error")

The 3-long-blink error means *the chip didn't answer on I²C*. Things to check:

1. **Wiring** — SDA→P0, SCL→P2, VCC→5V, GND→GND. Swap no lines.
2. **Pull-ups** — many DS3231 breakouts need 4.7 kΩ on SDA/SCL to VCC.
3. **Battery** — a dead CR2032 can make the chip not start its oscillator.
4. **Address** — the driver hardcodes `0x68`. Some modules ship with a
   solder blob set to `0x68`; if you moved it, update `DS3231_I2C_ADDR`.
5. **Re-seed** — re-run the `set_rtc` env and watch for the solid-ON LED.
6. **I²C bus lock** — if a read was interrupted the chip can hold SCL low;
   power-cycle (unplug USB) to reset.

### 8.6 If the code it types is *wrong* (but the device works)

The LED shows a happy path, yet the code is rejected. Checklist:

1. **Clock wrong** → re-run `set_rtc` and double-check `TIMEZONE_OFFSET_HOURS`
   (it's your local UTC offset *right now*, DST included).
2. **Secret mismatch** → the secret in `TOTP_SECRET_BASE32` must match the
   account's QR code *exactly* (Base32 is case-insensitive, but no typos).
3. **Wrong window** → your phone app and the device must both be within ±30 s
   of true UTC. If the phone and the token disagree but each is internally
   consistent, it's the clock, not the math.
4. **Verify the math** → run the RFC 6238 vector test (§8.3). If it passes,
   the bug is in the clock/secret, not the crypto.

---

## 9. Common Tasks Cheat-Sheet

```bash
pio run -e digispark-tiny               # build main app
pio run -e digispark-tiny -t upload     # build + flash (plug in within 5 s!)
pio run -e set_rtc -t upload            # build + flash the time-setter
pio run -t clean                        # full rebuild
pio debug -e digispark-tiny             # gdb via simavr emulator
pio pkg install --tool simavr           # install the emulator once
```

---

*This guide complements `README.md`, which covers hardware/wiring, the BOM,
and user-facing operation. Source file headers contain the authoritative
design notes for each module.*