/*
 * sha1.h — Compact SHA-1 + HMAC-SHA1 for ATtiny85
 *
 * Design notes
 * ------------
 *  - SHA-1 is still the canonical hash for TOTP (RFC 6238 §1.2).
 *  - ATtiny85 has only 512 B of SRAM. The textbook SHA-1 implementation
 *    uses an 80×4-byte message schedule (320 B) — too greedy. We use the
 *    standard 16-word sliding-window optimisation: 64 B instead of 320 B.
 *  - The SHA-1 state is exposed as a block-at-a-time API: `block()`
 *    absorbs exactly one 64-byte chunk, `getDigest()` reads the state.
 *    There is no streaming buffering because the only consumer (TOTP's
 *    HMAC-SHA1) always processes messages of exactly two blocks.
 */
#ifndef SHA1_H
#define SHA1_H

#include <stdint.h>

#define SHA1_HASH_SIZE 20
#define SHA1_BLOCK_SIZE 64

class SHA1
{
public:
    /* Reset state to the SHA-1 IV. */
    void init();

    /* Absorb exactly one 64-byte block into the running state. */
    void block(const uint8_t *data);

    /* Write the current state as a big-endian 20-byte digest. */
    void getDigest(uint8_t *digest);

private:
    uint32_t h0, h1, h2, h3, h4;

    void processBlock(const uint8_t *block);
};

/*
 * HMAC-SHA1 — RFC 2104, specialised for the TOTP message shape.
 *
 * Invariants (enforced/guarded in hmac_sha1):
 *  - key_len <= 64 (clamped): firmware keys come from a 20-byte secret
 *    buffer, so this never triggers.
 *  - msg_len <= 55: msg || 0x80 || 8-byte length must fit one SHA-1 block.
 *
 * The message must be short (msg_len <= 55 B) so that key-pad block +
 * message + SHA-1 padding fits in exactly two 64-byte blocks. TOTP only
 * ever hashes an 8-byte counter, so this always holds.
 */
void hmac_sha1(const uint8_t *key, uint8_t key_len,
               const uint8_t *msg, uint32_t msg_len,
               uint8_t *out);

#endif /* SHA1_H */