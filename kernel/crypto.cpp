// DONOS 密码学原语: SHA-256 / HMAC / HKDF / AES-128-GCM / X25519
#include "donos.h"

namespace crypto {

// ---------------- SHA-256 ----------------
static const uint32_t K256[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
};

static inline uint32_t rotr(uint32_t x, int n) { return (x >> n) | (x << (32 - n)); }

struct Sha256 {
    uint32_t h[8];
    uint64_t len;
    uint8_t buf[64];
    int n;
};

static void sha256_init(Sha256 *s) {
    s->h[0]=0x6a09e667; s->h[1]=0xbb67ae85; s->h[2]=0x3c6ef372; s->h[3]=0xa54ff53a;
    s->h[4]=0x510e527f; s->h[5]=0x9b05688c; s->h[6]=0x1f83d9ab; s->h[7]=0x5be0cd19;
    s->len = 0; s->n = 0;
}

static void sha256_block(Sha256 *s, const uint8_t *p) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t)p[i*4] << 24) | ((uint32_t)p[i*4+1] << 16) |
               ((uint32_t)p[i*4+2] << 8) | p[i*4+3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr(w[i-15],7) ^ rotr(w[i-15],18) ^ (w[i-15] >> 3);
        uint32_t s1 = rotr(w[i-2],17) ^ rotr(w[i-2],19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    uint32_t a=s->h[0],b=s->h[1],c=s->h[2],d=s->h[3],e=s->h[4],f=s->h[5],g=s->h[6],h=s->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = rotr(e,6) ^ rotr(e,11) ^ rotr(e,25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + S1 + ch + K256[i] + w[i];
        uint32_t S0 = rotr(a,2) ^ rotr(a,13) ^ rotr(a,22);
        uint32_t mj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + mj;
        h=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
    }
    s->h[0]+=a; s->h[1]+=b; s->h[2]+=c; s->h[3]+=d;
    s->h[4]+=e; s->h[5]+=f; s->h[6]+=g; s->h[7]+=h;
}

static void sha256_update(Sha256 *s, const void *data, int len) {
    const uint8_t *p = (const uint8_t *)data;
    s->len += (uint64_t)len;
    while (len > 0) {
        int take = 64 - s->n;
        if (take > len) take = len;
        memcpy(s->buf + s->n, p, take);
        s->n += take; p += take; len -= take;
        if (s->n == 64) { sha256_block(s, s->buf); s->n = 0; }
    }
}

static void sha256_final(Sha256 *s, uint8_t out[32]) {
    uint64_t bits = s->len * 8;
    uint8_t pad = 0x80;
    sha256_update(s, &pad, 1);
    uint8_t z = 0;
    while (s->n != 56) sha256_update(s, &z, 1);
    uint8_t lenb[8];
    for (int i = 0; i < 8; i++) lenb[i] = (uint8_t)(bits >> (56 - i * 8));
    sha256_update(s, lenb, 8);
    for (int i = 0; i < 8; i++) {
        out[i*4] = (uint8_t)(s->h[i] >> 24);
        out[i*4+1] = (uint8_t)(s->h[i] >> 16);
        out[i*4+2] = (uint8_t)(s->h[i] >> 8);
        out[i*4+3] = (uint8_t)(s->h[i]);
    }
}

void sha256(const void *data, int len, uint8_t out[32]) {
    Sha256 s; sha256_init(&s); sha256_update(&s, data, len); sha256_final(&s, out);
}

// ---------------- HMAC-SHA256 ----------------
void hmac_sha256(const uint8_t *key, int klen, const uint8_t *msg, int mlen, uint8_t out[32]) {
    uint8_t k[64]; memset(k, 0, 64);
    if (klen > 64) sha256(key, klen, k);
    else memcpy(k, key, klen);
    uint8_t ipad[64], opad[64];
    for (int i = 0; i < 64; i++) { ipad[i] = k[i] ^ 0x36; opad[i] = k[i] ^ 0x5c; }
    uint8_t inner[32];
    Sha256 s; sha256_init(&s);
    sha256_update(&s, ipad, 64); sha256_update(&s, msg, mlen); sha256_final(&s, inner);
    sha256_init(&s);
    sha256_update(&s, opad, 64); sha256_update(&s, inner, 32); sha256_final(&s, out);
}

// ---------------- HKDF-SHA256 ----------------
void hkdf_extract(const uint8_t *salt, int slen, const uint8_t *ikm, int ilen, uint8_t out[32]) {
    uint8_t zero[32] = {0};
    if (!salt || slen == 0) hmac_sha256(zero, 32, ikm, ilen, out);
    else hmac_sha256(salt, slen, ikm, ilen, out);
}

void hkdf_expand(const uint8_t *prk, const uint8_t *info, int ilen, uint8_t *out, int olen) {
    uint8_t t[32]; int tlen = 0, pos = 0; uint8_t counter = 1;
    while (pos < olen) {
        uint8_t buf[32 + 256 + 1];
        int n = 0;
        if (tlen) { memcpy(buf, t, tlen); n = tlen; }
        if (info && ilen) { memcpy(buf + n, info, ilen); n += ilen; }
        buf[n++] = counter++;
        hmac_sha256(prk, 32, buf, n, t);
        tlen = 32;
        int take = olen - pos; if (take > 32) take = 32;
        memcpy(out + pos, t, take);
        pos += take;
    }
}

} // namespace crypto
