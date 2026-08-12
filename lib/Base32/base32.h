/*
 * base32.h — RFC 4648 Base32 decoder (encode not needed for TOTP).
 *
 * TOTP secrets are conventionally shared as Base32 strings (e.g. the
 * `secret=` parameter in an `otpauth://` URL). We decode the string into
 * raw key bytes once at boot.
 */
#ifndef BASE32_H
#define BASE32_H

#include <stdint.h>

class Base32 {
public:
    /*
     * Decode an RFC 4648 Base32 string into raw bytes.
     *
     * Whitespace, dashes, and underscores are silently skipped so the
     * user can paste a secret formatted as "ABCD-EFGH" or "abcd efgh".
     * Lowercase letters are accepted.
     *
     * Returns the number of bytes written, or -1 on invalid input or
     * if the output buffer is too small.
     */
    static int decode(const char *encoded, uint8_t *out, uint8_t maxOut);
};

#endif /* BASE32_H */
