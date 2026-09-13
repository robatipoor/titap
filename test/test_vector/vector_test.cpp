/*
 * vector_test.cpp — RFC 6238 conformance test for the TOTP stack.
 *
 * Compiles with a desktop C++ compiler (no Arduino dependencies):
 *
 *     g++ -O2 -I lib/sha1 -I lib/totp test/test_vector/vector_test.cpp \
 *         lib/sha1/sha1.cpp lib/totp/totp.cpp -o /tmp/vtest && /tmp/vtest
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
    /* RFC 6238 test key (ASCII) */
    const char *rfc_key_text = "12345678901234567890";
    uint8_t key[20];
    memcpy(key, rfc_key_text, 20);

    /* {unix time, expected 6-digit code} — RFC 6238 Appendix B. */
    struct test_case_t
    {
        uint32_t t;
        uint32_t want;
    };
    test_case_t cases[] = {
        {59, 287082},
        {1111111109, 81804},
        {1111111111, 50471},
        {1234567890, 5924},
        {2000000000, 279037},
    };

    int fails = 0;
    for (test_case_t &c : cases)
    {
        uint32_t got = totp_compute(key, sizeof(key), c.t);
        char got_str[7], want_str[7];
        totp_format(got, got_str);
        totp_format(c.want, want_str);
        bool ok = got == c.want;
        if (!ok)
            fails++;
        printf("T=%10u  got=%s  want=%s  %s\n", c.t, got_str, want_str,
               ok ? "PASS" : "FAIL");
    }

    /* Long-key sanity: HMAC with a 70-byte key must not overflow the
     * two-block buffers (guarded in sha1_hmac). Just must not crash. */
    uint8_t big_key[70];
    memset(big_key, 0xAB, sizeof(big_key));
    uint8_t mac[SHA1_HASH_SIZE];
    sha1_hmac(big_key, sizeof(big_key), (const uint8_t *)"counter", 7, mac);
    printf("sha1_hmac(70-byte key) ran without overflow\n");

    printf(fails == 0 ? "\nALL PASS\n" : "\nFAILURES: %d\n", fails);
    return fails;
}
