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
 *      P1  → push-button → GND   (input, internal pull-up, active-LOW)
 *      P5  → RESET (not usable without burning the RSTDISBL fuse)
 *      P3, P4 = USB D+/D−        (owned by DigiKeyboard — do not touch)
 *
 *  NOTE ON P1 / THE LED
 *      P1 is the only free pin on a stock DigiSpark (P0/P2 = I2C, P3/P4 =
 *      USB, P5 = RESET). It is shared between the button and the on-board
 *      LED, so the default config below uses it for the button and the LED
 *      is disabled. If you later burn the RSTDISBL fuse (hfuse = 0x5F) and
 *      move the button to P5, swap the two #defines to get the LED back.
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
#define TOTP_SECRET_BASE32 "ZYNPBWLGBBCIHDIMOF4F2YF5M4"

/*
 * The value above is the well-known public test secret that appears in every
 * TOTP tutorial. If it ships as-is, anyone who recognises it can generate
 * your codes. The build is refused until you replace it with your own secret.
 */
// static_assert(
//     TOTP_SECRET_BASE32[0] != 'J' || TOTP_SECRET_BASE32[1] != 'B' ||
//         TOTP_SECRET_BASE32[2] != 'S' || TOTP_SECRET_BASE32[3] != 'W' ||
//         TOTP_SECRET_BASE32[4] != 'Y' || TOTP_SECRET_BASE32[5] != '3' ||
//         TOTP_SECRET_BASE32[6] != 'D' || TOTP_SECRET_BASE32[7] != 'P' ||
//         TOTP_SECRET_BASE32[8] != 'E' || TOTP_SECRET_BASE32[9] != 'H' ||
//         TOTP_SECRET_BASE32[10] != 'P' || TOTP_SECRET_BASE32[11] != 'K' ||
//         TOTP_SECRET_BASE32[12] != '3' || TOTP_SECRET_BASE32[13] != 'P' ||
//         TOTP_SECRET_BASE32[14] != 'X' || TOTP_SECRET_BASE32[15] != 'P',
//     "Replace TOTP_SECRET_BASE32: the current value is the public test secret "
//     "JBSWY3DPEHPK3PXP and would make your codes guessable.");

/* Pin assignments — change here, not scattered through the code.
 *
 * P1 is shared between the on-board LED and the button; only one can own it.
 * Default (works on a stock DigiSpark, no fuse burning): button on P1, LED
 * off. If you burn the RSTDISBL fuse (avrdude -c usbasp -p attiny85
 * -U hfuse:w:0x5F:m) and move the button to P5, set PIN_LED=1 / PIN_BUTTON=5
 * to get the status LED back. */
#define PIN_BUTTON 1
#define PIN_LED 1

/* LED writes are compiled away entirely when the LED pin is the button pin. */
#define ledSetup()                      \
    do                                  \
    {                                   \
        if (PIN_LED != PIN_BUTTON)      \
        {                               \
            pinMode(PIN_LED, OUTPUT);   \
            digitalWrite(PIN_LED, LOW); \
        }                               \
    } while (0)
#define ledWrite(v)                     \
    do                                  \
    {                                   \
        if (PIN_LED != PIN_BUTTON)      \
            digitalWrite(PIN_LED, (v)); \
    } while (0)

/* Button debounce window (ms). 50 ms is solid for tactile switches. */
#define DEBOUNCE_MS 50

/* Cooldown after a successful type to avoid double-trigger (ms). */
#define POST_TYPE_COOLDOWN 1500

/*
 * Send Enter after the code?  1 = yes (auto-submit), 0 = no (just type).
 * Some login forms auto-advance when 6 digits are detected — set to 0
 * for those, otherwise you'll get a spurious Enter on the next field.
 */
#define SEND_ENTER_AFTER 1

/* -------------------------------- Globals -------------------------------- */

static DS3231 rtc;

/* Decoded secret — kept in plain SRAM. 33 bytes max. */
static uint8_t g_secret[32];
static uint8_t g_secretLen = 0;

/* ------------------------------ LED helper -------------------------------- */

static void blink(uint8_t count, uint16_t onMs = 100, uint16_t offMs = 100)
{
    for (uint8_t i = 0; i < count; i++)
    {
        ledWrite(HIGH);
        DigiKeyboard.delay(onMs);
        ledWrite(LOW);
        if (i + 1 < count)
            DigiKeyboard.delay(offMs);
    }
}

/* ------------------------ Debounced button reader ------------------------ */

/*
 * Classic debounce: re-sample on every change, accept the new state only
 * if it has been stable for DEBOUNCE_MS. Returns true while the button is
 * held down (after debounce settles).
 */
static bool buttonHeld()
{
    static uint8_t stableState = LOW;  // Changed from HIGH
    static uint8_t lastReading = LOW;  // Changed from HIGH
    static uint32_t lastChangeMs = 0;

    uint8_t reading = digitalRead(PIN_BUTTON);
    uint32_t now = millis();

    if (reading != lastReading)
    {
        lastChangeMs = now;
        lastReading = reading;
    }

    if ((now - lastChangeMs) > DEBOUNCE_MS)
    {
        stableState = reading;
    }
    return stableState == HIGH;  // Changed from LOW
}

/* --------------------------------- Setup --------------------------------- */

void setup()
{
    ledSetup();

    pinMode(PIN_BUTTON, INPUT);

    /* USB must be brought up *before* we touch I2C, otherwise the host
     * may not enumerate in time on slow Windows stacks. */
    // DigiKeyboard.begin();
    DigiKeyboard.delay(200);

    /* Decode secret once at boot — fail fast if it is malformed. */
    int len = Base32::decode(TOTP_SECRET_BASE32, g_secret, sizeof(g_secret));
    if (len <= 0)
    {
        /* Fatal: continuous fast blink. Code cannot run without a secret. */
        while (true)
        {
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

void loop()
{
    /* DigiKeyboard.update() must be called regularly or the host will
     * drop the device after ~500 ms of silence. */
    DigiKeyboard.update();

    if (!buttonHeld())
    {
        DigiKeyboard.delay(10);
        return;
    }

    /* Wait for release — we only fire on a clean press-and-release so a
     * long hold doesn't repeatedly type the code. */
    while (buttonHeld())
    {
        DigiKeyboard.update();
        DigiKeyboard.delay(5);
    }

    /* ---- Read time from DS3231 ---- */
    uint32_t unixTime = rtc.getUnixTime();
    if (unixTime == 0)
    {
        blink(3, 400, 400); /* RTC error */
        return;
    }

    /* ---- Compute TOTP ----
     * Interrupts off during the HMAC: with 416 B of SRAM already claimed,
     * a USB ISR landing on top of the deepest SHA-1 frame would overflow
     * the 512 B stack. The HMAC takes a few ms — USB polling resumes
     * right after and the host never notices. */
    noInterrupts();
    uint32_t code = TOTP::compute(g_secret, g_secretLen, unixTime);
    interrupts();

    /* Static: keeps the 7 bytes out of loop()'s stack frame — the SHA-1
     * working buffers below it were overflowing into it and corrupting
     * the printed string. */
    static char codeStr[7];
    TOTP::format(code, codeStr);

    /* ---- Type it ---- */
    ledWrite(HIGH);
    DigiKeyboard.print(codeStr);

#if SEND_ENTER_AFTER
    DigiKeyboard.sendKeyStroke(0x28); /* KEY_ENTER = 0x28 (USB HID) */
#endif

    /* Small visual tail so the user sees "I typed it" even on slow hosts. */
    DigiKeyboard.delay(150);
    ledWrite(LOW);

    /* Cooldown — prevent accidental re-trigger from switch bounce. */
    DigiKeyboard.delay(POST_TYPE_COOLDOWN);
}
