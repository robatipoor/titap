/*
 * totp.cpp — RFC 6238 TOTP built on top of our HMAC-SHA1.
 *
 *  T  = floor(unix_time / 30)       (RFC 6238 §4.2, default timestep)
 *  HMAC = HMAC-SHA1(secret, T)      (T encoded as 8-byte big-endian)
 *  offset = HMAC[19] & 0x0F         (RFC 4226 §5.3, dynamic truncation)
 *  bin = (HMAC[offset]   & 0x7F) << 24
 *      |  HMAC[offset+1]         << 16
 *      |  HMAC[offset+2]         <<  8
 *      |  HMAC[offset+3]
 *  code = bin mod 10^6             (6 digits — RFC 6238 §4.2 default)
 *
 * We pass `unix_time` as uint32_t — good until 2106. The high 4 bytes of
 * the counter are always zero, which is exactly what RFC 6238 expects
 * for current-era timestamps.
 */
#include "totp.h"
#include "sha1.h"

uint32_t totp_compute(const uint8_t *secret, uint8_t secret_len,
                      uint32_t unix_time)
{
    uint32_t t = unix_time / 30;

    /* Static: keep the 8 bytes off the stack — see sha1.cpp SRAM notes. */
    static uint8_t counter[8];
    for (int8_t i = 7; i >= 0; i--)
    {
        counter[i] = (uint8_t)(t & 0xFF);
        t >>= 8;
    }

    static uint8_t mac[SHA1_HASH_SIZE];
    sha1_hmac(secret, secret_len, counter, 8, mac);

    /* Dynamic truncation per RFC 4226 §5.3. */
    uint8_t offset = mac[SHA1_HASH_SIZE - 1] & 0x0F;
    uint32_t binary = ((uint32_t)(mac[offset] & 0x7F) << 24) |
                      ((uint32_t)(mac[offset + 1] & 0xFF) << 16) |
                      ((uint32_t)(mac[offset + 2] & 0xFF) << 8) |
                      ((uint32_t)(mac[offset + 3] & 0xFF));

    return binary % 1000000UL;
}

void totp_format(uint32_t code, char *out)
{
    /* Manual zero-padded decimal formatting — printf is too heavy for
     * ATtiny85 and we want exactly 6 digits. */
    for (int8_t i = 5; i >= 0; i--)
    {
        out[i] = '0' + (char)(code % 10);
        code /= 10;
    }
    out[6] = '\0';
}
