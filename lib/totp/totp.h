/*
 * totp.h — RFC 6238 TOTP (Time-based One-Time Password).
 *
 * Defaults match what 99% of consumer authenticators expect:
 *   - HMAC-SHA1
 *   - 30-second time step
 *   - 6-digit code
 *
 * If you need 8 digits or SHA-256, extend this module — the current API
 * surface intentionally stays small for the ATtiny85 target.
 *
 * Free functions, not a namespace: both are stateless, so there is no
 * object to hold.
 */
#ifndef TOTP_H
#define TOTP_H

#include <stdint.h>

/*
 * Compute a 6-digit TOTP code.
 *
 *   secret      raw key bytes (already Base32-decoded)
 *   secret_len  length of secret in bytes
 *   unix_time   current Unix timestamp (UTC, seconds since 1970-01-01)
 *
 * Returns the 6-digit code as a uint32_t (range 0..999999).
 */
uint32_t totp_compute(const uint8_t *secret, uint8_t secret_len,
                      uint32_t unix_time);

/*
 * Format a 6-digit code as a NUL-terminated ASCII string with
 * leading zeros, e.g. 1234 -> "001234".
 *
 * `out` must point to at least 7 bytes of writable storage.
 */
void totp_format(uint32_t code, char *out);

#endif /* TOTP_H */
