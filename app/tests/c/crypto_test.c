/* SPDX-License-Identifier: MPL-2.0 */
/* crypto.c against known answers: SHA-256 / SHA-512 (FIPS 180 examples), Ed25519 (RFC 8032 section 7.1 tests 1-3), and
 * signatures the loop hub's dev key made (tests/c/crypto_vectors.h, tools/sign_vectors.mjs), each flipped too.
 *   cc -O2 -o build/crypto_test tests/c/crypto_test.c && build/crypto_test */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include "../../crypto.c"
#include "crypto_vectors.h"

static int fails;
static void hex(const char *h, uint8_t *o, size_t n) { size_t i; for (i = 0; i < n; i++) { unsigned v; sscanf(h + 2 * i, "%2x", &v); o[i] = (uint8_t)v; } }
static void check(const char *name, int ok) { printf("%s %s\n", ok ? "  ok  " : "FAIL  ", name); if (!ok) fails++; }
static int verify(const uint8_t *sig, const uint8_t *pk, const uint8_t *m, uint32_t n, int *steps)
{
    static ed_verify_t v;
    int r;
    *steps = 0;
    if (ed_verify_begin(&v, sig, pk, m, n)) return -1;
    while ((r = ed_verify_step(&v)) == 0) (*steps)++;
    return r;
}

int main(void)
{
    uint8_t d[64], want[64], pk[32], sig[64], msg[1100];
    sha256_t s;
    int steps, i, k;
    sha256_init(&s); sha256_add(&s, "abc", 3); sha256_end(&s, d);
    hex("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", want, 32);
    check("sha256 abc", !memcmp(d, want, 32));
    sha256_init(&s); for (i = 0; i < 1000000; i += 1000) { memset(msg, 'a', 1000); sha256_add(&s, msg, 1000); } sha256_end(&s, d);
    hex("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0", want, 32);
    check("sha256 a x 1e6 (in pieces)", !memcmp(d, want, 32));
    sha512_3(d, (const uint8_t *)"abc", 3, 0, 0, 0, 0);
    hex("ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f", want, 64);
    check("sha512 abc", !memcmp(d, want, 64));
    sha512_3(d, (const uint8_t *)"abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu", 50,
             (const uint8_t *)"abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopqklmnopqrlmnopqrsmnopqrstnopqrstu" + 50, 62, 0, 0);
    hex("8e959b75dae313da8cf4f72814fc143f8f7779c6eb9f7fa17299aeadb6889018501d289e4900f7e4331b99dec4b5433ac7d329eeb6dd26545e96e55b874be909", want, 64);
    check("sha512 two-block (pieces)", !memcmp(d, want, 64));
    /* RFC 8032 7.1 */
    hex("d75a980182b10ab7d54bfed3c964073a0ee172f3daa62325af021a68f707511a", pk, 32);
    hex("e5564300c360ac729086e2cc806e828a84877f1eb8e5d974d873e065224901555fb8821590a33bacc61e39701cf9b46bd25bf5f0595bbe24655141438e7a100b", sig, 64);
    check("ed25519 rfc8032 test 1", verify(sig, pk, msg, 0, &steps) == 1);
    printf("        (%d steps)\n", steps);
    hex("3d4017c3e843895a92b70aa74d1b7ebc9c982ccf2ec4968cc0cd55f12af4660c", pk, 32);
    hex("92a009a9f0d4cab8720e820b5f642540a2b27b5416503f8fb3762223ebdb69da085ac1e43e15996e458f3613d0f11d8c387b2eaeb4302aeeb00d291612bb0c00", sig, 64);
    msg[0] = 0x72;
    check("ed25519 rfc8032 test 2", verify(sig, pk, msg, 1, &steps) == 1);
    msg[0] = 0x73;
    check("ed25519 test 2, the message changed: refused", verify(sig, pk, msg, 1, &steps) == -1);
    hex("fc51cd8e6218a1a38da47ed00230f0580816ed13ba3303ac5deb911548908025", pk, 32);
    hex("6291d657deec24024827e69c3abe01a30ce548a284743a445e3680d7db5ac3ac18ff9b538d16f290ae67f760984dc6594a7c15e9716ed28dc027beceea1ec40a", sig, 64);
    msg[0] = 0xaf; msg[1] = 0x82;
    check("ed25519 rfc8032 test 3", verify(sig, pk, msg, 2, &steps) == 1);
    for (k = 0; k < (int)(sizeof DEV_VECTORS / sizeof DEV_VECTORS[0]); k++) {
        uint32_t n = (uint32_t)strlen(DEV_VECTORS[k].msg) / 2u;
        char name[80];
        hex(DEV_PUB, pk, 32);
        hex(DEV_VECTORS[k].sig, sig, 64);
        hex(DEV_VECTORS[k].msg, msg, n);
        snprintf(name, sizeof name, "dev key vector %d (%u bytes)", k, (unsigned)n);
        check(name, verify(sig, pk, msg, n, &steps) == 1);
        sig[k % 64] ^= 1;
        snprintf(name, sizeof name, "dev key vector %d, signature bit flipped: refused", k);
        check(name, verify(sig, pk, msg, n, &steps) != 1);
        sig[k % 64] ^= 1;
        if (n) { msg[k % n] ^= 0x10; snprintf(name, sizeof name, "dev key vector %d, message changed: refused", k); check(name, verify(sig, pk, msg, n, &steps) != 1); }
    }
    printf(fails ? "crypto: %d FAILED\n" : "crypto: all passed\n", fails);
    return fails != 0;
}
