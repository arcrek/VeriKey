/*
 * Standalone RFC 8032 Ed25519 & RFC 7748 X25519 implementation for VeriKey
 * (ESP-IDF v6.1.1 TF-PSA-Crypto lacks PSA_ECC_FAMILY_TWISTED_EDWARDS).
 *
 * Constant-time field arithmetic over GF(2^255 - 19) using 16x16-bit limbs
 * (TweetNaCl / ref10 curve25519 arithmetic) with SHA-512 from canokey-crypto.
 * Overrides canokey-crypto weak symbols:
 *   K__ed25519_publickey, K__ed25519_sign,
 *   K__ed25519_randomized_sign_init/update/final, K__x25519.
 */

#include <ecc.h>
#include <memzero.h>
#include <rand.h>
#include <sha.h>
#include <stdint.h>
#include <string.h>

typedef int64_t gf[16];

static const gf gf0 = {0};
static const gf gf1 = {1};
static const gf D2_ED = {
    0xf159, 0x26b2, 0x9b94, 0xebd6, 0xb156, 0x8283, 0x149a, 0x00e0,
    0xd130, 0xeef3, 0x80f2, 0x198e, 0xfce7, 0x56df, 0xd9dc, 0x2406
};
static const gf X_BASE = {
    0xd51a, 0x8f25, 0x2d60, 0xc956, 0xa7b2, 0x9525, 0xc760, 0x692c,
    0xdc5c, 0xfdd6, 0xe231, 0xc0a4, 0x53fe, 0xcd6e, 0x36d3, 0x2169
};
static const gf Y_BASE = {
    0x6658, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666,
    0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666, 0x6666
};
static const gf _121665 = {0xDB41, 1};

static void set25519(gf r, const gf a)
{
    for (int i = 0; i < 16; ++i) r[i] = a[i];
}

static void car25519(gf o)
{
    for (int i = 0; i < 16; ++i) {
        o[i] += (1LL << 16);
        int64_t c = o[i] >> 16;
        o[(i + 1) * (i < 15)] += c - 1 + 37 * (c - 1) * (i == 15);
        o[i] -= c << 16;
    }
}

static void sel25519(gf p, gf q, int b)
{
    int64_t c = ~(int64_t)(b - 1);
    for (int i = 0; i < 16; ++i) {
        int64_t t = c & (p[i] ^ q[i]);
        p[i] ^= t;
        q[i] ^= t;
    }
}

static void pack25519(uint8_t *o, const gf n)
{
    gf m, t;
    for (int i = 0; i < 16; ++i) t[i] = n[i];
    car25519(t);
    car25519(t);
    car25519(t);
    for (int j = 0; j < 2; ++j) {
        m[0] = t[0] - 0xffed;
        for (int i = 1; i < 15; ++i) {
            m[i] = t[i] - 0xffff - ((m[i - 1] >> 16) & 1);
            m[i - 1] &= 0xffff;
        }
        m[15] = t[15] - 0x7fff - ((m[14] >> 16) & 1);
        int b = (int)((m[15] >> 16) & 1);
        m[14] &= 0xffff;
        sel25519(t, m, 1 - b);
    }
    for (int i = 0; i < 16; ++i) {
        o[2 * i] = (uint8_t)(t[i] & 0xff);
        o[2 * i + 1] = (uint8_t)(t[i] >> 8);
    }
}

static void unpack25519(gf o, const uint8_t *n)
{
    for (int i = 0; i < 16; ++i) {
        o[i] = (int64_t)n[2 * i] + ((int64_t)n[2 * i + 1] << 8);
    }
    o[15] &= 0x7fff;
}

static void A(gf o, const gf a, const gf b)
{
    for (int i = 0; i < 16; ++i) o[i] = a[i] + b[i];
}

static void Z(gf o, const gf a, const gf b)
{
    for (int i = 0; i < 16; ++i) o[i] = a[i] - b[i];
}

static void M(gf o, const gf a, const gf b)
{
    int64_t t[31] = {0};
    for (int i = 0; i < 16; ++i) {
        for (int j = 0; j < 16; ++j) {
            t[i + j] += a[i] * b[j];
        }
    }
    for (int i = 0; i < 15; ++i) t[i] += 38 * t[i + 16];
    for (int i = 0; i < 16; ++i) o[i] = t[i];
    car25519(o);
    car25519(o);
}

static void S(gf o, const gf a)
{
    M(o, a, a);
}

static void inv25519(gf o, const gf i)
{
    gf c;
    set25519(c, i);
    for (int a = 253; a >= 0; --a) {
        S(c, c);
        if (a != 2 && a != 4) M(c, c, i);
    }
    set25519(o, c);
}

static void add_pt(gf p[4], gf q[4])
{
    gf a, b, c, d, t, e, f, g, h;
    Z(a, p[1], p[0]);
    Z(t, q[1], q[0]);
    M(a, a, t);
    A(b, p[0], p[1]);
    A(t, q[0], q[1]);
    M(b, b, t);
    M(c, p[3], q[3]);
    M(c, c, D2_ED);
    M(d, p[2], q[2]);
    A(d, d, d);
    Z(e, b, a);
    Z(f, d, c);
    A(g, d, c);
    A(h, b, a);
    M(p[0], e, f);
    M(p[1], h, g);
    M(p[2], g, f);
    M(p[3], e, h);
}

static void cswap_pt(gf p[4], gf q[4], uint8_t b)
{
    for (int i = 0; i < 4; ++i) sel25519(p[i], q[i], b);
}

static void pack_pt(uint8_t r[32], gf p[4])
{
    gf tx, ty, zi;
    inv25519(zi, p[2]);
    M(tx, p[0], zi);
    M(ty, p[1], zi);
    pack25519(r, ty);
    uint8_t xbuf[32];
    pack25519(xbuf, tx);
    r[31] ^= (uint8_t)((xbuf[0] & 1) << 7);
}

static void scalarmult_pt(gf p[4], gf q[4], const uint8_t s[32])
{
    set25519(p[0], gf0);
    set25519(p[1], gf1);
    set25519(p[2], gf1);
    set25519(p[3], gf0);
    for (int i = 255; i >= 0; --i) {
        uint8_t b = (s[i / 8] >> (i & 7)) & 1;
        cswap_pt(p, q, b);
        add_pt(q, p);
        add_pt(p, p);
        cswap_pt(p, q, b);
    }
}

static void scalarbase_pt(gf p[4], const uint8_t s[32])
{
    gf q[4];
    set25519(q[0], X_BASE);
    set25519(q[1], Y_BASE);
    set25519(q[2], gf1);
    M(q[3], X_BASE, Y_BASE);
    scalarmult_pt(p, q, s);
}

/* Group order L = 2^252 + 27742317777372353535851937790883648493 */
static const uint64_t L_ORDER[32] = {
    0xed, 0xd3, 0xf5, 0x5c, 0x1a, 0x63, 0x12, 0x58,
    0xd6, 0x9c, 0xf7, 0xa2, 0xde, 0xf9, 0xde, 0x14,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x10
};

static void modL(uint8_t *r, int64_t x[64])
{
    for (int i = 63; i >= 32; --i) {
        int64_t carry = 0;
        int j;
        for (j = i - 32; j < i - 12; ++j) {
            x[j] += carry - 16 * x[i] * (int64_t)L_ORDER[j - (i - 32)];
            carry = (x[j] + 128) >> 8;
            x[j] -= carry << 8;
        }
        x[j] += carry;
        x[i] = 0;
    }
    int64_t carry = 0;
    for (int j = 0; j < 32; ++j) {
        x[j] += carry - (x[31] >> 4) * (int64_t)L_ORDER[j];
        carry = x[j] >> 8;
        x[j] &= 255;
    }
    for (int j = 0; j < 32; ++j) {
        x[j] -= carry * (int64_t)L_ORDER[j];
    }
    for (int i = 0; i < 32; ++i) {
        x[i + 1] += x[i] >> 8;
        r[i] = (uint8_t)(x[i] & 255);
    }
}

static void reduce_scalar(uint8_t r[64])
{
    int64_t x[64];
    for (int i = 0; i < 64; ++i) x[i] = (int64_t)r[i];
    for (int i = 0; i < 64; ++i) r[i] = 0;
    modL(r, x);
}

/* Strong overrides of canokey-crypto weak Ed25519 / X25519 symbols */

/* Anchor symbol called by verikey_crypto_init() so the archive linker always
 * extracts ed25519_standalone.c.obj to override weak K__ed25519_* / K__x25519
 * stubs in canokey-crypto/src/ecc.c. */
void verikey_ed25519_link_anchor(void) {}

void K__ed25519_publickey(const K__ed25519_secret_key sk, K__ed25519_public_key pk)
{
    uint8_t h[64];
    gf p[4];
    sha512_raw(sk, 32, h);
    h[0] &= 248;
    h[31] &= 127;
    h[31] |= 64;
    scalarbase_pt(p, h);
    pack_pt(pk, p);
    memzero(h, sizeof(h));
}

void K__ed25519_sign(const unsigned char *m, size_t mlen,
                     const K__ed25519_secret_key sk,
                     const K__ed25519_public_key pk,
                     K__ed25519_signature rs)
{
    uint8_t d[64], r_hash[64], hram[64];
    sha512_ctx_t ctx;
    gf p[4];

    sha512_raw(sk, 32, d);
    d[0] &= 248;
    d[31] &= 127;
    d[31] |= 64;

    /* r = SHA512(d[32..63] || m) mod L */
    sha512_init(&ctx);
    sha512_update(&ctx, d + 32, 32);
    if (mlen > 0) sha512_update(&ctx, m, mlen);
    sha512_final(&ctx, r_hash);
    reduce_scalar(r_hash);

    /* R = r * B */
    scalarbase_pt(p, r_hash);
    pack_pt(rs, p);

    /* k = SHA512(R || pk || m) mod L */
    sha512_init(&ctx);
    sha512_update(&ctx, rs, 32);
    sha512_update(&ctx, pk, 32);
    if (mlen > 0) sha512_update(&ctx, m, mlen);
    sha512_final(&ctx, hram);
    reduce_scalar(hram);

    /* S = (r + k * s) mod L */
    int64_t x[64] = {0};
    for (int i = 0; i < 32; ++i) x[i] = (int64_t)r_hash[i];
    for (int i = 0; i < 32; ++i) {
        for (int j = 0; j < 32; ++j) {
            x[i + j] += (int64_t)hram[i] * (int64_t)d[j];
        }
    }
    modL(rs + 32, x);

    memzero(&ctx, sizeof(ctx));
    memzero(d, sizeof(d));
    memzero(r_hash, sizeof(r_hash));
    memzero(hram, sizeof(hram));
    memzero(x, sizeof(x));
}

int K__ed25519_randomized_sign_init(ed25519_randomized_sign_state_t *state,
                                    const K__ed25519_secret_key sk,
                                    const K__ed25519_public_key pk)
{
    static const uint8_t domain[] = "VeriKey Ed25519 randomized nonce v1";
    uint8_t digest[64];
    uint8_t prefix[32];
    uint8_t rnd[64];
    gf p[4];

    if (state == NULL || sk == NULL || pk == NULL) return -1;
    memzero(state, sizeof(*state));

    sha512_raw(sk, 32, digest);
    digest[0] &= 248;
    digest[31] &= 127;
    digest[31] |= 64;
    memcpy(state->scalar, digest, 32);
    memcpy(prefix, digest + 32, 32);

    bool nonzero = false;
    do {
        random_buffer(rnd, sizeof(rnd));
        sha512_init(&state->hash);
        sha512_update(&state->hash, domain, sizeof(domain) - 1);
        sha512_update(&state->hash, prefix, 32);
        sha512_update(&state->hash, pk, 32);
        sha512_update(&state->hash, rnd, sizeof(rnd));
        sha512_final(&state->hash, digest);
        reduce_scalar(digest);
        nonzero = false;
        for (int i = 0; i < 32; ++i) {
            if (digest[i] != 0) nonzero = true;
        }
    } while (!nonzero);

    memcpy(state->nonce, digest, 32);
    scalarbase_pt(p, state->nonce);
    pack_pt(state->encoded_r, p);

    sha512_init(&state->hash);
    sha512_update(&state->hash, state->encoded_r, 32);
    sha512_update(&state->hash, pk, 32);
    state->active = 1;

    memzero(digest, sizeof(digest));
    memzero(prefix, sizeof(prefix));
    memzero(rnd, sizeof(rnd));
    return 0;
}

int K__ed25519_randomized_sign_update(ed25519_randomized_sign_state_t *state,
                                      const uint8_t *data, size_t len)
{
    if (state == NULL || !state->active || (data == NULL && len != 0)) return -1;
    if (len > 0) sha512_update(&state->hash, data, len);
    return 0;
}

int K__ed25519_randomized_sign_final(ed25519_randomized_sign_state_t *state,
                                     K__ed25519_signature sig)
{
    uint8_t hram[64];
    int64_t x[64] = {0};

    if (state == NULL || sig == NULL || !state->active) return -1;

    sha512_final(&state->hash, hram);
    reduce_scalar(hram);

    for (int i = 0; i < 32; ++i) x[i] = (int64_t)state->nonce[i];
    for (int i = 0; i < 32; ++i) {
        for (int j = 0; j < 32; ++j) {
            x[i + j] += (int64_t)hram[i] * (int64_t)state->scalar[j];
        }
    }
    memcpy(sig, state->encoded_r, 32);
    modL(sig + 32, x);

    memzero(hram, sizeof(hram));
    memzero(x, sizeof(x));
    memzero(state, sizeof(*state));
    return 0;
}

/*
 * X25519 Montgomery ladder (canokey-crypto convention: big-endian inputs/outputs).
 */
void K__x25519(K__x25519_key shared_secret,
               const K__x25519_key private_key,
               const K__x25519_key public_key)
{
    uint8_t z[32], p_le[32], out_le[32];
    for (int i = 0; i < 32; ++i) {
        z[i] = private_key[31 - i];
        p_le[i] = public_key[31 - i];
    }
    z[0] &= 248;
    z[31] &= 127;
    z[31] |= 64;

    gf x, a, b, c, d, e, f;
    unpack25519(x, p_le);
    set25519(a, gf1);
    set25519(b, x);
    set25519(c, gf0);
    set25519(d, gf1);

    for (int i = 254; i >= 0; --i) {
        int bit = (z[i >> 3] >> (i & 7)) & 1;
        sel25519(a, b, bit);
        sel25519(c, d, bit);
        A(e, a, c);
        Z(a, a, c);
        A(c, b, d);
        Z(b, b, d);
        S(d, e);
        S(f, a);
        M(a, c, a);
        M(c, b, e);
        A(e, a, c);
        Z(a, a, c);
        S(b, a);
        Z(c, d, f);
        M(a, c, _121665);
        A(a, a, d);
        M(c, c, a);
        M(a, d, f);
        M(d, b, x);
        S(b, e);
        sel25519(a, b, bit);
        sel25519(c, d, bit);
    }

    inv25519(c, c);
    M(a, a, c);
    pack25519(out_le, a);

    for (int i = 0; i < 32; ++i) {
        shared_secret[i] = out_le[31 - i];
    }

    memzero(z, sizeof(z));
    memzero(p_le, sizeof(p_le));
    memzero(out_le, sizeof(out_le));
}
