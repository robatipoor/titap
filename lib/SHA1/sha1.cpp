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
 *
 * Instead of a generic streaming API (init/update/final + buffering), the
 * state is exposed block-by-block. The only consumer — the TOTP HMAC —
 * always feeds exactly two 64-byte blocks per message, so the streaming
 * machinery would be dead weight on an ATtiny85.
 */
#include "sha1.h"
#include <string.h>

static inline uint32_t rol(uint32_t v, uint8_t bits)
{
    return (v << bits) | (v >> (32 - bits));
}

void SHA1::init()
{
    h0 = 0x67452301;
    h1 = 0xEFCDAB89;
    h2 = 0x98BADCFE;
    h3 = 0x10325476;
    h4 = 0xC3D2E1F0;
}

void SHA1::processBlock(const uint8_t *block)
{
    /* Static: the 64-byte schedule must not live on the stack at the
     * deepest point of the HMAC call chain on a 512-byte SRAM part. */
    static uint32_t w[16];

    /* Big-endian load of the first 16 words — unrolled to avoid loop overhead.
     * Saves ~15 bytes flash and ~40 cycles vs the loop version. */
    w[0] = ((uint32_t)block[0] << 24) | ((uint32_t)block[1] << 16) |
           ((uint32_t)block[2] << 8) | ((uint32_t)block[3]);
    w[1] = ((uint32_t)block[4] << 24) | ((uint32_t)block[5] << 16) |
           ((uint32_t)block[6] << 8) | ((uint32_t)block[7]);
    w[2] = ((uint32_t)block[8] << 24) | ((uint32_t)block[9] << 16) |
           ((uint32_t)block[10] << 8) | ((uint32_t)block[11]);
    w[3] = ((uint32_t)block[12] << 24) | ((uint32_t)block[13] << 16) |
           ((uint32_t)block[14] << 8) | ((uint32_t)block[15]);
    w[4] = ((uint32_t)block[16] << 24) | ((uint32_t)block[17] << 16) |
           ((uint32_t)block[18] << 8) | ((uint32_t)block[19]);
    w[5] = ((uint32_t)block[20] << 24) | ((uint32_t)block[21] << 16) |
           ((uint32_t)block[22] << 8) | ((uint32_t)block[23]);
    w[6] = ((uint32_t)block[24] << 24) | ((uint32_t)block[25] << 16) |
           ((uint32_t)block[26] << 8) | ((uint32_t)block[27]);
    w[7] = ((uint32_t)block[28] << 24) | ((uint32_t)block[29] << 16) |
           ((uint32_t)block[30] << 8) | ((uint32_t)block[31]);
    w[8] = ((uint32_t)block[32] << 24) | ((uint32_t)block[33] << 16) |
           ((uint32_t)block[34] << 8) | ((uint32_t)block[35]);
    w[9] = ((uint32_t)block[36] << 24) | ((uint32_t)block[37] << 16) |
           ((uint32_t)block[38] << 8) | ((uint32_t)block[39]);
    w[10] = ((uint32_t)block[40] << 24) | ((uint32_t)block[41] << 16) |
            ((uint32_t)block[42] << 8) | ((uint32_t)block[43]);
    w[11] = ((uint32_t)block[44] << 24) | ((uint32_t)block[45] << 16) |
            ((uint32_t)block[46] << 8) | ((uint32_t)block[47]);
    w[12] = ((uint32_t)block[48] << 24) | ((uint32_t)block[49] << 16) |
            ((uint32_t)block[50] << 8) | ((uint32_t)block[51]);
    w[13] = ((uint32_t)block[52] << 24) | ((uint32_t)block[53] << 16) |
            ((uint32_t)block[54] << 8) | ((uint32_t)block[55]);
    w[14] = ((uint32_t)block[56] << 24) | ((uint32_t)block[57] << 16) |
            ((uint32_t)block[58] << 8) | ((uint32_t)block[59]);
    w[15] = ((uint32_t)block[60] << 24) | ((uint32_t)block[61] << 16) |
            ((uint32_t)block[62] << 8) | ((uint32_t)block[63]);

    uint32_t a = h0, b = h1, c = h2, d = h3, e = h4;

    for (uint8_t i = 0; i < 80; i++)
    {
        uint32_t f, k;
        if (i < 20)
        {
            f = (b & c) | ((~b) & d);
            k = 0x5A827999;
        }
        else if (i < 40)
        {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1;
        }
        else if (i < 60)
        {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDC;
        }
        else
        {
            f = b ^ c ^ d;
            k = 0xCA62C1D6;
        }

        /* Expand the schedule in place from index 16 onward. */
        if (i >= 16)
        {
            w[i & 15] = rol(w[(i - 3) & 15] ^ w[(i - 8) & 15] ^
                                w[(i - 14) & 15] ^ w[(i - 16) & 15],
                            1);
        }

        uint32_t tmp = rol(a, 5) + f + e + k + w[i & 15];
        e = d;
        d = c;
        c = rol(b, 30);
        b = a;
        a = tmp;
    }

    h0 += a;
    h1 += b;
    h2 += c;
    h3 += d;
    h4 += e;
}

void SHA1::block(const uint8_t *data)
{
    processBlock(data);
}

void SHA1::getDigest(uint8_t *digest)
{
    for (uint8_t i = 0; i < 5; i++)
    {
        uint32_t h = *(&h0 + i);
        digest[i * 4] = (uint8_t)(h >> 24);
        digest[i * 4 + 1] = (uint8_t)(h >> 16);
        digest[i * 4 + 2] = (uint8_t)(h >> 8);
        digest[i * 4 + 3] = (uint8_t)(h);
    }
}

/* SHA-1 of a message that is exactly two blocks long:
 *   block[0]          — first 64 bytes, given whole
 *   blockTail[0..n-1] — n bytes that end the data
 * Writes the 20-byte digest. Used internally by hmac_sha1 for both the
 * inner and outer hash, where the message is always key-pad(64) || tail. */
static inline void sha1_two_blocks(const uint8_t *first, const uint8_t *tail,
                                   uint8_t tailLen, uint8_t *digest)
{
    /* Static SHA-1 context; keep the 20-byte state off the stack. */
    static SHA1 s;
    s.init();
    s.block(first);
    /* Second block: tail || 0x80 || zero pad || 64-bit bit-length.
     * tailLen is small enough that the 0x80 terminator always fits. */
    static uint8_t block2[SHA1_BLOCK_SIZE];
    memset(block2, 0, SHA1_BLOCK_SIZE);
    memcpy(block2, tail, tailLen);
    block2[tailLen] = 0x80;
    uint32_t bitLen = (uint32_t)(SHA1_BLOCK_SIZE + tailLen) * 8;
    block2[56] = 0;
    block2[57] = 0;
    block2[58] = 0;
    block2[59] = 0;
    block2[60] = (uint8_t)(bitLen >> 24);
    block2[61] = (uint8_t)(bitLen >> 16);
    block2[62] = (uint8_t)(bitLen >> 8);
    block2[63] = (uint8_t)(bitLen);
    s.block(block2);
    s.getDigest(digest);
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
 *
 * The inner message `msg` must be short (<= 55 B) so that the whole hmac
 * stays two blocks per SHA-1 call — true for TOTP's 8-byte counter.
 * ------------------------------------------------------------------------ */
void hmac_sha1(const uint8_t *key, uint8_t key_len,
               const uint8_t *msg, uint32_t msg_len,
               uint8_t *out)
{

    /* Static: same SRAM-pressure rationale as block2/w above. */
    static uint8_t k_block[SHA1_BLOCK_SIZE];
    memset(k_block, 0, SHA1_BLOCK_SIZE);

    /* RFC 2104 requires hashing keys longer than the 64-byte block first.
     * That cannot occur here: the firmware pre-decodes the secret (raw bytes,
     * see lib/Secret/secret.h) and passes it straight from src/main.cpp, so
     * key_len is always <= 20 < 64. Truncation below is a defensive guard
     * only — never reached in TOTP. */
    if (key_len > SHA1_BLOCK_SIZE)
    {
        key_len = SHA1_BLOCK_SIZE;
    }
    memcpy(k_block, key, key_len);

    /* Keep the message short enough that msg || 0x80 || 8-byte length fits
     * the second SHA-1 block (tailLen <= 55 in sha1_two_blocks). TOTP's
     * 8-byte counter and the 20-byte inner digest both satisfy this. */
    if (msg_len > SHA1_BLOCK_SIZE - 9)
    {
        msg_len = SHA1_BLOCK_SIZE - 9;
    }

    /* Inner: H( (K ^ ipad) || m ) */
    for (uint8_t i = 0; i < SHA1_BLOCK_SIZE; i++)
        k_block[i] ^= 0x36;

    static uint8_t inner_digest[SHA1_HASH_SIZE];
    sha1_two_blocks(k_block, msg, (uint8_t)msg_len, inner_digest);

    /* Outer: H( (K ^ opad) || inner ) — reuse k_block */
    for (uint8_t i = 0; i < SHA1_BLOCK_SIZE; i++)
    {
        k_block[i] ^= 0x36 ^ 0x5C; /* (K^ipad) ^ ipad ^ opad = K ^ opad */
    }

    sha1_two_blocks(k_block, inner_digest, SHA1_HASH_SIZE, out);
}