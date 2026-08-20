/*
 * ============================================================================
 *  DigiSpark ATtiny85 — TOTP Hardware Token (USB HID Keyboard)
 * ============================================================================
 *
 *  PROJECT OVERVIEW
 *    This firmware transforms a DigiSpark (ATtiny85) into a hardware TOTP
 *    (Time-based One-Time Password) token. When the user presses the button,
 *    the device:
 *      1. Reads the current UTC time from a DS3231 RTC module via I2C
 *      2. Computes a 6-digit TOTP code (RFC 6238, SHA-1, 30-second time step)
 *      3. Types the code as keyboard input via USB HID
 *      4. Optionally presses Enter to submit the code automatically
 *
 *  HARDWARE REQUIREMENTS
 *    - DigiSpark ATtiny85 development board
 *    - DS3231 RTC module (with I2C pull-up resistors)
 *    - Momentary push button
 *    - Optional: 10kΩ resistor (see button configuration below)
 *
 *  PIN CONNECTIONS
 *    ATtiny85 Pin  |  Connection
 *    --------------|------------------
 *    P0 (SDA)      |  DS3231 SDA
 *    P2 (SCL)      |  DS3231 SCL
 *    P1            |  Push button → 5V (active-HIGH)
 *    P3, P4        |  USB D-, D+ (reserved for DigiKeyboard)
 *    P5            |  RESET (not available without RSTDISBL fuse)
 *
 *  BUTTON CONFIGURATION
 *    The button connects P1 to 5V when pressed. This active-HIGH
 *    configuration was chosen because:
 *    - P1 is shared with the onboard LED circuit
 *    - The LED circuit interferes with the internal pull-up resistor
 *    - Direct connection to 5V provides a clean HIGH signal
 *    
 *    No external pull-down resistor is required for basic operation,
 *    though a 10kΩ resistor from P1 to GND is recommended for noise
 *    immunity in production environments.
 *
 *  ERROR REPORTING
 *    Since P1 (LED pin) is allocated to the button, visual error
 *    indication is not available. All errors are reported via USB HID:
 *    - "ERR_SECRET" : Base32 secret decoding failed at boot
 *    - "ERR_RTC"    : DS3231 communication failure on button press
 *
 *  SECURITY CONSIDERATIONS
 *    The TOTP secret is compiled into the firmware and stored in flash
 *    memory. Anyone with physical access to the device can extract it.
 *    Treat this device with the same security level as the seed value
 *    in a software authenticator.
 *
 *  MEMORY OPTIMIZATION (CRITICAL FOR ATtiny85)
 *    The ATtiny85 has only 512 bytes of RAM. This code uses aggressive
 *    optimization techniques to prevent stack overflow and RAM exhaustion:
 *    - TOTP secret and error strings stored in Flash (PROGMEM), not RAM
 *    - Custom printPgm() function reads strings directly from Flash
 *    - Secret buffer reduced to 20 bytes (standard 160-bit TOTP key)
 *    - Global buffers used to prevent stack allocation inside loop()
 *    - Interrupts disabled during HMAC computation to prevent ISR stack clash
 *
 * ============================================================================
 */

#include <Arduino.h>
#include <DigiKeyboard.h>
#include <TinyWireM.h>
#include <avr/pgmspace.h>

#include "sha1.h"
#include "base32.h"
#include "totp.h"
#include "ds3231.h"

/* ----------------------------- Configuration ----------------------------- */

/*
 * TOTP secret in Base32 format (RFC 4648)
 * 
 * HOW TO CONFIGURE:
 *   1. Extract the secret from your authenticator's otpauth:// URL
 *      (Use https://stefansundin.github.io/qrgen/ to decode QR codes)
 *   2. The secret is the value after "secret=" in the URL
 *   3. Spaces, dashes, and lowercase are accepted by the decoder
 *   4. Maximum 20 raw bytes after decoding (160-bit key)
 * 
 * SECURITY WARNING:
 *   Replace this with your own secret! The current value is a public
 *   test secret that appears in TOTP tutorials.
 *
 * OPTIMIZATION:
 *   Stored in PROGMEM (Flash) to save ~26 bytes of precious RAM.
 */
static const char TOTP_SECRET_PROGMEM[] PROGMEM = "ZYNPBWLGBBCIHDIMOF4F2YF5M4";

/* 
 * Error strings stored in Flash to save RAM.
 * The F() macro is not used because Digispark's DigiKeyboard library 
 * does not safely support it and can cause silent crashes.
 */
static const char ERR_SECRET_STR[] PROGMEM = "ERR_SECRET";
static const char ERR_RTC_STR[] PROGMEM = "ERR_RTC";

/*
 * GPIO pin for button input
 * 
 * Button connects P1 to 5V when pressed (active-HIGH)
 * No internal pull-up used due to LED circuit interference
 * External 10kΩ pull-down to GND recommended for noise immunity
 */
#define PIN_BUTTON 1

/*
 * Button debounce time in milliseconds
 * 
 * 50ms is sufficient for most tactile switches
 * Increase to 100ms if using low-quality or worn switches
 */
#define DEBOUNCE_MS 50

/*
 * Cooldown period after successful code entry
 * 
 * Prevents accidental double-triggering from:
 * - Switch bounce on release
 * - User pressing button multiple times
 * - Host USB processing delays
 */
#define POST_TYPE_COOLDOWN_MS 1500

/*
 * Send Enter key after typing the code?
 * 
 * 1 = Auto-submit (for login forms without auto-advance)
 * 0 = Type only (for forms that auto-advance on 6 digits)
 */
#define SEND_ENTER_AFTER 1

/* -------------------------------- Globals -------------------------------- */

/*
 * DS3231 RTC instance
 * 
 * Manages I2C communication with the real-time clock module.
 * Provides UTC time for TOTP calculation.
 */
static DS3231 rtc;

/*
 * Decoded TOTP secret storage
 * 
 * OPTIMIZATION:
 * Reduced from 32 bytes to 20 bytes. RFC 4226 standard TOTP uses 160-bit 
 * (20-byte) keys. This saves 12 bytes of RAM.
 */
static uint8_t g_secret[20];
static uint8_t g_secretLen = 0;

/*
 * Static buffer for the 6-digit code + null terminator.
 * 
 * OPTIMIZATION:
 * Kept as a global variable instead of a local static inside loop().
 * This prevents the compiler from allocating 7 bytes of stack space 
 * inside loop(), leaving maximum stack room for the heavy SHA-1 computation.
 */
static char g_codeStr[7];

/* ------------------------ Flash String Printer ------------------------ */

/**
 * @brief Print a string stored in PROGMEM (Flash) via USB HID
 * 
 * Standard Arduino strings are copied to RAM at startup. On the ATtiny85,
 * this wastes precious memory. This function reads characters directly
 * from Flash and sends them one by one to DigiKeyboard, using 0 bytes of RAM.
 */
static void printPgm(const char* str)
{
    char c;
    while ((c = pgm_read_byte(str++)) != 0)
    {
        DigiKeyboard.print(c);
    }
}

/* ------------------------ Debounced Button Reader ------------------------ */

/**
 * @brief Read button state with software debouncing
 * 
 * Implements a robust debounce algorithm that:
 * 1. Detects state changes on the button pin
 * 2. Requires the new state to be stable for DEBOUNCE_MS milliseconds
 * 3. Only accepts the new state after the stability period
 * 
 * @return true if button is confirmed pressed (HIGH), false otherwise
 */
static bool buttonHeld()
{
    /* Static variables maintain state between function calls */
    static uint8_t stableState = LOW;      /* Confirmed stable button state */
    static uint8_t lastReading = LOW;      /* Last raw pin reading */
    static uint32_t lastChangeMs = 0;      /* Timestamp of last state change */

    uint8_t reading = digitalRead(PIN_BUTTON);
    uint32_t now = millis();

    /* Detect state change and reset debounce timer */
    if (reading != lastReading)
    {
        lastChangeMs = now;
        lastReading = reading;
    }

    /* Accept new state only if stable for DEBOUNCE_MS */
    if ((now - lastChangeMs) > DEBOUNCE_MS)
    {
        stableState = reading;
    }

    /* Return true only for confirmed HIGH state (button pressed) */
    return (stableState == HIGH);
}

/* --------------------------------- Setup --------------------------------- */

/**
 * @brief Arduino setup function - runs once at boot
 * 
 * Initialization sequence:
 * 1. Configure button input pin
 * 2. Wait for USB enumeration
 * 3. Decode Base32 TOTP secret from Flash
 * 4. Initialize DS3231 RTC
 */
void setup()
{
    /*
     * Configure button input
     * INPUT mode (no internal pull-up) because button connects to 5V.
     */
    pinMode(PIN_BUTTON, INPUT);
    digitalWrite(PIN_BUTTON, LOW); /* Explicitly disable internal pull-up */

    /*
     * USB enumeration delay
     * 2000ms ensures host OS completes USB device enumeration.
     */
    DigiKeyboard.delay(2000);

    /*
     * Decode Base32 TOTP secret
     * 
     * OPTIMIZATION:
     * We copy the secret from Flash to a temporary local buffer, decode it,
     * and then wipe the local buffer. This avoids keeping the Base32 string
     * in RAM permanently.
     */
    char tmpSecret[sizeof(TOTP_SECRET_PROGMEM)];
    memcpy_P(tmpSecret, TOTP_SECRET_PROGMEM, sizeof(TOTP_SECRET_PROGMEM));

    int len = Base32::decode(tmpSecret, g_secret, sizeof(g_secret));
    
    /* Wipe the temporary RAM copy immediately for security and memory hygiene */
    memset(tmpSecret, 0, sizeof(tmpSecret));

    if (len <= 0)
    {
        /*
         * Fatal error: Invalid secret
         * Enter infinite loop and report error every second via USB HID.
         */
        while (true)
        {
            DigiKeyboard.update();  /* Keep USB connection alive */
            printPgm(ERR_SECRET_STR);
            DigiKeyboard.delay(1000);
        }
    }
    g_secretLen = (uint8_t)len;

    /*
     * Initialize DS3231 RTC
     * Non-fatal at boot; errors are reported per-button-press instead.
     */
    rtc.begin();
}

/* ---------------------------------- Loop --------------------------------- */

/**
 * @brief Arduino main loop - runs continuously
 * 
 * Main execution flow:
 * 1. Poll button state
 * 2. On button press, wait for release
 * 3. Read time from RTC
 * 4. Compute TOTP code
 * 5. Type code via USB HID
 * 6. Apply cooldown period
 */
void loop()
{
    /*
     * Mandatory DigiKeyboard.update() call
     * Must be called regularly to maintain USB HID connection.
     */
    DigiKeyboard.update();

    /* Quick return if button not pressed */
    if (!buttonHeld())
    {
        DigiKeyboard.delay(10);  /* Small delay to prevent USB flooding */
        return;
    }

    /*
     * Wait for button release
     * Prevents code generation on long holds.
     */
    while (buttonHeld())
    {
        DigiKeyboard.update();
        DigiKeyboard.delay(5);
    }

    /*
     * Read current Unix timestamp from DS3231 RTC
     * TOTP requires accurate UTC time.
     */
    uint32_t unixTime = rtc.getUnixTime();
    
    if (unixTime == 0)
    {
        /*
         * RTC communication error
         * Report error via USB HID.
         */
        printPgm(ERR_RTC_STR);
        DigiKeyboard.delay(500);
        return;
    }

    /*
     * Compute TOTP code
     * 
     * CRITICAL MEMORY MANAGEMENT:
     * Interrupts disabled during HMAC-SHA1 computation because:
     * - SHA-1 uses deep stack frames (~180 bytes)
     * - USB ISR could interrupt during peak stack usage
     * - Combined stack usage would exceed 512-byte RAM limit
     */
    noInterrupts();
    uint32_t code = TOTP::compute(g_secret, g_secretLen, unixTime);
    interrupts();

    /*
     * Format code as 6-digit string into the global buffer.
     */
    TOTP::format(code, g_codeStr);

    /*
     * Type TOTP code via USB HID
     */
    DigiKeyboard.print(g_codeStr);

#if SEND_ENTER_AFTER
    /* Send Enter key to submit the code */
    DigiKeyboard.sendKeyStroke(0x28);  /* USB HID keycode for ENTER */
#endif

    /*
     * Post-type cooldown
     * 1500ms provides comfortable margin without being noticeably slow.
     */
    DigiKeyboard.delay(POST_TYPE_COOLDOWN_MS);
}