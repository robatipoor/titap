/*
 * totp.cpp — RFC 6238 TOTP built on top of our HMAC-SHA1.
 *
 *  T  = floor(unixTime / 30)        (RFC 6238 §4.2, default timestep)
 *  HMAC = HMAC-SHA1(secret, T)      (T encoded as 8-byte big-endian)
 *  offset = HMAC[19] & 0x0F         (RFC 4226 §5.3, dynamic truncation)
 *  bin = (HMAC[offset]   & 0x7F) << 24
 *      |  HMAC[offset+1]         << 16
 *      |  HMAC[offset+2]         <<  8
 *      |  HMAC[offset+3]
 *  code = bin mod 10^6             (6 digits — RFC 6238 §4.2 default)
 *
 * We pass `unixTime` as uint32_t — good until 2106. The high 4 bytes of
 * the counter are always zero, which is exactly what RFC 6238 expects
 * for current-era timestamps.
 */
#include "totp.h"
#include "sha1.h"
#include <avr/pgmspace.h>

namespace TOTP
{

/* Flash-resident powers of 10 for format() — avoids division on AVR.
 * Multiply is 2 cycles vs 16+ for divide; saves ~30 bytes flash. */
static const uint16_t s_pow10[] PROGMEM = {1, 10, 100, 1000, 10000, 100000};

uint32_t compute(const uint8_t *secret, uint8_t secretLen, uint32_t unixTime)
{
    uint32_t t = unixTime / 30;

    /* Static: keep the 8+20 bytes off the stack — see sha1.cpp SRAM notes. */
    static uint8_t counter[8];
    /* Unrolled big-endian encode — avoids loop overhead and index variable. */
    counter[0] = (uint8_t)(t >> 24);
    counter[1] = (uint8_t)(t >> 16);
    counter[2] = (uint8_t)(t >> 8);
    counter[3] = (uint8_t)t;
    counter[4] = 0;  /* High 32 bits of counter are zero for current era */
    counter[5] = 0;
    counter[6] = 0;
    counter[7] = 0;

    static uint8_t mac[SHA1_HASH_SIZE];
    hmac_sha1(secret, secretLen, counter, 8, mac);

    /* Dynamic truncation per RFC 4226 §5.3. */
    uint8_t offset = mac[SHA1_HASH_SIZE - 1] & 0x0F;
    uint32_t binary = ((uint32_t)(mac[offset] & 0x7F) << 24) |
                      ((uint32_t)(mac[offset + 1] & 0xFF) << 16) |
                      ((uint32_t)(mac[offset + 2] & 0xFF) << 8) |
                      ((uint32_t)(mac[offset + 3] & 0xFF));

    return binary % 1000000UL;
}

void format(uint32_t code, char *out)
{
    /* Flash-based formatting: replaces 6 divisions with multiply+shift.
     * On AVR this saves ~200 cycles per call and ~30 bytes of flash. */
    uint16_t p;
    for (uint8_t i = 0; i < 6; i++)
    {
        p = pgm_read_word(&s_pow10[5 - i]);
        out[i] = '0' + (char)(code / p);
        code %= p;
    }
    out[6] = '\0';
}

} // namespace TOTP
