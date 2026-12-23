// EA's signatures on the content packages, checked faster.
//
// In EA's index every package has a signature of its checksum (DSA, 1024 bits), and at each start the game checks those of the 1048
// packages it uses. For each OpenSSL raises two numbers of 1024 bits to powers of 160 bits: some 250 long products, 3 seconds
// of every start on the Vita.
//
// The check stays what it is: the same numbers, the same comparison at the end. But the two numbers are always the same, the key's g and
// EA's public key. So their powers are worked out once, for each value of each byte of the exponent, and a power is then
// one product for each byte: 40 in place of 250. The long products are OpenSSL's own (bn_mul_mont).
// Only a yes counts here. Everything else is checked once more by OpenSSL, and what it says counts.
#include "signatures.h"
#include "../core/log.h"
#include <pthread.h>
#include <stdlib.h>
#include <string.h>

typedef struct Big Big;                          // OpenSSL's BIGNUM, only passed on
typedef struct Dsa Dsa;
enum { WORDS = 32, BYTES = 4 * WORDS, SHORT = 20 };                          // a long number; a short one (the exponents), in bytes
typedef uint32_t Long[WORDS];

static struct {
    void (*dsa_numbers)(const Dsa *k, const Big **p, const Big **q, const Big **g);
    void (*dsa_key)(const Dsa *k, const Big **is_public, const Big **is_private);
    int (*bits)(const Big *a);
    Big *(*from_bytes)(const uint8_t *s, int n, Big *to);                    // the big end first
    int (*to_bytes)(const Big *a, uint8_t *to, int n);
    Big *(*from_little)(const uint8_t *s, int n, Big *to);                   // the little end first
    int (*to_little)(const Big *a, uint8_t *to, int n);
    Big *(*inverse)(Big *to, const Big *a, const Big *n, void *room);
    int (*product)(Big *to, const Big *a, const Big *b, const Big *n, void *room);
    int (*rest)(Big *to, const Big *a, const Big *n, void *room);
    Big *(*big)(void);
    void (*drop_big)(Big *a);
    void *(*room)(void);
    void (*drop_room)(void *room);
    int (*mul_mont)(uint32_t *to, const uint32_t *a, const uint32_t *b, const uint32_t *n, const uint32_t *n0, int words);
} ssl;
static const struct { const char *name; void *to; } g_needed[] = {
    { "DSA_get0_pqg", &ssl.dsa_numbers }, { "DSA_get0_key", &ssl.dsa_key }, { "BN_num_bits", &ssl.bits }, { "BN_bin2bn", &ssl.from_bytes },
    { "BN_bn2binpad", &ssl.to_bytes }, { "BN_lebin2bn", &ssl.from_little }, { "BN_bn2lebinpad", &ssl.to_little }, { "BN_mod_inverse", &ssl.inverse },
    { "BN_mod_mul", &ssl.product }, { "BN_nnmod", &ssl.rest }, { "BN_new", &ssl.big }, { "BN_free", &ssl.drop_big }, { "BN_CTX_new", &ssl.room },
    { "BN_CTX_free", &ssl.drop_room }, { "bn_mul_mont", &ssl.mul_mont },
};

typedef int (*Verify)(int type, const uint8_t *digest, int digest_size, const uint8_t *signature, int size, const Dsa *key);
static Verify g_verify;                          // OpenSSL's DSA_verify

// Everything about the key that was asked for last
typedef struct {
    const Dsa *key;
    const Big *q;
    uint8_t q_bytes[SHORT];
    Long p;
    uint32_t n0[2];                              // -1/p, for mul_mont
    void *room;
    Big *n[7];
    Long power[2][SHORT][256];                   // [g or the public key][the byte's place][its value], all times 2^1024
} Key;
static Key *g_key;
static const Dsa *g_asked;                       // the key that was asked for last, so many times in this frame
static unsigned g_times;
static pthread_t g_main;
static bool g_on;

static void mul(const Key *k, Long to, const Long a, const Long b) { ssl.mul_mont(to, a, b, k->p, k->n0, WORDS); }

static bool less(const Long a, const Long b) {
    for (int i = WORDS - 1; i >= 0; i--) if (a[i] != b[i]) return a[i] < b[i];
    return false;
}
static void twice(Long a, const Long p) {        // a = 2a mod p
    uint32_t carry = 0;
    for (int i = 0; i < WORDS; i++) { uint32_t w = a[i]; a[i] = w << 1 | carry; carry = w >> 31; }
    if (!carry && less(a, p)) return;
    uint64_t borrow = 0;
    for (int i = 0; i < WORDS; i++) { uint64_t d = (uint64_t)a[i] - p[i] - borrow; a[i] = (uint32_t)d; borrow = d >> 63; }
}

static void drop_key(void) {
    if (!g_key) return;
    for (int i = 0; i < 7; i++) if (g_key->n[i]) ssl.drop_big(g_key->n[i]);
    if (g_key->room) ssl.drop_room(g_key->room);
    free(g_key);
    g_key = NULL;
}

static bool prepare(const Dsa *key) {
    const Big *p, *q, *base[2];
    ssl.dsa_numbers(key, &p, &q, &base[0]);
    ssl.dsa_key(key, &base[1], NULL);
    if (!p || !q || !base[0] || !base[1] || ssl.bits(p) != 8 * BYTES || ssl.bits(q) != 8 * SHORT) return false;
    Key *k = g_key = calloc(1, sizeof *k);
    if (!k) return false;
    bool ok = (k->room = ssl.room()) != NULL;
    for (int i = 0; i < 7; i++) ok = (k->n[i] = ssl.big()) && ok;
    ok = ok && ssl.to_little(p, (uint8_t *)k->p, BYTES) == BYTES && ssl.to_bytes(q, k->q_bytes, SHORT) == SHORT;
    if (!ok) { drop_key(); return false; }
    k->key = key;
    k->q = q;
    uint64_t low = k->p[0] | (uint64_t)k->p[1] << 32, inverse = low;         // (right for the last 3 bits; each step doubles that)
    for (int i = 0; i < 5; i++) inverse *= 2 - low * inverse;
    k->n0[0] = (uint32_t)-inverse;
    k->n0[1] = (uint32_t)(-inverse >> 32);
    Long shift = { 1 };                          // 2^2048 mod p: times that, a number is in the form that mul() wants
    for (int i = 0; i < 2 * 8 * BYTES; i++) twice(shift, k->p);
    for (int b = 0; b < 2; b++) {
        Long now;
        if (ssl.to_little(base[b], (uint8_t *)now, BYTES) != BYTES) { drop_key(); return false; }
        mul(k, now, now, shift);
        for (int place = 0; place < SHORT; place++) {
            Long *power = k->power[b][place];
            memcpy(power[1], now, BYTES);
            for (int v = 2; v < 256; v++) mul(k, power[v], power[v - 1], now);
            mul(k, now, power[255], now);
        }
    }
    return true;
}

// Is the signature right? false: no, or not to be said here
static bool is_right(Key *k, const uint8_t *digest, const uint8_t *s, int size) {
    // 0x30, the size of the rest, and twice 0x02, a size, a number with the big end first
    uint8_t number[2][SHORT] = {{0}};
    if (size < 8 || s[0] != 0x30 || s[1] != size - 2) return false;
    int at = 2;
    for (int i = 0; i < 2; i++) {
        if (at + 2 > size || s[at] != 0x02) return false;
        int n = s[at + 1];
        const uint8_t *d = &s[at + 2];
        at += 2 + n;
        if (n < 1 || at > size || d[0] & 0x80 || (n > 1 && !d[0] && !(d[1] & 0x80))) return false;             // (in no more bytes than it needs)
        if (!d[0]) { d++; n--; }
        if (n < 1 || n > SHORT) return false;    // (0 isn't allowed)
        memcpy(&number[i][SHORT - n], d, (size_t)n);
        if (memcmp(number[i], k->q_bytes, SHORT) >= 0) return false;
    }
    if (at != size) return false;
    Big *r = k->n[0], *w = k->n[1], *z = k->n[2], *u[2] = { k->n[3], k->n[4] }, *v = k->n[5], *t = k->n[6];
    uint8_t exponent[2][SHORT];
    if (!ssl.from_bytes(number[0], SHORT, r) || !ssl.from_bytes(number[1], SHORT, t) || !ssl.from_bytes(digest, SHORT, z) || !ssl.inverse(w, t, k->q, k->room) ||
        !ssl.product(u[0], z, w, k->q, k->room) || !ssl.product(u[1], r, w, k->q, k->room) ||
        ssl.to_little(u[0], exponent[0], SHORT) != SHORT || ssl.to_little(u[1], exponent[1], SHORT) != SHORT) return false;
    Long now;
    bool any = false;
    for (int b = 0; b < 2; b++) for (int place = 0; place < SHORT; place++) {
        const uint8_t e = exponent[b][place];
        if (!e) continue;
        if (any) mul(k, now, now, k->power[b][place][e]); else memcpy(now, k->power[b][place][e], BYTES);
        any = true;
    }
    if (!any) return false;
    static const Long one = { 1 };
    mul(k, now, now, one);                       // back to its usual form
    uint8_t out[SHORT];
    return ssl.from_little((const uint8_t *)now, BYTES, v) && ssl.rest(t, v, k->q, k->room) && ssl.to_bytes(t, out, SHORT) == SHORT && !memcmp(out, number[0], SHORT);
}

static int verify(int type, const uint8_t *digest, int digest_size, const uint8_t *signature, int size, const Dsa *key) {
    enum { WORTH_IT = 16 };                      // the powers cost as much as 40 checks
    if (g_on && pthread_equal(pthread_self(), g_main) && digest_size == SHORT && digest && signature && key) {
        if (key != g_asked) { g_asked = key; g_times = 0; drop_key(); }
        if (++g_times == WORTH_IT) prepare(key);
        if (g_key && is_right(g_key, digest, signature, size)) return 1;
    }
    return g_verify(type, digest, digest_size, signature, size, key);
}

void signatures_new_frame(void) {
    g_main = pthread_self();
    g_on = g_verify != NULL;
    drop_key();
    g_times = 0;
}

void signatures_apply(const SoModule *m) {
    static const uint32_t code[4] = { 0xe92d4df0u, 0xe28db018u, 0xe24dd010u, 0xe1a07001u };
    void *at = m ? so_symbol(m, "DSA_verify") : NULL;
    bool ok = at && !memcmp(at, code, sizeof code);
    for (size_t i = 0; ok && i < sizeof g_needed / sizeof *g_needed; i++) {
        void *fn = so_symbol(m, g_needed[i].name);
        memcpy(g_needed[i].to, &fn, sizeof fn);
        ok = fn != NULL;
    }
    if (ok) g_verify = (Verify)so_hook_keep((uintptr_t)at, (void *)verify);
    if (g_verify) LOGI("patch", "EA's signatures are checked with prepared powers");
    else LOGW("patch", "EA's signatures are checked the slow way: the library is not the one it was written for");
}
