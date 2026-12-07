/* Host-side smoke test for the DUCO-S1A core (duco_core.h).
 *   ./host_test          -> built-in checks, exit code = number of failures
 *   ./host_test --hash   -> reads "prevHash nonce" lines on stdin and prints the
 *                           SHA1 digest (smoke_test.py cross-checks with hashlib)
 */
#include <stdio.h>
#include <string.h>
#include "../duco_core.h"

static int fails = 0;
#define CHECK(cond, msg) do { if (cond) printf("ok:   %s\n", msg); \
                              else { printf("FAIL: %s\n", msg); fails++; } } while (0)

static int hash_mode(void) {
    char prev[64]; unsigned long nonce;
    while (scanf("%63s %lu", prev, &nonce) == 2) {
        uint32_t h[5];
        ducos1a_hash(prev, (uint32_t)nonce, h);
        printf("%08x%08x%08x%08x%08x\n", h[0], h[1], h[2], h[3], h[4]);
    }
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1 && !strcmp(argv[1], "--hash")) return hash_mode();

    /* Same vector ch32.py / AVR_Miner.py send as their start-up test */
    const char *prev = "ba29a15896fd2d792d5c4b60668bf2b9feebc51d";
    const char *exp  = "d0beba883d7e8cd119ea2b0e09b78f60f29e0968";
    uint32_t target[5], nonce = 0;
    char buf[40];

    hex_to_words(exp, target);
    CHECK(target[0] == 0xd0beba88u && target[1] == 0x3d7e8cd1u &&
          target[2] == 0x19ea2b0eu && target[3] == 0x09b78f60u &&
          target[4] == 0xf29e0968u, "hex_to_words parses lowercase digest");

    hex_to_words("D0BEBA883D7E8CD119EA2B0E09B78F60F29E0968", target);
    CHECK(target[0] == 0xd0beba88u && target[4] == 0xf29e0968u,
          "hex_to_words parses uppercase digest");

    /* start-up test: difficulty 10 -> maxNonce 1001 -> expected nonce 50 */
    hex_to_words(exp, target);
    CHECK(ducos1a_mine(prev, target, 10u * 100u + 1u, &nonce) == 1 && nonce == 50u,
          "start-up test finds nonce 50");

    /* not found must be reported as failure (main.c then sends 0) */
    nonce = 777;
    CHECK(ducos1a_mine(prev, target, 50u, &nonce) == 0 && nonce == 777u,
          "search below the answer reports not-found");

    /* decimal conversion edge cases */
    static const uint32_t vals[] = {0u, 9u, 10u, 99u, 100u, 12345u, 999999999u,
                                    1000000000u, 4294967295u};
    static const char *strs[] = {"0", "9", "10", "99", "100", "12345", "999999999",
                                 "1000000000", "4294967295"};
    int dec_ok = 1;
    for (unsigned i = 0; i < sizeof vals / sizeof vals[0]; i++) {
        memset(buf, 0, sizeof buf);
        uint8_t n = uint32_to_dec_fast(vals[i], buf);
        if (n != strlen(strs[i]) || memcmp(buf, strs[i], n)) dec_ok = 0;
    }
    CHECK(dec_ok, "uint32_to_dec_fast edge cases (0, 9, 10, ..., 2^32-1)");

    /* binary encoding used on the wire */
    struct { uint32_t v; const char *s; } bin[] = {
        {0, "0"}, {1, "1"}, {50, "110010"}, {1000000, "11110100001001000000"},
        {4294967295u, "11111111111111111111111111111111"}};
    int bin_ok = 1;
    for (unsigned i = 0; i < sizeof bin / sizeof bin[0]; i++) {
        memset(buf, 0, sizeof buf);
        uint8_t n = duco_binary_str(bin[i].v, buf);
        if (n != strlen(bin[i].s) || memcmp(buf, bin[i].s, n)) bin_ok = 0;
    }
    CHECK(bin_ok, "duco_binary_str (nonce 50 -> 110010)");

    printf(fails ? "\n%d check(s) FAILED\n" : "\nall host checks passed\n", fails);
    return fails;
}
