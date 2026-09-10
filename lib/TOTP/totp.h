/*
 * totp.h — RFC 6238 TOTP (Time-based One-Time Password).
 *
 * Defaults match what 99% of consumer authenticators expect:
 *   - HMAC-SHA1
 *   - 30-second time step
 *   - 6-digit code
 *
 * If you need 8 digits or SHA-256, extend this namespace — the current
 * API surface intentionally stays small for the ATtiny85 target.
 *
 * A namespace, not a class: both functions are stateless, so there is no
 * object to hold.
 */
#ifndef TOTP_H
#define TOTP_H

#include <stdint.h>

namespace TOTP
{
    /*
     * Compute a 6-digit TOTP code.
     *
     *   secret    raw key bytes (already Base32-decoded)
     *   secretLen length of secret in bytes
     *   unixTime  current Unix timestamp (UTC, seconds since 1970-01-01)
     *
     * Returns the 6-digit code as a uint32_t (range 0..999999).
     */
    uint32_t compute(const uint8_t *secret, uint8_t secretLen, uint32_t unixTime);

    /*
     * Format a 6-digit code as a NUL-terminated ASCII string with
     * leading zeros, e.g. 1234 -> "001234".
     *
     * `out` must point to at least 7 bytes of writable storage.
     */
    void format(uint32_t code, char *out);
}

#endif /* TOTP_H */
