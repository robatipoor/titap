/*
 * sha1.cpp — SHA-1 + HMAC-SHA1 implementation for ATtiny85.
 *
 * References
 *  - RFC 3174  (SHA-1)
 *  - RFC 2104  (HMAC)
 *  - RFC 6238  (TOTP, uses HMAC-SHA1)
 *
 * The message-schedule expansion uses the in-place 16-word sliding-window
 * trick: w[i&15] is updated in place. This drops the schedule from
 * 80×4 = 320 B down to 16×4 = 64 B, which matters on a 512 B SRAM part.
 */
#include "sha1.h"
#include <string.h>

SHA1::SHA1() { init(); }

static inline uint32_t rol(uint32_t v, uint8_t bits) {
    return (v << bits) | (v >> (32 - bits));
}

void SHA1::init() {
    h0 = 0x67452301;
    h1 = 0xEFCDAB89;
    h2 = 0x98BADCFE;
    h3 = 0x10325476;
    h4 = 0xC3D2E1F0;
    bufferLen = 0;
    totalLen  = 0;
}

void SHA1::processBlock(const uint8_t *block) {
    uint32_t w[16];

    /* Big-endian load of the first 16 words. */
    for (uint8_t i = 0; i < 16; i++) {
        w[i] = ((uint32_t)block[i * 4]     << 24) |
               ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] <<  8) |
               ((uint32_t)block[i * 4 + 3]);
    }

    uint32_t a = h0, b = h1, c = h2, d = h3, e = h4;

    for (uint8_t i = 0; i < 80; i++) {
        uint32_t f, k;
        if      (i < 20) { f = (b & c) | ((~b) & d);     k = 0x5A827999; }
        else if (i < 40) { f = b ^ c ^ d;                k = 0x6ED9EBA1; }
        else if (i < 60) { f = (b & c) | (b & d) | (c & d); k = 0x8F1BBCDC; }
        else             { f = b ^ c ^ d;                k = 0xCA62C1D6; }

        /* Expand the schedule in place from index 16 onward. */
        if (i >= 16) {
            w[i & 15] = rol(w[(i - 3)  & 15] ^ w[(i - 8)  & 15] ^
                            w[(i - 14) & 15] ^ w[(i - 16) & 15], 1);
        }

        uint32_t tmp = rol(a, 5) + f + e + k + w[i & 15];
        e = d;
        d = c;
        c = rol(b, 30);
        b = a;
        a = tmp;
    }

    h0 += a; h1 += b; h2 += c; h3 += d; h4 += e;
}

void SHA1::update(const uint8_t *data, uint32_t len) {
    totalLen += len;
    while (len > 0) {
        uint8_t space  = SHA1_BLOCK_SIZE - bufferLen;
        uint8_t toCopy = (len < space) ? (uint8_t)len : space;
        memcpy(buffer + bufferLen, data, toCopy);
        bufferLen += toCopy;
        data      += toCopy;
        len       -= toCopy;

        if (bufferLen == SHA1_BLOCK_SIZE) {
            processBlock(buffer);
            bufferLen = 0;
        }
    }
}

void SHA1::final(uint8_t *digest) {
    /* Append the 0x80 terminator. */
    buffer[bufferLen++] = 0x80;

    /* If not enough room for the 8-byte length, pad and flush. */
    if (bufferLen > 56) {
        while (bufferLen < 64) buffer[bufferLen++] = 0;
        processBlock(buffer);
        bufferLen = 0;
    }
    while (bufferLen < 56) buffer[bufferLen++] = 0;

    /* 64-bit big-endian bit length. We only have 32 bits of length,
     * so the high 4 bytes are zero. */
    uint32_t bitLen = totalLen * 8;
    buffer[56] = 0; buffer[57] = 0; buffer[58] = 0; buffer[59] = 0;
    buffer[60] = (uint8_t)(bitLen >> 24);
    buffer[61] = (uint8_t)(bitLen >> 16);
    buffer[62] = (uint8_t)(bitLen >>  8);
    buffer[63] = (uint8_t)(bitLen);
    processBlock(buffer);

    uint32_t h[5] = { h0, h1, h2, h3, h4 };
    for (uint8_t i = 0; i < 5; i++) {
        digest[i * 4]     = (uint8_t)(h[i] >> 24);
        digest[i * 4 + 1] = (uint8_t)(h[i] >> 16);
        digest[i * 4 + 2] = (uint8_t)(h[i] >>  8);
        digest[i * 4 + 3] = (uint8_t)(h[i]);
    }
}

void SHA1::hash(const uint8_t *data, uint32_t len, uint8_t *out) {
    SHA1 s;
    s.init();
    s.update(data, len);
    s.final(out);
}

/* --------------------------------------------------------------------------
 * HMAC-SHA1 — RFC 2104
 *
 *  HMAC(K, m) = H( (K ^ opad) || H( (K ^ ipad) || m ) )
 *
 * We reuse a single 64-byte `k_block` buffer for both ipad and opad by
 * XOR-ing in place:
 *   step 1: k_block = K ^ ipad               → hash with m
 *   step 2: k_block = k_block ^ ipad ^ opad  = K ^ opad  → hash with inner
 * ------------------------------------------------------------------------ */
void hmac_sha1(const uint8_t *key,  uint8_t  key_len,
               const uint8_t *msg,  uint32_t msg_len,
               uint8_t *out) {

    uint8_t k_block[SHA1_BLOCK_SIZE];
    memset(k_block, 0, SHA1_BLOCK_SIZE);

    if (key_len > SHA1_BLOCK_SIZE) {
        SHA1::hash(key, key_len, k_block);
    } else {
        memcpy(k_block, key, key_len);
    }

    /* Inner: H( (K ^ ipad) || m ) */
    for (uint8_t i = 0; i < SHA1_BLOCK_SIZE; i++) k_block[i] ^= 0x36;

    SHA1 inner;
    inner.init();
    inner.update(k_block, SHA1_BLOCK_SIZE);
    inner.update(msg, msg_len);

    uint8_t inner_digest[SHA1_HASH_SIZE];
    inner.final(inner_digest);

    /* Outer: H( (K ^ opad) || inner ) — reuse k_block */
    for (uint8_t i = 0; i < SHA1_BLOCK_SIZE; i++) {
        k_block[i] ^= 0x36 ^ 0x5C;   /* (K^ipad) ^ ipad ^ opad = K ^ opad */
    }

    SHA1 outer;
    outer.init();
    outer.update(k_block, SHA1_BLOCK_SIZE);
    outer.update(inner_digest, SHA1_HASH_SIZE);
    outer.final(out);
}
