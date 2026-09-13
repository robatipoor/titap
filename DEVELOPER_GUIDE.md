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
├── scripts/
│   ├── generate_secret_header.py   ← Base32 secret → lib/secret/secret.h (pre-build hook)
│   ├── generate_build_tz.py        ← System timezone → seeder's UTC offset (pre-build hook)
│   └── generate_random_secret.py   ← Generate a random Base32 secret
├── .env.example            ← Template for your gitignored .env
├── src/
│   ├── main.cpp            ← Main firmware: button → RTC → TOTP → type
│   └── set_rtc/
│       └── main.cpp        ← One-time helper: seeds the DS3231 with UTC time
├── lib/                    ← Self-contained libraries (one folder each)
│   ├── date_time/          ← date_time.cpp/h  — calendar struct + date parsing
│   ├── ds3231/             ← ds3231.cpp/h     — I²C driver for the clock chip
│   ├── hid_writer/         ← hid_writer.cpp/h — shared USB-HID text printer
│   ├── secret/             ← secret.h         — generated raw key bytes (gitignored)
│   ├── sha1/               ← sha1.cpp/h       — SHA-1 + HMAC-SHA1 from scratch
│   └── totp/               ← totp.cpp/h       — RFC 6238 one-time-password math
└── test/
    ├── test_secret/        ← Unity: hashes the embedded secret (built-in vector)
    ├── test_totp/          ← Unity unit tests for totp_compute (host-side)
    └── test_vector/        ← Standalone RFC 6238 conformance check
```

| File | Role in one sentence |
|------|----------------------|
| `scripts/generate_secret_header.py` | The one place a human-readable secret becomes raw bytes. Validates Base32, renders the header. Runs as the PlatformIO `pre:` hook (env var → `.env`, no built-in fallback for firmware; the `test` env uses its own internal vector). |
| `scripts/generate_build_tz.py` | `seed-rtc` only. Reads the build machine's UTC offset from the system timezone (DST-aware) and injects it as `-DBUILD_MACHINE_UTC_OFFSET_MINUTES`, plus a `-DBUILD_STAMP` that changes every build so the seeder recompiles and `__DATE__`/`__TIME__` stay fresh. See §6. |
| `src/main.cpp` | The app. Reads time, computes code, types it. |
| `src/set_rtc/main.cpp` | A separate "installer" sketch that writes UTC time to the DS3231 once. |
| `lib/secret` | Your key as a `TOTP_SECRET_RAW[]` byte array (PROGMEM on AVR). Generated each build — never hand-edited, never committed. |
| `lib/date_time` | The `rtc_date_time_t` calendar struct plus date/clock parsing and UTC conversion. |
| `lib/ds3231` | Talks to the clock chip over I²C; converts calendar → Unix time. |
| `lib/hid_writer` | Types text over USB HID; the only file allowed to include `DigiKeyboard.h`. |
| `lib/sha1` | The crypto. SHA-1 hash + HMAC-SHA1, written to fit in 512 B RAM. |
| `lib/totp` | Combines secret + time → 6-digit code, per RFC 6238. |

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
   HID state (`hid_writer_init()`).
3. **Load the secret** — `memcpy_P(g_totp_secret, TOTP_SECRET_RAW,
   TOTP_SECRET_LEN)` copies the raw key bytes from Flash (PROGMEM in
   `lib/secret/secret.h`) into a RAM buffer sized from the same header.
   There is **no runtime decode and no `ERR_SECRET` path** — a malformed
   secret can't exist on the device, because `generate_secret_header.py` already
   validated it when it generated the header.
4. **Start I²C + DS3231.** Not fatal at boot if the chip is missing — you
   might plug it in later; the error is reported per-button-press.

> ⚠️ `lib/secret/secret.h` is a **generated, gitignored** build artifact. The
> firmware env has **no fallback secret**: with nothing configured the pre-build
> hook prints a warning and generates no header (removing any stale one), so the
> firmware simply cannot compile until you set your own account's secret in
> `.env` or `$TITAP_TOTP_SECRET` (see README §2). The `test` env is unaffected —
> it always compiles its own built-in test vector.

---

## 4. The Main Loop (`loop()` in `src/main.cpp`)

`loop()` runs forever. Each pass:

1. **`hid_writer_update()`** — must be called constantly or the host drops
   the USB device after ~500 ms of silence.
2. **Debounced button read** (`button_held()`). The button is *active-HIGH*
   (pressed = reads `HIGH`), so it needs debouncing to ignore mechanical
   bounce.
3. **Wait for release.** The code fires on *press-and-release*, so holding
   the button doesn't spam codes.
4. **Read time:** `ds3231_get_unix_time()`. `0` means "RTC broken or unseeded" →
   type `ERR_RTC`, pause, give up until the next press.
5. **Compute:** with interrupts disabled, `totp_compute(secret, len, unix_time)`
   → `totp_format()` into a global 7-byte buffer.
6. **Type it** via `hid_writer_print_str()` (this is the keyboard emulation).
7. Optionally press **Enter** (HID keycode `0x28`, gated by `SEND_ENTER_AFTER`).
8. **Cooldown** 1.5 s so switch bounce can't double-fire.

### The button debouncer (classic "change + settle" pattern)

```cpp
if (reading != last_reading) { last_change_ms = now; last_reading = reading; }
if ((now - last_change_ms) > DEBOUNCE_MS) stable_state = reading;
return stable_state == HIGH;
```

Ignore the current reading until it has *stayed the same* for 50 ms. This is
the textbook Arduino debounce — remember it, you'll see it everywhere.

---

## 5. Deep Dive: Each Library

### 5.1 `lib/secret` — the generated key header

There is **no Base32 decoder in the firmware**. Your secret is given to you as
a **Base32** string (that's what the QR code's `secret=` value is), but turning
it into raw bytes happens on your desktop in `generate_secret_header.py` — and the
PlatformIO build runs it for you, **before every compile**, by registering the
same file as a pre-build hook (`extra_scripts = pre:scripts/generate_secret_header.py`):

```
"JBSWY3DPEHPK3PXP"  ── generate_secret_header.py (invoked by the pre-build hook) ──▶  lib/secret/secret.h
```

The hook resolves the secret (highest precedence first) — **per env**:

1. `$TITAP_TOTP_SECRET` environment variable,
2. `TITAP_TOTP_SECRET=` in the gitignored project `.env`,
3. *(firmware only)* nothing → the hook warns to stderr and generates **no**
   header (deleting any stale one), so the firmware cannot compile/flash until
   a real secret is configured. There is deliberately **no built-in default**:
   a public key must never silently end up flashed to a device.

The `test` env is different: it is deliberately **always** pinned to a built-in
test vector (`TEST_VECTOR_SECRET` in `generate_secret_header.py`) and never reads
`.env`/`$TITAP_TOTP_SECRET`, so `test_secret`'s hard-coded reference codes
never break and `pio test` needs zero configuration.

`secret.h` is plain C that the firmware `#include`s:

```c
static const uint8_t TOTP_SECRET_RAW[] TOTP_SECRET_PROGMEM = { 0xCE, 0x1A, ... };
#define TOTP_SECRET_LEN 16
```

`TOTP_SECRET_PROGMEM` is a small wrapper around `PROGMEM` that the header
itself defines: it expands to `PROGMEM` on AVR and to nothing on the host
(see the "dual-safe" note below).

- `generate_secret_header.py` strips spaces/dashes/underscores/`=` padding,
  accepts lowercase, and rejects characters outside the Base32 alphabet with
  typo hints (`0→O`, `1→I`, `8→B/H`). (A lowercase `l` is simply upper-cased
  to the valid letter `L` — it can't be told apart from an intended `L`.)
- Secrets that decode to more than **64 bytes** are rejected: `sha1_hmac`
  (sha1.cpp) only supports keys up to one SHA-1 block and would silently
  truncate a longer one.
- It round-trip re-encodes the decoded bytes against your input before
  writing anything, so a transcription error can't be flashed silently. An
  invalid configured secret **aborts the build** (there is no fallback to
  quietly swallow it).
- The header is written only when its content actually changed, so an
  unchanged secret doesn't touch mtimes and nothing unnecessary recompiles.
- The header is **AVR/host dual-safe**: `PROGMEM` on AVR (keeps the key out
  of the 512 B SRAM), plain RAM on the host so native tests can hash the real
  bytes. PlatformIO puts every `lib/` subfolder on the include path and
  headers resolve by **filename**, so `#include "secret.h"` finds it no matter
  what the folder is called — the `secret/` directory name is cosmetic.
- Because the header lives under `lib/`, the test env can `#include "secret.h"`
  too — `test_secret` (§8.2) hashes those exact bytes against reference codes
  and fails on the host if the decode/generation pipeline ever misbehaves.
  It is gitignored and regenerated on every build, so it is never stale.

### 5.2 `lib/ds3231` — the clock chip driver

The DS3231 stores time in **BCD** format (each digit is 4 bits: `0x37` = 37).
Two helpers convert:

- `bcd_to_dec(0x37)` → 37
- `dec_to_bcd(37)` → 0x37

Key functions:

| Function | What it does |
|----------|--------------|
| `ds3231_begin()` | Starts the I²C bus (P0 = SDA, P2 = SCL) and snapshots the status register; returns `false` if the chip doesn't ACK. **Read-only on purpose** — it never writes a register. |
| `ds3231_get_time()` | Reads 7 BCD registers over I²C (sec, min, hr, dow, day, mon, yr) into an `rtc_date_time_t`. Returns `false` if the chip doesn't ACK. |
| `ds3231_get_unix_time()` | Calls `ds3231_get_time()`, sanity-checks the fields (month 1–12, day 1–31, h<24, m<59, s<59), then converts calendar → Unix seconds. Returns `0` when the RTC is unusable: I²C failure, garbage data, **or** OSF set. Callers can read `0` as "no time" without second-guessing it. |
| `ds3231_set_time()` | Writes UTC to the chip in one burst starting at the seconds register. Returns `true` only if the bus ACKs. |
| `ds3231_commit_time()` | *Seeder only.* Declares a freshly written time real: clears EOSC (keep running from the backup cell when VCC is removed) and clears OSF. Both are read-modify-writes, so the alarm and 32 kHz bits survive. Call it **only after** `ds3231_set_time()` has returned `true` — and never after a write that failed. |

**Why OSF is the firmware's business but not its to-do list.** The chip sets OSF
whenever its oscillator has stopped — i.e. the time is not trustworthy. That is
the only dependable "never seeded" signal here: an unseeded DS3231 often reads
back as a well-formed `2000-01-01 00:00:00`, which passes every field check in
`ds3231_get_time()` and would otherwise yield a confident TOTP for the year 2000.
So `ds3231_begin()` only *reads* OSF and `ds3231_get_unix_time()` reports `0`
while it is set, which the firmware types as `ERR_RTC`. Clearing OSF is a
statement that the stored time is real, which only the time-setter is in a
position to make — and only after a successful `ds3231_set_time()`. Clearing it
in `ds3231_begin()`, as an earlier version did, meant a failed seed still looked
like a good clock.

The Unix conversion starts from a fixed constant (10957 days from
1970-01-01 to 2000-01-01), walks each year adding 365/366 days
(`is_leap_year`), adds the precomputed days-before-month table plus a leap-day
fix, then scales to seconds. Simple and slow — exactly right for a chip
that only needs it once per button press.

> `uint32_t` timestamps overflow in 2106. Nobody here will care.

### 5.3 `lib/hid_writer` — the shared text printer

Every typed character goes through here. It wraps DigiKeyboard with:

- `hid_writer_print_char` / `_print_pgm` / `_print_str` / `_print_num` /
  `_print_date_time` — small printing primitives; `hid_writer_print_pgm`
  streams strings straight out of Flash.
- `hid_writer_update()` / `hid_writer_delay()` — pass-throughs that keep the
  USB connection alive while waiting (never use bare `delay()`).
- `DBG_PGM("text")` / `DBG_NUM(x)` macros used by both sketches.

Only `hid_writer.cpp` includes `DigiKeyboard.h` — its symbols are
header-defined and cannot be duplicated, so nothing else may include it.
Per-character pacing comes from `DBG_CHAR_DELAY_MS` (default 5 ms).

### 5.4 `lib/sha1` — the crypto (read this carefully)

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
  firmware passes the key pre-decoded from `lib/secret/secret.h`, so
  `key_len` is always ≤ 20 < 64).

### 5.5 `lib/totp` — the 6-digit code (RFC 6238)

```
T  = floor(unix_time / 30)             ← the "30-second window" number
counter = T as 8-byte big-endian
mac = HMAC-SHA1(secret, counter)
offset = mac[19] & 0x0F                 ← dynamic truncation
bin = 4 bytes at mac[offset..], top bit masked off
code = bin mod 1,000,000               ← last 6 digits
```

- `totp_format()` zero-pads to always 6 digits (`1234` → `"001234"`) using
  manual division, because `printf` is too heavy for this chip.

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
extra_scripts = pre:scripts/generate_secret_header.py
[env:seed-rtc]
extends = avr_common
build_src_filter = +<set_rtc/>        # "only set_rtc/"
extra_scripts = pre:scripts/generate_build_tz.py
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

### `extra_scripts` — code that runs before the compile

Both `pre:` hooks are ordinary Python files; PlatformIO runs them at the start
of the build with SCons' `env` in scope. That is what lets the build depend on
things a C++ compiler cannot see:

- **`generate_secret_header.py`** turns Base32 text from `.env` /
  `$TITAP_TOTP_SECRET` into `lib/secret/secret.h`. Doing it at build time means
  the secret lives in exactly one human-editable place and never in git. See §5.1.
- **`generate_build_tz.py`** solves the two problems in the seeder's timestamp,
  and both are worth knowing about because both are silent:

  **1. Which offset?** `__DATE__`/`__TIME__` are the *compiler's local time*, so
  the seeder has to subtract the build machine's UTC offset to get UTC.
  `time.timezone` would be the naive source and it is **standard time** — a July
  build in New York would get −300 (EST) instead of −240 (EDT), putting the RTC
  an hour out and making every generated code fail while the device looks
  perfectly healthy. The hook instead uses
  `datetime.now().astimezone().utcoffset()`, which is the offset actually in
  effect, and so agrees with `__TIME__` by construction. Half-hour zones
  (Tehran +03:30, India +05:30) fall out correctly.

  **2. Is the timestamp fresh?** SCons decides what to rebuild from file
  *content*. `__DATE__`/`__TIME__` are macro expansions, so SCons cannot see
  that they depend on the clock — it will happily reuse an object file whose
  baked-in time is days old, and the RTC gets seeded with the time of the
  previous *compile*. The fix is `-DBUILD_STAMP=<epoch>`, which differs on every
  build; changing a define changes the compile command line, and that does force
  the recompile. The cost is that an env-wide define invalidates every object in
  that env, so `seed-rtc` fully rebuilds (~0.5 s) each time — paid only by the
  one-shot seeder, never by the firmware.

  A `-D` is also the only mechanism that works here: `env.AddBuildMiddleware`,
  the obvious tidier alternative, does not put its values on the compile command
  line at all and fails *silently* — the seeder would quietly fall back to the
  hardcoded offset in `main.cpp` and seed the RTC wrong for every timezone but
  that one.

---

## 7. Memory Constraints (Why the Code Looks the Way It Does)

Measured with `pio run`'s size checker:

| Resource | Budget | Firmware env | Seed-RTC env | Consequence |
|----------|--------|--------------|--------------|-------------|
| Flash    | 6650 B | 6058 B (91%) | 6030 B (91%) | Almost no room — every addition is a real decision. |
| Static SRAM (.data+.bss) | 512 B | 397 B (78%) | 230 B (45%) | ~115 B left for stack + ISR frames on the main app. |

> Sizes move in steps that don't track the edit that caused them. Making
> `begin()` read-only (§5.2) *removed* I²C writes yet grew the firmware by
> ~100 B and the seeder by ~650 B: with `-flto`, that change flipped inlining
> and `.constprop` clone decisions across the whole image, so the same driver
> code ended up emitted differently. The same lever works backwards: passing
> `rtc_date_time_t` by reference instead of six scalars *shrank* the seeder by
> 430 B, because the AVR ABI spills the 5th+ arguments of a seven-parameter
> call to the stack. If you need bytes back, reach for algorithm-level cuts
> (or `-fno-lto`), not micro-tweaks — `always_inline` on the I²C helpers made
> it *worse* here, by 16 B.

Because of this, the code does things that look odd to a desktop developer:

- **No `printf` / `String`** — both drag in way too much code + RAM. Manual
  digit formatting instead.
- **No dynamic allocation** (`new`/`malloc`) — fixed-size buffers only.
- **Strings live in Flash** — `PROGMEM` + `pgm_read_byte` everywhere
  (the key in `lib/secret/secret.h`, error strings, labels).
- **Block-at-a-time SHA-1** — no streaming state; 2-block-only messages.
- **Buffer reuse** — the HMAC `k_block` is XORed in place for ipad→opad.
- **Static work buffers** — SHA-1 schedule/context and HMAC buffers are
  `static`, not stack arrays, so peak stack stays shallow.
- **Interrupts off during HMAC** — the USB ISR can't be allowed to nest on
  top of the deepest call chain when free headroom is ~117 B.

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
| `ERR_RTC` (once per button press) | main app `loop()` | DS3231 didn't answer, returned garbage, or reports a stopped oscillator (never seeded / dead backup cell) → see §8.3. |
| `# SET_RTC`, `# BTN=P1->VCC` | seed-rtc banner | Report start; expected wiring reminder. |
| `# ERR PARSE` | seed-rtc | `__DATE__`/`__TIME__` couldn't be parsed (should never happen). |
| `# C=<local>` / `# U=<UTC>` | seed-rtc | Compile timestamp and its UTC conversion. |
| `# TZ=210` / `# EX=0` | seed-rtc | The offset minutes and extra seconds applied. |
| `# PREP=1` | seed-rtc | DS3231 answered on I²C (`0` = no chip on the bus). |
| `# WRITE=OK` / `# WRITE=ERR` | seed-rtc | Register write ACKed or not. |
| `# READ=OK` + `# R=<time>` / `# READ=ERR` | seed-rtc | Read-back verification result. |
| `# FAIL=1/2/3/4` | seed-rtc | 1 = parse error, 2 = write failed, 3 = read-back failed, 4 = RTC did not respond on I²C. |
| `# DONE` | seed-rtc | Everything OK. |

Note the seed-rtc flow: the RTC is written *immediately at boot*; the sketch
then initializes USB and waits **forever for a P1 button press** before
typing anything — so you can take your time focusing the editor, then press
the button to get the report. Because the button is also used here, seed-rtc
shares the same active-HIGH wiring as the main app. Every line starts with
`#` so you can tell seed-rtc output from the main app's codes.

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

`pio test` runs these Unity suites:

- `test_totp` — Unity tests for `totp_compute` (RFC 6238 Appendix B vectors,
  RFC 4226 Appendix D counter-0 vector, 30-second window edges, single-byte /
  empty / 64-byte secrets, `uint32_t` boundary timestamps, result range).
- `test_secret` — hashes the *actual* embedded bytes from
  `lib/secret/secret.h` (via `TOTP_SECRET_RAW`/`TOTP_SECRET_LEN`) against
  reference codes computed independently. It's the guard on the
  `generate_secret_header.py` → `secret.h` workflow: a mis-typed secret or a botched
  header regeneration fails here on the host, before anything is flashed.
  Because the `test` env is pinned to the built-in test vector, these
  reference codes stay valid no matter what your `.env` holds.

`test_vector` is a third check but it is **not** a Unity suite: it has its own
`main()`, so `pio test` skips it (the two suites above are what actually
run). Compile and run it directly with the command below whenever you change
the crypto.

For a quick single-file check without PlatformIO:

```bash
# verify HMAC-SHA1 / TOTP against the official RFC 6238 test vectors
g++ -O2 -I lib/sha1 -I lib/totp test/test_vector/vector_test.cpp \
    lib/sha1/sha1.cpp lib/totp/totp.cpp -o /tmp/vtest && /tmp/vtest
```

(Vectors like `T=59 → 287082`, `T=1111111109 → 081804` are in RFC 6238.
Expected results must match *exactly* — that's the proof the crypto is right.)

### 8.3 Hardware-level checks (when the device types `ERR_RTC`)

`ERR_RTC` means *the chip didn't answer on I²C*, *returned nonsense*, or *is
holding a time it cannot vouch for* (its Oscillator Stop Flag is set — see
§5.2). Things to check:

1. **Wiring** — SDA→P0, SCL→P2, VCC→5V, GND→GND. Swap no lines.
2. **Pull-ups** — many DS3231 breakouts need 4.7 kΩ on SDA/SCL to VCC.
3. **Battery** — a dead CR2032 can make the chip not start its oscillator. The
   chip then keeps OSF set, so the firmware reports `ERR_RTC` rather than
   typing codes derived from a stale date: fit a fresh cell and re-seed.
4. **Address** — the driver hardcodes `0x68` as `DS3231_ADDR`
   (`lib/ds3231/ds3231.cpp`). Some modules ship with an address jumper; if
   you moved it, update the constant.
5. **Re-seed** — re-run the `seed-rtc` env, press P1, and watch its report:
   you want `# WRITE=OK`, `# READ=OK`, `# DONE`.
6. **I²C bus lock** — if a read was interrupted the chip can hold SCL low;
   power-cycle (unplug USB) to reset.

### 8.4 If the code it types is *wrong* (but the device works)

A 6-digit code appears, yet it's rejected. Checklist:

1. **Clock wrong** → re-run `set_rtc` and compare the report it types against
   the values it should have used. `# C=` is the compile time as the compiler
   saw it (your local time) and `# TZ=` is the offset in minutes the build
   injected; `# U=` is `# C=` minus `# TZ=`, and that is what went into the chip.
   If `# TZ=` is not your actual current offset, the build machine's timezone is
   misconfigured — the hook read it correctly (§6), so fix the host, don't edit
   the source. If `# C=` is not the time of *this* build, the file was not
   recompiled — a clean `pio run -e seed-rtc -t upload` re-stamps it. Usually
   the real cause is simpler: `# U=` is right but the RTC has drifted since it
   was seeded, which is what the CR2032 is for.
2. **Secret mismatch** → the bytes in `lib/secret/secret.h` come from
   whatever is in `.env` / `$TITAP_TOTP_SECRET`. If the firmware built at all,
   a secret was configured (there is no fallback). Re-check the value against
   the account's QR code *exactly* (Base32 is case-insensitive, but no typos),
   then rebuild. `test_secret` (§8.2) confirms the header bytes hash to valid
   codes, but it can only verify the secret you configured — not that it's
   *your* secret.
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
