/*
 * sha1.h — Compact SHA-1 + HMAC-SHA1 for ATtiny85
 *
 * Design notes
 * ------------
 *  - SHA-1 is still the canonical hash for TOTP (RFC 6238 §1.2).
 *  - ATtiny85 has only 512 B of SRAM. The textbook SHA-1 implementation
 *    uses an 80×4-byte message schedule (320 B) — too greedy. We use the
 *    standard 16-word sliding-window optimisation: 64 B instead of 320 B.
 *  - The SHA-1 state is exposed as a block-at-a-time API: `sha1_block()`
 *    absorbs exactly one 64-byte chunk, `sha1_get_digest()` reads the state.
 *    There is no streaming buffering because the only consumer (TOTP's
 *    HMAC-SHA1) always processes messages of exactly two blocks.
 *
 * A plain context struct and free functions, not a class: the context is a
 * fixed set of five words with no invariant to protect, and the single
 * instance lives as a file-static in sha1.cpp (see the SRAM notes there).
 */
#ifndef SHA1_H
#define SHA1_H

#include <stdint.h>

#define SHA1_HASH_SIZE 20
#define SHA1_BLOCK_SIZE 64

/*
 * SHA-1 running state — the five chaining words.
 *
 * h0..h4 deliberately keep their conventional names: they are defined by
 * FIPS 180-1, not by this project's naming convention.
 */
typedef struct
{
    uint32_t h0, h1, h2, h3, h4;
} sha1_ctx_t;

/* Reset ctx to the SHA-1 IV. */
void sha1_init(sha1_ctx_t *ctx);

/* Absorb exactly one 64-byte block into the running state. */
void sha1_block(sha1_ctx_t *ctx, const uint8_t *data);

/* Write the current state as a big-endian 20-byte digest. Read-only. */
void sha1_get_digest(const sha1_ctx_t *ctx, uint8_t *digest);

/*
 * HMAC-SHA1 — RFC 2104, specialised for the TOTP message shape.
 *
 * Invariants (enforced/guarded in sha1_hmac):
 *  - key_len <= 64 (clamped): firmware keys come from a 20-byte secret
 *    buffer, so this never triggers.
 *  - msg_len <= 55: msg || 0x80 || 8-byte length must fit one SHA-1 block.
 *
 * The message must be short (msg_len <= 55 B) so that key-pad block +
 * message + SHA-1 padding fits in exactly two 64-byte blocks. TOTP only
 * ever hashes an 8-byte counter, so this always holds.
 */
void sha1_hmac(const uint8_t *key, uint8_t key_len,
               const uint8_t *msg, uint32_t msg_len,
               uint8_t *out);

#endif /* SHA1_H */
