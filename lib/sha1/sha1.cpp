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
 *
 * Every large buffer here is a file-static, never a local: the HMAC call
 * chain is the deepest in the firmware, and with only ~115 B of SRAM left
 * over the static budget, a stack frame this deep would smash the stack.
 */
#include "sha1.h"
#include <string.h>

static inline uint32_t sha1_rol(uint32_t v, uint8_t bits)
{
    return (v << bits) | (v >> (32 - bits));
}

void sha1_init(sha1_ctx_t *ctx)
{
    ctx->h0 = 0x67452301;
    ctx->h1 = 0xEFCDAB89;
    ctx->h2 = 0x98BADCFE;
    ctx->h3 = 0x10325476;
    ctx->h4 = 0xC3D2E1F0;
}

static void sha1_process_block(sha1_ctx_t *ctx, const uint8_t *block)
{
    /* Static: the 64-byte schedule must not live on the stack at the
     * deepest point of the HMAC call chain on a 512-byte SRAM part. */
    static uint32_t w[16];

    /* Big-endian load of the first 16 words. */
    for (uint8_t i = 0; i < 16; i++)
    {
        w[i] = ((uint32_t)block[i * 4] << 24) |
               ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8) |
               ((uint32_t)block[i * 4 + 3]);
    }

    uint32_t a = ctx->h0, b = ctx->h1, c = ctx->h2, d = ctx->h3, e = ctx->h4;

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
            w[i & 15] = sha1_rol(w[(i - 3) & 15] ^ w[(i - 8) & 15] ^
                                     w[(i - 14) & 15] ^ w[(i - 16) & 15],
                                 1);
        }

        uint32_t tmp = sha1_rol(a, 5) + f + e + k + w[i & 15];
        e = d;
        d = c;
        c = sha1_rol(b, 30);
        b = a;
        a = tmp;
    }

    ctx->h0 += a;
    ctx->h1 += b;
    ctx->h2 += c;
    ctx->h3 += d;
    ctx->h4 += e;
}

void sha1_block(sha1_ctx_t *ctx, const uint8_t *data)
{
    sha1_process_block(ctx, data);
}

/* Write one state word as four big-endian bytes. A helper rather than a
 * local array: the stack has no room for even 20 more bytes here. */
static void sha1_write_word(uint8_t *digest, uint32_t h)
{
    digest[0] = (uint8_t)(h >> 24);
    digest[1] = (uint8_t)(h >> 16);
    digest[2] = (uint8_t)(h >> 8);
    digest[3] = (uint8_t)(h);
}

void sha1_get_digest(const sha1_ctx_t *ctx, uint8_t *digest)
{
    sha1_write_word(digest, ctx->h0);
    sha1_write_word(digest + 4, ctx->h1);
    sha1_write_word(digest + 8, ctx->h2);
    sha1_write_word(digest + 12, ctx->h3);
    sha1_write_word(digest + 16, ctx->h4);
}

/* SHA-1 of a message that is exactly two blocks long:
 *   first[0..63]  — first 64 bytes, given whole
 *   tail[0..n-1]  — n bytes that end the data
 * Writes the 20-byte digest into `digest`. Used internally by sha1_hmac for
 * both the inner and outer hash, where the message is always key-pad(64) ||
 * tail. `ctx` is supplied by the caller so it can be a file-static there. */
static void sha1_two_blocks(sha1_ctx_t *ctx, const uint8_t *first,
                            const uint8_t *tail, uint8_t tail_len,
                            uint8_t *digest)
{
    sha1_init(ctx);
    sha1_block(ctx, first);
    /* Second block: tail || 0x80 || zero pad || 64-bit bit-length.
     * tail_len is small enough that the 0x80 terminator always fits. */
    static uint8_t block2[SHA1_BLOCK_SIZE];
    memset(block2, 0, SHA1_BLOCK_SIZE);
    memcpy(block2, tail, tail_len);
    block2[tail_len] = 0x80;
    uint32_t bit_len = (uint32_t)(SHA1_BLOCK_SIZE + tail_len) * 8;
    block2[56] = 0;
    block2[57] = 0;
    block2[58] = 0;
    block2[59] = 0;
    block2[60] = (uint8_t)(bit_len >> 24);
    block2[61] = (uint8_t)(bit_len >> 16);
    block2[62] = (uint8_t)(bit_len >> 8);
    block2[63] = (uint8_t)(bit_len);
    sha1_block(ctx, block2);
    sha1_get_digest(ctx, digest);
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
void sha1_hmac(const uint8_t *key, uint8_t key_len,
               const uint8_t *msg, uint32_t msg_len,
               uint8_t *out)
{

    /* Static: same SRAM-pressure rationale as block2/w above. */
    static uint8_t k_block[SHA1_BLOCK_SIZE];
    /* Static: the SHA-1 state, kept off the stack for the same reason. */
    static sha1_ctx_t ctx;
    memset(k_block, 0, SHA1_BLOCK_SIZE);

    /* RFC 2104 requires hashing keys longer than the 64-byte block first.
     * That cannot occur here: the firmware pre-decodes the secret (raw bytes,
     * see lib/secret/secret.h) and passes it straight from src/main.cpp, so
     * key_len is always <= 20 < 64. Truncation below is a defensive guard
     * only — never reached in TOTP. */
    if (key_len > SHA1_BLOCK_SIZE)
    {
        key_len = SHA1_BLOCK_SIZE;
    }
    memcpy(k_block, key, key_len);

    /* Keep the message short enough that msg || 0x80 || 8-byte length fits
     * the second SHA-1 block (tail_len <= 55 in sha1_two_blocks). TOTP's
     * 8-byte counter and the 20-byte inner digest both satisfy this. */
    if (msg_len > SHA1_BLOCK_SIZE - 9)
    {
        msg_len = SHA1_BLOCK_SIZE - 9;
    }

    /* Inner: H( (K ^ ipad) || m ) */
    for (uint8_t i = 0; i < SHA1_BLOCK_SIZE; i++)
        k_block[i] ^= 0x36;

    static uint8_t inner_digest[SHA1_HASH_SIZE];
    sha1_two_blocks(&ctx, k_block, msg, (uint8_t)msg_len, inner_digest);

    /* Outer: H( (K ^ opad) || inner ) — reuse k_block */
    for (uint8_t i = 0; i < SHA1_BLOCK_SIZE; i++)
    {
        k_block[i] ^= 0x36 ^ 0x5C; /* (K^ipad) ^ ipad ^ opad = K ^ opad */
    }

    sha1_two_blocks(&ctx, k_block, inner_digest, SHA1_HASH_SIZE, out);
}
