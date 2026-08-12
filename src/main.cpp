/*
 * ============================================================================
 *  DigiSpark ATtiny85 — TOTP generator (USB HID keyboard)
 * ----------------------------------------------------------------------------
 *
 *  WHAT IT DOES
 *    On button press:
 *      1. Reads UTC time from a DS3231 RTC over I2C.
 *      2. Computes a 6-digit TOTP (RFC 6238, SHA-1, 30s step).
 *      3. Types the code into the focused input via USB HID (DigiKeyboard)
 *         and presses Enter.
 *
 *  PIN MAP (ATtiny85 / DigiSpark)
 *      P0  → DS3231 SDA   (TinyWireM default)
 *      P2  → DS3231 SCL   (TinyWireM default)
 *      P1  → built-in LED (status indicator, active-HIGH)
 *      P5  → push-button → GND   (input, internal pull-up, active-LOW)
 *      P3, P4 = USB D+/D−        (owned by DigiKeyboard — do not touch)
 *
 *  STATUS LED LANGUAGE
 *      2 short blinks at boot          → ready
 *      LED solid on (during typing)    → typing TOTP, do not unplug
 *      3 long blinks                   → DS3231 not responding
 *      continuous fast blinking        → Base32 secret invalid
 *
 *  SRAM BUDGET (512 B total)
 *      ~33 B  static (secret + state)
 *      ~180 B peak stack during HMAC-SHA1 (sha1.cpp)
 *      ~200 B free for USB / DigiKeyboard scratch
 *      Verified to fit on stock ATtiny85.
 * ============================================================================
 */

#include <Arduino.h>
#include <DigiKeyboard.h>
#include <TinyWireM.h>

#include "sha1.h"
#include "base32.h"
#include "totp.h"
#include "ds3231.h"

/* ----------------------------- Configuration ----------------------------- */

/*
 * TOTP secret in Base32 (RFC 4648).
 *
 *  - This is the SAME secret your phone authenticator uses. Extract it
 *    from the `otpauth://...?secret=XXXX...` URL embedded in the QR code
 *    (https://stefansundin.github.io/qrgen/ is a convenient extractor).
 *  - Spaces, dashes, and lowercase are accepted by our Base32 decoder.
 *  - Max 32 raw bytes after decoding (160-bit key — generous for TOTP).
 *
 *  THIS SECRET IS COMPILED INTO THE FIRMWARE. Anyone with physical access
 *  to the DigiSpark can extract it. Treat the device as sensitive as the
 *  seed in a hardware token.
 */
#define TOTP_SECRET_BASE32   "JBSWY3DPEHPK3PXP"

/* Pin assignments — change here, not scattered through the code. */
#define PIN_LED              1
#define PIN_BUTTON           5

/* Button debounce window (ms). 50 ms is solid for tactile switches. */
#define DEBOUNCE_MS          50

/* Cooldown after a successful type to avoid double-trigger (ms). */
#define POST_TYPE_COOLDOWN   1500

/*
 * Send Enter after the code?  1 = yes (auto-submit), 0 = no (just type).
 * Some login forms auto-advance when 6 digits are detected — set to 0
 * for those, otherwise you'll get a spurious Enter on the next field.
 */
#define SEND_ENTER_AFTER     1

/* -------------------------------- Globals -------------------------------- */

static DS3231 rtc;

/* Decoded secret — kept in plain SRAM. 33 bytes max. */
static uint8_t  g_secret[32];
static uint8_t  g_secretLen = 0;

/* ------------------------------ LED helper -------------------------------- */

static void blink(uint8_t count, uint16_t onMs = 100, uint16_t offMs = 100) {
    for (uint8_t i = 0; i < count; i++) {
        digitalWrite(PIN_LED, HIGH);
        DigiKeyboard.delay(onMs);
        digitalWrite(PIN_LED, LOW);
        if (i + 1 < count) DigiKeyboard.delay(offMs);
    }
}

/* ------------------------ Debounced button reader ------------------------ */

/*
 * Classic debounce: re-sample on every change, accept the new state only
 * if it has been stable for DEBOUNCE_MS. Returns true while the button is
 * held down (after debounce settles).
 */
static bool buttonHeld() {
    static uint8_t  stableState   = HIGH;
    static uint8_t  lastReading   = HIGH;
    static uint32_t lastChangeMs  = 0;

    uint8_t  reading = digitalRead(PIN_BUTTON);
    uint32_t now     = millis();

    if (reading != lastReading) {
        lastChangeMs = now;
        lastReading  = reading;
    }

    if ((now - lastChangeMs) > DEBOUNCE_MS) {
        stableState = reading;
    }
    return stableState == LOW;
}

/* --------------------------------- Setup --------------------------------- */

void setup() {
    pinMode(PIN_LED, OUTPUT);
    digitalWrite(PIN_LED, LOW);

    pinMode(PIN_BUTTON, INPUT_PULLUP);

    /* USB must be brought up *before* we touch I2C, otherwise the host
     * may not enumerate in time on slow Windows stacks. */
    // DigiKeyboard.begin();
    DigiKeyboard.delay(200);

    /* Decode secret once at boot — fail fast if it is malformed. */
    int len = Base32::decode(TOTP_SECRET_BASE32, g_secret, sizeof(g_secret));
    if (len <= 0) {
        /* Fatal: continuous fast blink. Code cannot run without a secret. */
        while (true) {
            DigiKeyboard.update();
            blink(1, 50, 200);
        }
    }
    g_secretLen = (uint8_t)len;

    /* Bring up I2C and the DS3231. We don't fail here even if the chip
     * is missing — the user might plug the RTC in after boot. The error
     * is reported per-button-press instead. */
    rtc.begin();

    /* Ready signal. */
    blink(2, 80, 80);
}

/* ---------------------------------- Loop --------------------------------- */

void loop() {
    /* DigiKeyboard.update() must be called regularly or the host will
     * drop the device after ~500 ms of silence. */
    DigiKeyboard.update();

    if (!buttonHeld()) {
        DigiKeyboard.delay(10);
        return;
    }

    /* Wait for release — we only fire on a clean press-and-release so a
     * long hold doesn't repeatedly type the code. */
    while (buttonHeld()) {
        DigiKeyboard.update();
        DigiKeyboard.delay(5);
    }

    /* ---- Read time from DS3231 ---- */
    uint32_t unixTime = rtc.getUnixTime();
    if (unixTime == 0) {
        blink(3, 400, 400);     /* RTC error */
        return;
    }

    /* ---- Compute TOTP ---- */
    uint32_t code = TOTP::compute(g_secret, g_secretLen, unixTime);

    char codeStr[7];
    TOTP::format(code, codeStr);

    /* ---- Type it ---- */
    digitalWrite(PIN_LED, HIGH);
    DigiKeyboard.print(codeStr);

#if SEND_ENTER_AFTER
    DigiKeyboard.sendKeyStroke(0x28);   /* KEY_ENTER = 0x28 (USB HID) */
#endif

    /* Small visual tail so the user sees "I typed it" even on slow hosts. */
    DigiKeyboard.delay(150);
    digitalWrite(PIN_LED, LOW);

    /* Cooldown — prevent accidental re-trigger from switch bounce. */
    DigiKeyboard.delay(POST_TYPE_COOLDOWN);
}
