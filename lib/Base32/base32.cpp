/*
 * base32.cpp — RFC 4648 Base32 decoder.
 *
 * We decode incrementally: every 5 input bits we accumulate into a byte
 * buffer; once 8 bits are ready, we emit a byte. No padding lookup table
 * is needed — leftover bits at the end are simply discarded (they are
 * guaranteed by the spec to be zero).
 */
#include "base32.h"

static int8_t b32_val(char c)
{
    if (c >= 'A' && c <= 'Z')
        return c - 'A'; /*  0..25 */
    if (c >= 'a' && c <= 'z')
        return c - 'a'; /*  0..25 */
    if (c >= '2' && c <= '7')
        return c - '2' + 26; /* 26..31 */
    return -1;
}

int Base32::decode(const char *encoded, uint8_t *out, uint8_t maxOut)
{
    uint32_t buffer = 0;
    uint8_t bitsLeft = 0;
    uint8_t outLen = 0;

    while (*encoded)
    {
        char c = *encoded++;
        if (c == '=' || c == ' ' || c == '-' || c == '_' || c == '\t' || c == '\n' || c == '\r')
        {
            continue;
        }

        int8_t v = b32_val(c);
        if (v < 0)
            return -1;

        buffer = (buffer << 5) | (uint8_t)v;
        bitsLeft += 5;

        if (bitsLeft >= 8)
        {
            bitsLeft -= 8;
            if (outLen >= maxOut)
                return -1;
            out[outLen++] = (uint8_t)((buffer >> bitsLeft) & 0xFF);
        }
    }

    return outLen;
}
