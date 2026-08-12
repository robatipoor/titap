/*
 * sha1.h — Compact SHA-1 + HMAC-SHA1 for ATtiny85
 *
 * Design notes
 * ------------
 *  - SHA-1 is still the canonical hash for TOTP (RFC 6238 §1.2).
 *  - ATtiny85 has only 512 B of SRAM. The textbook SHA-1 implementation
 *    uses an 80×4-byte message schedule (320 B) — too greedy. We use the
 *    standard 16-word sliding-window optimisation: 64 B instead of 320 B.
 *  - The streaming API (init/update/final) lets us hash an HMAC message
 *    block-by-block without buffering it in full.
 *  - `totalLen` is uint32_t, not uint64_t — fine for messages < 4 GiB
 *    and saves 4 bytes of precious SRAM.
 */
#ifndef SHA1_H
#define SHA1_H

#include <stdint.h>

#define SHA1_HASH_SIZE  20
#define SHA1_BLOCK_SIZE 64

class SHA1 {
public:
    SHA1();

    void init();
    void update(const uint8_t *data, uint32_t len);
    void final(uint8_t *digest);

    /* One-shot convenience wrapper. */
    static void hash(const uint8_t *data, uint32_t len, uint8_t *out);

private:
    uint32_t h0, h1, h2, h3, h4;
    uint8_t  buffer[SHA1_BLOCK_SIZE];
    uint8_t  bufferLen;
    uint32_t totalLen;

    void processBlock(const uint8_t *block);
};

/*
 * HMAC-SHA1
 * ---------
 * RFC 2104. The key buffer is reused for ipad and opad to keep RAM usage
 * at SHA1_BLOCK_SIZE (64 B) + 20 B inner digest + 2 SHA1 contexts
 * (~180 B peak stack). Fits comfortably in 512 B SRAM.
 */
void hmac_sha1(const uint8_t *key,  uint8_t  key_len,
               const uint8_t *msg,  uint32_t msg_len,
               uint8_t *out);

#endif /* SHA1_H */
