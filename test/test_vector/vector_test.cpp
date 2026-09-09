/*
 * vector_test.cpp — RFC 6238 conformance test for the TOTP stack.
 *
 * Compiles with a desktop C++ compiler (no Arduino dependencies):
 *
 *     g++ -O2 -I lib/SHA1 -I lib/TOTP test/test_vector/vector_test.cpp \
 *         lib/SHA1/sha1.cpp lib/TOTP/totp.cpp -o /tmp/vtest && /tmp/vtest
 *
 * Every TOTP implementation in the world must produce these exact codes for
 * the ASCII key "12345678901234567890" (RFC 6238 Appendix B, SHA-1 column).
 * If any row FAILs, the crypto is wrong — debug it before touching hardware.
 */
#include "sha1.h"
#include "totp.h"

#include <cstdio>
#include <cstring>

int main()
{
    const char *k = "12345678901234567890"; /* RFC 6238 test key (ASCII) */
    uint8_t key[20];
    memcpy(key, k, 20);

    /* {unix time, expected 6-digit code} — RFC 6238 Appendix B. */
    struct TestCase
    {
        uint32_t t;
        uint32_t want;
    };
    TestCase cases[] = {
        {59, 287082},
        {1111111109, 81804},
        {1111111111, 50471},
        {1234567890, 5924},
        {2000000000, 279037},
    };

    int fails = 0;
    for (TestCase &c : cases)
    {
        uint32_t got = TOTP::compute(key, sizeof(key), c.t);
        char gotStr[7], wantStr[7];
        TOTP::format(got, gotStr);
        TOTP::format(c.want, wantStr);
        bool ok = got == c.want;
        if (!ok)
            fails++;
        printf("T=%10u  got=%s  want=%s  %s\n", c.t, gotStr, wantStr,
               ok ? "PASS" : "FAIL");
    }

    /* Long-key sanity: HMAC with a 70-byte key must not overflow the
     * two-block buffers (guarded in hmac_sha1). Just must not crash. */
    uint8_t bigKey[70];
    memset(bigKey, 0xAB, sizeof(bigKey));
    uint8_t mac[SHA1_HASH_SIZE];
    hmac_sha1(bigKey, sizeof(bigKey), (const uint8_t *)"counter", 7, mac);
    printf("hmac_sha1(70-byte key) ran without overflow\n");

    printf(fails == 0 ? "\nALL PASS\n" : "\nFAILURES: %d\n", fails);
    return fails;
}