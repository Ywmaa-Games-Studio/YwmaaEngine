#include "tools/apk_sign.h"

#include "core/logger.h"
#include "core/ymemory.h"
#include "io/filesystem.h"
#include "io/vfs_pak.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void set_err(char* out_error, u64 error_size, const char* fmt, ...) {
    if (!out_error || !error_size) return;
    va_list args;
    va_start(args, fmt);
    vsnprintf(out_error, (size_t)error_size, fmt, args);
    va_end(args);
}

static u16 rd_le16(const u8* p) {
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}

static u32 rd_le32(const u8* p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static u64 rd_le64(const u8* p) {
    return (u64)rd_le32(p) | ((u64)rd_le32(p + 4) << 32);
}

static void wr_le16(u8* p, u16 v) {
    p[0] = (u8)(v & 0xFFu);
    p[1] = (u8)((v >> 8) & 0xFFu);
}

static void wr_le32(u8* p, u32 v) {
    p[0] = (u8)(v & 0xFFu);
    p[1] = (u8)((v >> 8) & 0xFFu);
    p[2] = (u8)((v >> 16) & 0xFFu);
    p[3] = (u8)((v >> 24) & 0xFFu);
}

static void wr_le64(u8* p, u64 v) {
    wr_le32(p, (u32)(v & 0xFFFFFFFFULL));
    wr_le32(p + 4, (u32)((v >> 32) & 0xFFFFFFFFULL));
}

//START Growable byte buffer
typedef struct BYTE_BUF {
    u8* data;
    u64 len;
    u64 cap;
} BYTE_BUF;

static void bb_free(BYTE_BUF* b) {
    if (b->data) yfree(b->data);
    b->data = 0;
    b->len = b->cap = 0;
}

static b8 bb_reserve(BYTE_BUF* b, u64 extra) {
    if (b->len + extra <= b->cap) return true;
    u64 new_cap = b->cap ? b->cap * 2u : 256u;
    while (new_cap < b->len + extra) new_cap *= 2u;
    u8* next = yallocate_aligned(new_cap, 16, MEMORY_TAG_RESOURCE);
    if (!next) return false;
    if (b->len) memcpy(next, b->data, (size_t)b->len);
    if (b->data) yfree(b->data);
    b->data = next;
    b->cap = new_cap;
    return true;
}

static b8 bb_append(BYTE_BUF* b, const void* src, u64 size) {
    if (!size) return true;
    if (!bb_reserve(b, size)) return false;
    memcpy(b->data + b->len, src, (size_t)size);
    b->len += size;
    return true;
}

static b8 bb_append_u8(BYTE_BUF* b, u8 v) {
    return bb_append(b, &v, 1);
}

static b8 bb_append_le16(BYTE_BUF* b, u16 v) {
    u8 t[2];
    wr_le16(t, v);
    return bb_append(b, t, 2);
}

static b8 bb_append_le32(BYTE_BUF* b, u32 v) {
    u8 t[4];
    wr_le32(t, v);
    return bb_append(b, t, 4);
}

static b8 bb_append_le64(BYTE_BUF* b, u64 v) {
    u8 t[8];
    wr_le64(t, v);
    return bb_append(b, t, 8);
}

static b8 bb_append_prefixed(BYTE_BUF* b, const void* src, u64 size) {
    return bb_append_le32(b, (u32)size) && bb_append(b, src, size);
}

static b8 bb_append_zeros(BYTE_BUF* b, u64 count) {
    if (!count) return true;
    if (!bb_reserve(b, count)) return false;
    memset(b->data + b->len, 0, (size_t)count);
    b->len += count;
    return true;
}
//END Growable byte buffer

//START SHA-256 (FIPS 180-4)
typedef struct SHA256_CTX {
    u32 h[8];
    u64 total_len;
    u32 buf_len;
    u8 buf[64];
} SHA256_CTX;

static const u32 s_sha256_k[64] = {
    0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
    0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
    0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
    0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
    0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
    0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
    0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
    0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u,
};

static u32 rotr32(u32 x, u32 n) {
    return (x >> n) | (x << (32u - n));
}

static void sha256_compress(SHA256_CTX* ctx, const u8 block[64]) {
    u32 w[64];
    for (u32 i = 0; i < 16; ++i) {
        w[i] = ((u32)block[i * 4] << 24) | ((u32)block[i * 4 + 1] << 16) | ((u32)block[i * 4 + 2] << 8) | (u32)block[i * 4 + 3];
    }
    for (u32 i = 16; i < 64; ++i) {
        const u32 s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
        const u32 s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    u32 a = ctx->h[0], b = ctx->h[1], c = ctx->h[2], d = ctx->h[3];
    u32 e = ctx->h[4], f = ctx->h[5], g = ctx->h[6], h = ctx->h[7];
    for (u32 i = 0; i < 64; ++i) {
        const u32 S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        const u32 ch = (e & f) ^ ((~e) & g);
        const u32 t1 = h + S1 + ch + s_sha256_k[i] + w[i];
        const u32 S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        const u32 maj = (a & b) ^ (a & c) ^ (b & c);
        const u32 t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1;
        d = c; c = b; b = a; a = t1 + t2;
    }
    ctx->h[0] += a; ctx->h[1] += b; ctx->h[2] += c; ctx->h[3] += d;
    ctx->h[4] += e; ctx->h[5] += f; ctx->h[6] += g; ctx->h[7] += h;
}

static void sha256_init(SHA256_CTX* ctx) {
    ctx->h[0] = 0x6a09e667u; ctx->h[1] = 0xbb67ae85u; ctx->h[2] = 0x3c6ef372u; ctx->h[3] = 0xa54ff53au;
    ctx->h[4] = 0x510e527fu; ctx->h[5] = 0x9b05688cu; ctx->h[6] = 0x1f83d9abu; ctx->h[7] = 0x5be0cd19u;
    ctx->total_len = 0;
    ctx->buf_len = 0;
}

static void sha256_update(SHA256_CTX* ctx, const void* data, u64 size) {
    const u8* p = (const u8*)data;
    ctx->total_len += size;
    while (size > 0) {
        const u32 take = (u32)((64u - ctx->buf_len) < size ? (64u - ctx->buf_len) : size);
        memcpy(ctx->buf + ctx->buf_len, p, take);
        ctx->buf_len += take;
        p += take;
        size -= take;
        if (ctx->buf_len == 64u) {
            sha256_compress(ctx, ctx->buf);
            ctx->buf_len = 0;
        }
    }
}

static void sha256_final(SHA256_CTX* ctx, u8 out_digest[32]) {
    const u64 bit_len = ctx->total_len * 8ULL;
    const u8 pad = 0x80u;
    sha256_update(ctx, &pad, 1);
    const u8 zero = 0;
    while (ctx->buf_len != 56u) sha256_update(ctx, &zero, 1);
    u8 len_be[8];
    for (u32 i = 0; i < 8; ++i) len_be[i] = (u8)((bit_len >> (56u - i * 8u)) & 0xFFu);
    sha256_update(ctx, len_be, 8);
    for (u32 i = 0; i < 8; ++i) {
        out_digest[i * 4] = (u8)((ctx->h[i] >> 24) & 0xFFu);
        out_digest[i * 4 + 1] = (u8)((ctx->h[i] >> 16) & 0xFFu);
        out_digest[i * 4 + 2] = (u8)((ctx->h[i] >> 8) & 0xFFu);
        out_digest[i * 4 + 3] = (u8)(ctx->h[i] & 0xFFu);
    }
}

void apk_sha256(const void* data, u64 size, u8 out_digest[32]) {
    SHA256_CTX ctx;
    sha256_init(&ctx);
    if (data && size) sha256_update(&ctx, data, size);
    sha256_final(&ctx, out_digest);
}

static void hmac_sha256(const u8* key, u64 key_len, const u8* msg, u64 msg_len, u8 out[32]) {
    u8 k[64];
    memset(k, 0, sizeof(k));
    if (key_len > 64u) apk_sha256(key, key_len, k);
    else memcpy(k, key, (size_t)key_len);
    u8 ipad[64], opad[64];
    for (u32 i = 0; i < 64u; ++i) {
        ipad[i] = k[i] ^ 0x36u;
        opad[i] = k[i] ^ 0x5cu;
    }
    u8 inner[32];
    SHA256_CTX ctx;
    sha256_init(&ctx);
    sha256_update(&ctx, ipad, 64);
    sha256_update(&ctx, msg, msg_len);
    sha256_final(&ctx, inner);
    sha256_init(&ctx);
    sha256_update(&ctx, opad, 64);
    sha256_update(&ctx, inner, 32);
    sha256_final(&ctx, out);
}
//END SHA-256

//START NIST P-256 (secp256r1) Arithmetic & ECDSA
// Little-endian 256-bit unsigned integers: d[0] is least significant 32-bit word.
typedef struct U256 {
    u32 d[8];
} U256;

static const U256 s_p256_p = {{0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000001u, 0xFFFFFFFFu}};
static const U256 s_p256_n = {{0xFC632551u, 0xF3B9CAC2u, 0xA7179E84u, 0xBCE6FAADu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0x00000000u, 0xFFFFFFFFu}};
static const U256 s_p256_n_half = {{0x7E3192A8u, 0x79DCE561u, 0xD38BCF42u, 0x5E737D56u, 0xFFFFFFFFu, 0xFFFFFFFFu, 0x80000000u, 0x7FFFFFFFu}};
static const U256 s_p256_b = {{0x27D2604Bu, 0x3BCE3C3Eu, 0xCC53B0F6u, 0x651D06B0u, 0x769886BCu, 0xB3EBBD55u, 0xAA3A93E7u, 0x5AC635D8u}};
static const U256 s_p256_gx = {{0xD898C296u, 0xF4A13945u, 0x2DEB33A0u, 0x77037D81u, 0x63A440F2u, 0xF8BCE6E5u, 0xE12C4247u, 0x6B17D1F2u}};
static const U256 s_p256_gy = {{0x37BF51F5u, 0xCBB64068u, 0x6B315ECEu, 0x2BCE3357u, 0x7C0F9E16u, 0x8EE7EB4Au, 0xFE1A7F9Bu, 0x4FE342E2u}};
static const U256 s_u256_zero = {{0, 0, 0, 0, 0, 0, 0, 0}};
static const U256 s_u256_one = {{1, 0, 0, 0, 0, 0, 0, 0}};

static b8 u256_is_zero(U256 a) {
    u32 x = 0;
    for (u32 i = 0; i < 8; ++i) x |= a.d[i];
    return x == 0;
}

static int u256_cmp(U256 a, U256 b) {
    for (i32 i = 7; i >= 0; --i) {
        if (a.d[i] != b.d[i]) return a.d[i] < b.d[i] ? -1 : 1;
    }
    return 0;
}

static void u256_from_be(const u8 be[32], U256* out) {
    for (u32 i = 0; i < 8; ++i) {
        const u32 o = (7u - i) * 4u;
        out->d[i] = ((u32)be[o] << 24) | ((u32)be[o + 1] << 16) | ((u32)be[o + 2] << 8) | (u32)be[o + 3];
    }
}

static void u256_to_be(U256 a, u8 out[32]) {
    for (u32 i = 0; i < 8; ++i) {
        const u32 o = (7u - i) * 4u;
        out[o] = (u8)((a.d[i] >> 24) & 0xFFu);
        out[o + 1] = (u8)((a.d[i] >> 16) & 0xFFu);
        out[o + 2] = (u8)((a.d[i] >> 8) & 0xFFu);
        out[o + 3] = (u8)(a.d[i] & 0xFFu);
    }
}

static u32 u256_add_raw(U256 a, U256 b, U256* out) {
    u64 carry = 0;
    for (u32 i = 0; i < 8; ++i) {
        const u64 s = (u64)a.d[i] + (u64)b.d[i] + carry;
        out->d[i] = (u32)s;
        carry = s >> 32;
    }
    return (u32)carry;
}

static u32 u256_sub_raw(U256 a, U256 b, U256* out) {
    i64 borrow = 0;
    for (u32 i = 0; i < 8; ++i) {
        const i64 d = (i64)a.d[i] - (i64)b.d[i] - borrow;
        if (d < 0) {
            out->d[i] = (u32)(d + (1LL << 32));
            borrow = 1;
        } else {
            out->d[i] = (u32)d;
            borrow = 0;
        }
    }
    return (u32)borrow;
}

static U256 mod_add(U256 a, U256 b, U256 m) {
    U256 r;
    const u32 carry = u256_add_raw(a, b, &r);
    if (carry || u256_cmp(r, m) >= 0) u256_sub_raw(r, m, &r);
    return r;
}

static U256 mod_sub(U256 a, U256 b, U256 m) {
    U256 r;
    if (u256_sub_raw(a, b, &r)) u256_add_raw(r, m, &r);
    return r;
}

static U256 mod_shl1(U256 a, U256 m) {
    U256 r;
    u32 carry = 0;
    for (u32 i = 0; i < 8; ++i) {
        const u32 next_carry = a.d[i] >> 31;
        r.d[i] = (a.d[i] << 1) | carry;
        carry = next_carry;
    }
    if (carry || u256_cmp(r, m) >= 0) u256_sub_raw(r, m, &r);
    return r;
}

static U256 mod_reduce_512(const u32 w[16], U256 m) {
    U256 r = s_u256_zero;
    for (i32 bit = 511; bit >= 0; --bit) {
        r = mod_shl1(r, m);
        if ((w[bit >> 5] >> (bit & 31)) & 1u) {
            r = mod_add(r, s_u256_one, m);
        }
    }
    return r;
}

static U256 mod_mul(U256 a, U256 b, U256 m) {
    u32 prod[16];
    memset(prod, 0, sizeof(prod));
    for (u32 i = 0; i < 8; ++i) {
        u64 carry = 0;
        for (u32 j = 0; j < 8; ++j) {
            const u64 cur = (u64)prod[i + j] + (u64)a.d[i] * (u64)b.d[j] + carry;
            prod[i + j] = (u32)cur;
            carry = cur >> 32;
        }
        prod[i + 8] = (u32)carry;
    }
    return mod_reduce_512(prod, m);
}

static U256 mod_pow(U256 base, U256 exp, U256 m) {
    U256 res = s_u256_one;
    U256 cur = base;
    for (u32 i = 0; i < 256; ++i) {
        if ((exp.d[i >> 5] >> (i & 31)) & 1u) res = mod_mul(res, cur, m);
        cur = mod_mul(cur, cur, m);
    }
    return res;
}

// Compute a^(m - 2) mod m (for prime m: p or n).
static U256 mod_inv(U256 a, U256 m) {
    U256 two = {{2, 0, 0, 0, 0, 0, 0, 0}};
    U256 exp;
    u256_sub_raw(m, two, &exp);
    return mod_pow(a, exp, m);
}

typedef struct P256_JAC {
    U256 x, y, z;
    b8 inf;
} P256_JAC;

static P256_JAC p256_double(P256_JAC p) {
    if (p.inf || u256_is_zero(p.y)) return (P256_JAC){.inf = true};
    // a = -3 optimization for secp256r1
    const U256 delta = mod_mul(p.z, p.z, s_p256_p);
    const U256 gamma = mod_mul(p.y, p.y, s_p256_p);
    const U256 beta = mod_mul(p.x, gamma, s_p256_p);
    const U256 x_minus_d = mod_sub(p.x, delta, s_p256_p);
    const U256 x_plus_d = mod_add(p.x, delta, s_p256_p);
    const U256 t = mod_mul(x_minus_d, x_plus_d, s_p256_p);
    const U256 alpha = mod_add(mod_add(t, t, s_p256_p), t, s_p256_p);

    const U256 beta4 = mod_shl1(mod_shl1(beta, s_p256_p), s_p256_p);
    const U256 beta8 = mod_shl1(beta4, s_p256_p);
    const U256 x3 = mod_sub(mod_mul(alpha, alpha, s_p256_p), beta8, s_p256_p);

    const U256 y_plus_z = mod_add(p.y, p.z, s_p256_p);
    const U256 z3 = mod_sub(mod_sub(mod_mul(y_plus_z, y_plus_z, s_p256_p), gamma, s_p256_p), delta, s_p256_p);

    const U256 gamma2 = mod_mul(gamma, gamma, s_p256_p);
    const U256 gamma8 = mod_shl1(mod_shl1(mod_shl1(gamma2, s_p256_p), s_p256_p), s_p256_p);
    const U256 y3 = mod_sub(mod_mul(alpha, mod_sub(beta4, x3, s_p256_p), s_p256_p), gamma8, s_p256_p);
    return (P256_JAC){.x = x3, .y = y3, .z = z3, .inf = false};
}

static P256_JAC p256_add(P256_JAC p, P256_JAC q) {
    if (p.inf) return q;
    if (q.inf) return p;
    const U256 z1z1 = mod_mul(p.z, p.z, s_p256_p);
    const U256 z2z2 = mod_mul(q.z, q.z, s_p256_p);
    const U256 u1 = mod_mul(p.x, z2z2, s_p256_p);
    const U256 u2 = mod_mul(q.x, z1z1, s_p256_p);
    const U256 s1 = mod_mul(p.y, mod_mul(q.z, z2z2, s_p256_p), s_p256_p);
    const U256 s2 = mod_mul(q.y, mod_mul(p.z, z1z1, s_p256_p), s_p256_p);
    if (u256_cmp(u1, u2) == 0) {
        if (u256_cmp(s1, s2) == 0) return p256_double(p);
        return (P256_JAC){.inf = true};
    }
    const U256 h = mod_sub(u2, u1, s_p256_p);
    const U256 h2 = mod_mul(h, h, s_p256_p);
    const U256 h3 = mod_mul(h, h2, s_p256_p);
    const U256 r = mod_sub(s2, s1, s_p256_p);
    const U256 u1h2 = mod_mul(u1, h2, s_p256_p);
    const U256 x3 = mod_sub(mod_sub(mod_mul(r, r, s_p256_p), h3, s_p256_p), mod_shl1(u1h2, s_p256_p), s_p256_p);
    const U256 y3 = mod_sub(mod_mul(r, mod_sub(u1h2, x3, s_p256_p), s_p256_p), mod_mul(s1, h3, s_p256_p), s_p256_p);
    const U256 z3 = mod_mul(mod_mul(p.z, q.z, s_p256_p), h, s_p256_p);
    return (P256_JAC){.x = x3, .y = y3, .z = z3, .inf = false};
}

static b8 p256_to_affine(P256_JAC p, U256* out_x, U256* out_y) {
    if (p.inf || u256_is_zero(p.z)) return false;
    const U256 zi = mod_inv(p.z, s_p256_p);
    const U256 zi2 = mod_mul(zi, zi, s_p256_p);
    const U256 zi3 = mod_mul(zi2, zi, s_p256_p);
    *out_x = mod_mul(p.x, zi2, s_p256_p);
    *out_y = mod_mul(p.y, zi3, s_p256_p);
    return true;
}

static P256_JAC p256_mul(U256 k, P256_JAC pt) {
    P256_JAC r = {.inf = true};
    for (i32 bit = 255; bit >= 0; --bit) {
        r = p256_double(r);
        if ((k.d[bit >> 5] >> (bit & 31)) & 1u) r = p256_add(r, pt);
    }
    return r;
}

static b8 p256_point_on_curve(U256 x, U256 y) {
    if (u256_cmp(x, s_p256_p) >= 0 || u256_cmp(y, s_p256_p) >= 0) return false;
    const U256 lhs = mod_mul(y, y, s_p256_p);
    const U256 x2 = mod_mul(x, x, s_p256_p);
    const U256 x3 = mod_mul(x2, x, s_p256_p);
    const U256 three_x = mod_add(mod_add(x, x, s_p256_p), x, s_p256_p);
    const U256 rhs = mod_add(mod_sub(x3, three_x, s_p256_p), s_p256_b, s_p256_p);
    return u256_cmp(lhs, rhs) == 0;
}

static const u8 s_p256_spki_prefix[26] = {
    0x30, 0x59, 0x30, 0x13, 0x06, 0x07, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x02, 0x01,
    0x06, 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x03, 0x01, 0x07, 0x03, 0x42, 0x00,
};

b8 apk_ecdsa_p256_public_key(const u8 priv_key[32], u8 out_spki_der[91]) {
    U256 d;
    u256_from_be(priv_key, &d);
    if (u256_is_zero(d) || u256_cmp(d, s_p256_n) >= 0) return false;
    const P256_JAC g = {.x = s_p256_gx, .y = s_p256_gy, .z = s_u256_one, .inf = false};
    U256 qx, qy;
    if (!p256_to_affine(p256_mul(d, g), &qx, &qy)) return false;
    memcpy(out_spki_der, s_p256_spki_prefix, 26);
    out_spki_der[26] = 0x04;
    u256_to_be(qx, out_spki_der + 27);
    u256_to_be(qy, out_spki_der + 59);
    return true;
}

static U256 rfc6979_nonce(const u8 priv_key[32], const u8 digest[32]) {
    u8 v[32], k[32], buf[32 + 1 + 32 + 32];
    memset(v, 0x01, 32);
    memset(k, 0x00, 32);

    memcpy(buf, v, 32);
    buf[32] = 0x00;
    memcpy(buf + 33, priv_key, 32);
    memcpy(buf + 65, digest, 32);
    hmac_sha256(k, 32, buf, 97, k);
    hmac_sha256(k, 32, v, 32, v);

    memcpy(buf, v, 32);
    buf[32] = 0x01;
    memcpy(buf + 33, priv_key, 32);
    memcpy(buf + 65, digest, 32);
    hmac_sha256(k, 32, buf, 97, k);
    hmac_sha256(k, 32, v, 32, v);

    for (u32 iter = 0; iter < 16; ++iter) {
        hmac_sha256(k, 32, v, 32, v);
        U256 cand;
        u256_from_be(v, &cand);
        if (!u256_is_zero(cand) && u256_cmp(cand, s_p256_n) < 0) return cand;
        memcpy(buf, v, 32);
        buf[32] = 0x00;
        hmac_sha256(k, 32, buf, 33, k);
        hmac_sha256(k, 32, v, 32, v);
    }
    return s_u256_one;
}

static u32 der_write_uint(const u8 be[32], u8* out) {
    u32 start = 0;
    while (start < 31 && be[start] == 0) ++start;
    const b8 need_pad = (be[start] & 0x80u) != 0;
    const u32 body_len = (32u - start) + (need_pad ? 1u : 0u);
    out[0] = 0x02;
    out[1] = (u8)body_len;
    u32 pos = 2;
    if (need_pad) out[pos++] = 0x00;
    memcpy(out + pos, be + start, 32u - start);
    return pos + (32u - start);
}

static b8 der_read_uint(const u8* buf, u32 len, u32* io_pos, U256* out) {
    if (*io_pos + 2 > len || buf[*io_pos] != 0x02) return false;
    u32 n = buf[*io_pos + 1];
    *io_pos += 2;
    if (*io_pos + n > len || n == 0 || n > 33) return false;
    const u8* src = buf + *io_pos;
    *io_pos += n;
    if (n == 33) {
        if (src[0] != 0x00) return false;
        ++src;
        --n;
    }
    u8 be[32];
    memset(be, 0, 32);
    memcpy(be + (32u - n), src, n);
    u256_from_be(be, out);
    return true;
}

b8 apk_ecdsa_p256_sign_der(const u8 priv_key[32], const u8 digest[32], u8 out_der[80], u32* out_der_len) {
    U256 d, z;
    u256_from_be(priv_key, &d);
    u256_from_be(digest, &z);
    if (u256_is_zero(d) || u256_cmp(d, s_p256_n) >= 0) return false;
    if (u256_cmp(z, s_p256_n) >= 0) u256_sub_raw(z, s_p256_n, &z);

    const U256 k = rfc6979_nonce(priv_key, digest);
    const P256_JAC g = {.x = s_p256_gx, .y = s_p256_gy, .z = s_u256_one, .inf = false};
    U256 rx, ry;
    if (!p256_to_affine(p256_mul(k, g), &rx, &ry)) return false;
    U256 r = rx;
    if (u256_cmp(r, s_p256_n) >= 0) u256_sub_raw(r, s_p256_n, &r);
    if (u256_is_zero(r)) return false;

    const U256 k_inv = mod_inv(k, s_p256_n);
    U256 s = mod_mul(k_inv, mod_add(z, mod_mul(r, d, s_p256_n), s_p256_n), s_p256_n);
    if (u256_is_zero(s)) return false;
    if (u256_cmp(s, s_p256_n_half) > 0) u256_sub_raw(s_p256_n, s, &s);

    u8 r_be[32], s_be[32], body[72];
    u256_to_be(r, r_be);
    u256_to_be(s, s_be);
    u32 body_len = der_write_uint(r_be, body);
    body_len += der_write_uint(s_be, body + body_len);
    out_der[0] = 0x30;
    out_der[1] = (u8)body_len;
    memcpy(out_der + 2, body, body_len);
    *out_der_len = 2u + body_len;
    return true;
}

b8 apk_ecdsa_p256_verify_der(const u8 spki_der[91], const u8 digest[32], const u8* sig_der, u32 sig_der_len) {
    if (!spki_der || !digest || !sig_der || sig_der_len < 8 || sig_der_len > 72) return false;
    if (memcmp(spki_der, s_p256_spki_prefix, 26) != 0 || spki_der[26] != 0x04) return false;
    U256 qx, qy;
    u256_from_be(spki_der + 27, &qx);
    u256_from_be(spki_der + 59, &qy);
    if (!p256_point_on_curve(qx, qy)) return false;

    if (sig_der[0] != 0x30 || (u32)sig_der[1] + 2u != sig_der_len) return false;
    u32 pos = 2;
    U256 r, s;
    if (!der_read_uint(sig_der, sig_der_len, &pos, &r) || !der_read_uint(sig_der, sig_der_len, &pos, &s) || pos != sig_der_len) {
        return false;
    }
    if (u256_is_zero(r) || u256_cmp(r, s_p256_n) >= 0 || u256_is_zero(s) || u256_cmp(s, s_p256_n) >= 0) return false;

    U256 z;
    u256_from_be(digest, &z);
    if (u256_cmp(z, s_p256_n) >= 0) u256_sub_raw(z, s_p256_n, &z);

    const U256 w = mod_inv(s, s_p256_n);
    const U256 u1 = mod_mul(z, w, s_p256_n);
    const U256 u2 = mod_mul(r, w, s_p256_n);
    const P256_JAC g = {.x = s_p256_gx, .y = s_p256_gy, .z = s_u256_one, .inf = false};
    const P256_JAC q = {.x = qx, .y = qy, .z = s_u256_one, .inf = false};
    U256 px, py;
    if (!p256_to_affine(p256_add(p256_mul(u1, g), p256_mul(u2, q)), &px, &py)) return false;
    if (u256_cmp(px, s_p256_n) >= 0) u256_sub_raw(px, s_p256_n, &px);
    return u256_cmp(px, r) == 0;
}
//END NIST P-256

//START Minimal Self-Signed X.509 v3 DER Certificate
static b8 der_append_len(BYTE_BUF* b, u64 len) {
    if (len < 128u) return bb_append_u8(b, (u8)len);
    if (len < 256u) return bb_append_u8(b, 0x81) && bb_append_u8(b, (u8)len);
    if (len < 65536u) {
        return bb_append_u8(b, 0x82) && bb_append_u8(b, (u8)(len >> 8)) && bb_append_u8(b, (u8)(len & 0xFFu));
    }
    return false;
}

static b8 der_wrap(BYTE_BUF* out, u8 tag, const BYTE_BUF* content) {
    return bb_append_u8(out, tag) && der_append_len(out, content->len) && bb_append(out, content->data, content->len);
}

static b8 build_x509_name(BYTE_BUF* out, const char* cn) {
    static const u8 oid_cn[] = {0x06, 0x03, 0x55, 0x04, 0x03};
    const char* name = (cn && cn[0]) ? cn : "YwmaaEngine";
    BYTE_BUF val = {0}, atv = {0}, rdn = {0};
    const u64 nlen = strlen(name);
    b8 ok = bb_append(&atv, oid_cn, sizeof(oid_cn)) &&
            bb_append_u8(&val, 0x0C) && der_append_len(&val, nlen) && bb_append(&val, name, nlen) &&
            bb_append(&atv, val.data, val.len);
    BYTE_BUF seq = {0};
    ok = ok && der_wrap(&seq, 0x30, &atv) && der_wrap(&rdn, 0x31, &seq) && der_wrap(out, 0x30, &rdn);
    bb_free(&val); bb_free(&atv); bb_free(&seq); bb_free(&rdn);
    return ok;
}

static b8 build_self_signed_cert(const u8 priv_key[32], const u8 spki[91], const char* cn, BYTE_BUF* out_cert) {
    static const u8 ver_v3[] = {0xA0, 0x03, 0x02, 0x01, 0x02};
    static const u8 alg_ecdsa_sha256[] = {0x30, 0x0A, 0x06, 0x08, 0x2A, 0x86, 0x48, 0xCE, 0x3D, 0x04, 0x03, 0x02};
    static const u8 validity[] = {
        0x30, 0x1E,
        0x17, 0x0D, '2', '5', '0', '1', '0', '1', '0', '0', '0', '0', '0', '0', 'Z',
        0x17, 0x0D, '5', '5', '0', '1', '0', '1', '0', '0', '0', '0', '0', '0', 'Z',
    };
    u8 serial_hash[32];
    apk_sha256(spki, 91, serial_hash);
    u8 serial_der[10] = {0x02, 0x08};
    memcpy(serial_der + 2, serial_hash, 8);
    serial_der[2] &= 0x7Fu;
    if (serial_der[2] == 0) serial_der[2] = 0x01;

    BYTE_BUF name_der = {0}, tbs_body = {0}, tbs = {0}, cert_body = {0};
    b8 ok = build_x509_name(&name_der, cn) &&
            bb_append(&tbs_body, ver_v3, sizeof(ver_v3)) &&
            bb_append(&tbs_body, serial_der, sizeof(serial_der)) &&
            bb_append(&tbs_body, alg_ecdsa_sha256, sizeof(alg_ecdsa_sha256)) &&
            bb_append(&tbs_body, name_der.data, name_der.len) &&
            bb_append(&tbs_body, validity, sizeof(validity)) &&
            bb_append(&tbs_body, name_der.data, name_der.len) &&
            bb_append(&tbs_body, spki, 91) &&
            der_wrap(&tbs, 0x30, &tbs_body);

    u8 digest[32], sig_der[80];
    u32 sig_len = 0;
    if (ok) {
        apk_sha256(tbs.data, tbs.len, digest);
        ok = apk_ecdsa_p256_sign_der(priv_key, digest, sig_der, &sig_len);
    }
    if (ok) {
        ok = bb_append(&cert_body, tbs.data, tbs.len) &&
             bb_append(&cert_body, alg_ecdsa_sha256, sizeof(alg_ecdsa_sha256)) &&
             bb_append_u8(&cert_body, 0x03) && der_append_len(&cert_body, sig_len + 1u) &&
             bb_append_u8(&cert_body, 0x00) && bb_append(&cert_body, sig_der, sig_len) &&
             der_wrap(out_cert, 0x30, &cert_body);
    }
    bb_free(&name_der); bb_free(&tbs_body); bb_free(&tbs); bb_free(&cert_body);
    return ok;
}
//END X.509

//START Pure-C RFC 1951 Inflate (stored, fixed Huffman, dynamic Huffman)
typedef struct BIT_READER {
    const u8* src;
    u64 size;
    u64 pos;
    u32 bit_buf;
    u32 bit_cnt;
} BIT_READER;

static u32 br_bits(BIT_READER* br, u32 n) {
    while (br->bit_cnt < n && br->pos < br->size) {
        br->bit_buf |= ((u32)br->src[br->pos++]) << br->bit_cnt;
        br->bit_cnt += 8u;
    }
    const u32 val = br->bit_buf & ((1u << n) - 1u);
    br->bit_buf >>= n;
    br->bit_cnt = (br->bit_cnt >= n) ? (br->bit_cnt - n) : 0u;
    return val;
}

static void br_align_byte(BIT_READER* br) {
    const u32 skip = br->bit_cnt & 7u;
    br->bit_buf >>= skip;
    br->bit_cnt -= skip;
}

typedef struct HUFF_TABLE {
    u16 counts[16];
    u16 syms[320];
    u32 sym_count;
} HUFF_TABLE;

static b8 huff_build(HUFF_TABLE* t, const u8* lengths, u32 n) {
    memset(t->counts, 0, sizeof(t->counts));
    t->sym_count = n;
    for (u32 i = 0; i < n; ++i) {
        if (lengths[i] > 15u) return false;
        t->counts[lengths[i]]++;
    }
    t->counts[0] = 0;
    u32 offsets[16];
    offsets[0] = 0;
    u32 sum = 0;
    for (u32 len = 1; len <= 15u; ++len) {
        offsets[len] = sum;
        sum += t->counts[len];
    }
    if (sum > 320u) return false;
    for (u32 i = 0; i < n; ++i) {
        if (lengths[i]) t->syms[offsets[lengths[i]]++] = (u16)i;
    }
    return true;
}

static i32 huff_decode(BIT_READER* br, const HUFF_TABLE* t) {
    i32 code = 0;
    i32 first = 0;
    i32 index = 0;
    for (u32 len = 1; len <= 15u; ++len) {
        if (br->bit_cnt == 0 && br->pos >= br->size) return -1;
        code |= (i32)br_bits(br, 1);
        const i32 count = (i32)t->counts[len];
        if (code - count < first) return (i32)t->syms[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

static b8 deflate_inflate(const u8* src, u64 src_size, BYTE_BUF* out, u64 expected_size) {
    static const u16 len_base[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
    static const u8 len_extra[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
    static const u16 dist_base[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
    static const u8 dist_extra[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
    static const u8 cl_order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};

    BIT_READER br = {.src = src, .size = src_size};
    if (expected_size) bb_reserve(out, expected_size);
    u32 bfinal = 0;
    do {
        bfinal = br_bits(&br, 1);
        const u32 btype = br_bits(&br, 2);
        if (btype == 0) {
            br_align_byte(&br);
            const u32 len = br_bits(&br, 16);
            const u32 nlen = br_bits(&br, 16);
            if ((len ^ nlen) != 0xFFFFu || br.pos + len > br.size) return false;
            if (!bb_append(out, br.src + br.pos, len)) return false;
            br.pos += len;
        } else if (btype == 1 || btype == 2) {
            HUFF_TABLE lit_t, dist_t;
            if (btype == 1) {
                u8 ll[288], dl[32];
                for (u32 i = 0; i <= 143; ++i) ll[i] = 8;
                for (u32 i = 144; i <= 255; ++i) ll[i] = 9;
                for (u32 i = 256; i <= 279; ++i) ll[i] = 7;
                for (u32 i = 280; i <= 287; ++i) ll[i] = 8;
                for (u32 i = 0; i < 32; ++i) dl[i] = 5;
                if (!huff_build(&lit_t, ll, 288) || !huff_build(&dist_t, dl, 32)) return false;
            } else {
                const u32 hlit = br_bits(&br, 5) + 257u;
                const u32 hdist = br_bits(&br, 5) + 1u;
                const u32 hclen = br_bits(&br, 4) + 4u;
                if (hlit > 286u || hdist > 30u) return false;
                u8 cl_lens[19];
                memset(cl_lens, 0, sizeof(cl_lens));
                for (u32 i = 0; i < hclen; ++i) cl_lens[cl_order[i]] = (u8)br_bits(&br, 3);
                HUFF_TABLE cl_t;
                if (!huff_build(&cl_t, cl_lens, 19)) return false;
                u8 lens[320];
                memset(lens, 0, sizeof(lens));
                u32 idx = 0;
                while (idx < hlit + hdist) {
                    const i32 sym = huff_decode(&br, &cl_t);
                    if (sym < 0) return false;
                    if (sym < 16) {
                        lens[idx++] = (u8)sym;
                    } else if (sym == 16) {
                        if (!idx) return false;
                        const u32 rep = br_bits(&br, 2) + 3u;
                        const u8 prev = lens[idx - 1];
                        for (u32 r = 0; r < rep && idx < hlit + hdist; ++r) lens[idx++] = prev;
                    } else if (sym == 17) {
                        const u32 rep = br_bits(&br, 3) + 3u;
                        for (u32 r = 0; r < rep && idx < hlit + hdist; ++r) lens[idx++] = 0;
                    } else if (sym == 18) {
                        const u32 rep = br_bits(&br, 7) + 11u;
                        for (u32 r = 0; r < rep && idx < hlit + hdist; ++r) lens[idx++] = 0;
                    } else {
                        return false;
                    }
                }
                if (!huff_build(&lit_t, lens, hlit) || !huff_build(&dist_t, lens + hlit, hdist)) return false;
            }
            for (;;) {
                const i32 sym = huff_decode(&br, &lit_t);
                if (sym < 0) return false;
                if (sym < 256) {
                    if (!bb_append_u8(out, (u8)sym)) return false;
                } else if (sym == 256) {
                    break;
                } else {
                    const u32 li = (u32)(sym - 257);
                    if (li >= 29u) return false;
                    const u32 length = (u32)len_base[li] + br_bits(&br, len_extra[li]);
                    const i32 dsym = huff_decode(&br, &dist_t);
                    if (dsym < 0 || dsym >= 30) return false;
                    const u32 dist = (u32)dist_base[dsym] + br_bits(&br, dist_extra[dsym]);
                    if (dist == 0 || dist > out->len) return false;
                    if (!bb_reserve(out, length)) return false;
                    for (u32 i = 0; i < length; ++i) {
                        out->data[out->len] = out->data[out->len - dist];
                        out->len++;
                    }
                }
            }
        } else {
            return false;
        }
    } while (!bfinal);
    return true;
}
//END Inflate

//START Pure-C ZIP Parsing
typedef struct ZIP_ENTRY {
    char* name;
    u16 method;
    u16 flags;
    u16 mod_time;
    u16 mod_date;
    u32 crc32;
    u64 comp_size;
    u64 uncomp_size;
    u32 ext_attr;
    u64 local_header_offset;
    u64 data_offset;
} ZIP_ENTRY;

typedef struct ZIP_ARCHIVE {
    u8* raw;
    u64 size;
    u64 cd_offset;
    u64 cd_size;
    u64 eocd_offset;
    ZIP_ENTRY* entries;
    u32 entry_count;
} ZIP_ARCHIVE;

static void zip_free(ZIP_ARCHIVE* z) {
    for (u32 i = 0; i < z->entry_count; ++i) yfree(z->entries[i].name);
    yfree(z->entries);
    yfree(z->raw);
    memset(z, 0, sizeof(*z));
}

static b8 zip_find_eocd(const u8* data, u64 size, u64* out_eocd) {
    if (size < 22u) return false;
    const u64 min_off = size > 65557u ? size - 65557u : 0;
    for (u64 off = size - 22u;; --off) {
        if (rd_le32(data + off) == 0x06054b50u) {
            const u16 comment_len = rd_le16(data + off + 20);
            if (off + 22u + comment_len == size) {
                *out_eocd = off;
                return true;
            }
        }
        if (off == min_off) break;
    }
    return false;
}

static b8 zip_parse(u8* raw, u64 size, ZIP_ARCHIVE* out) {
    memset(out, 0, sizeof(*out));
    out->raw = raw;
    out->size = size;
    if (!zip_find_eocd(raw, size, &out->eocd_offset)) return false;
    const u8* eocd = raw + out->eocd_offset;
    out->entry_count = rd_le16(eocd + 10);
    out->cd_size = rd_le32(eocd + 12);
    out->cd_offset = rd_le32(eocd + 16);
    if (out->cd_offset > out->eocd_offset || out->cd_size > out->eocd_offset - out->cd_offset) return false;
    out->entries = out->entry_count ? yallocate_aligned(sizeof(ZIP_ENTRY) * out->entry_count, 8, MEMORY_TAG_RESOURCE) : 0;
    if (out->entry_count && !out->entries) return false;
    memset(out->entries, 0, sizeof(ZIP_ENTRY) * out->entry_count);

    u64 pos = out->cd_offset;
    for (u32 i = 0; i < out->entry_count; ++i) {
        if (pos + 46u > out->eocd_offset || rd_le32(raw + pos) != 0x02014b50u) return false;
        const u8* cd = raw + pos;
        const u16 name_len = rd_le16(cd + 28);
        const u16 extra_len = rd_le16(cd + 30);
        const u16 comment_len = rd_le16(cd + 32);
        if (pos + 46u + name_len + extra_len + comment_len > out->eocd_offset) return false;

        ZIP_ENTRY* e = &out->entries[i];
        e->flags = rd_le16(cd + 8);
        e->method = rd_le16(cd + 10);
        e->mod_time = rd_le16(cd + 12);
        e->mod_date = rd_le16(cd + 14);
        e->crc32 = rd_le32(cd + 16);
        e->comp_size = rd_le32(cd + 20);
        e->uncomp_size = rd_le32(cd + 24);
        e->ext_attr = rd_le32(cd + 38);
        e->local_header_offset = rd_le32(cd + 42);
        e->name = yallocate_aligned(name_len + 1u, 1, MEMORY_TAG_STRING);
        if (!e->name) return false;
        memcpy(e->name, cd + 46, name_len);
        e->name[name_len] = 0;

        if (e->local_header_offset + 30u > out->size || rd_le32(raw + e->local_header_offset) != 0x04034b50u) return false;
        const u8* lh = raw + e->local_header_offset;
        const u16 lh_name = rd_le16(lh + 26);
        const u16 lh_extra = rd_le16(lh + 28);
        e->data_offset = e->local_header_offset + 30u + lh_name + lh_extra;
        if (e->data_offset > out->size || e->comp_size > out->size - e->data_offset) return false;
        pos += 46u + name_len + extra_len + comment_len;
    }
    return true;
}

static b8 zip_decompress_entry(const ZIP_ARCHIVE* z, const ZIP_ENTRY* e, BYTE_BUF* out) {
    if (e->method == 0) {
        return bb_append(out, z->raw + e->data_offset, e->comp_size);
    }
    if (e->method == 8) {
        return deflate_inflate(z->raw + e->data_offset, e->comp_size, out, e->uncomp_size);
    }
    return false;
}

static b8 zip_write_entry_record(
    BYTE_BUF* data_out,
    BYTE_BUF* cd_out,
    const char* name,
    u16 method,
    u16 flags,
    u16 mod_time,
    u16 mod_date,
    u32 crc,
    const u8* payload,
    u64 comp_size,
    u64 uncomp_size,
    u32 ext_attr,
    u32 align) {
    const u64 name_len = strlen(name);
    const u64 local_offset = data_out->len;
    u32 extra_len = 0;
    if (align > 1u) {
        const u64 unaligned_data = local_offset + 30u + name_len;
        const u64 rem = unaligned_data % (u64)align;
        if (rem != 0) extra_len = (u32)((u64)align - rem);
    }
    b8 ok = bb_append_le32(data_out, 0x04034b50u) &&
            bb_append_le16(data_out, 20) &&
            bb_append_le16(data_out, (u16)(flags & ~0x0008u)) &&
            bb_append_le16(data_out, method) &&
            bb_append_le16(data_out, mod_time) &&
            bb_append_le16(data_out, mod_date) &&
            bb_append_le32(data_out, crc) &&
            bb_append_le32(data_out, (u32)comp_size) &&
            bb_append_le32(data_out, (u32)uncomp_size) &&
            bb_append_le16(data_out, (u16)name_len) &&
            bb_append_le16(data_out, (u16)extra_len) &&
            bb_append(data_out, name, name_len) &&
            bb_append_zeros(data_out, extra_len) &&
            bb_append(data_out, payload, comp_size);

    ok = ok &&
         bb_append_le32(cd_out, 0x02014b50u) &&
         bb_append_le16(cd_out, 20) &&
         bb_append_le16(cd_out, 20) &&
         bb_append_le16(cd_out, (u16)(flags & ~0x0008u)) &&
         bb_append_le16(cd_out, method) &&
         bb_append_le16(cd_out, mod_time) &&
         bb_append_le16(cd_out, mod_date) &&
         bb_append_le32(cd_out, crc) &&
         bb_append_le32(cd_out, (u32)comp_size) &&
         bb_append_le32(cd_out, (u32)uncomp_size) &&
         bb_append_le16(cd_out, (u16)name_len) &&
         bb_append_le16(cd_out, 0) &&
         bb_append_le16(cd_out, 0) &&
         bb_append_le16(cd_out, 0) &&
         bb_append_le16(cd_out, 0) &&
         bb_append_le32(cd_out, ext_attr) &&
         bb_append_le32(cd_out, (u32)local_offset) &&
         bb_append(cd_out, name, name_len);
    return ok;
}

static b8 zip_append_eocd(BYTE_BUF* out, u32 count, u64 cd_size, u64 cd_offset) {
    return bb_append_le32(out, 0x06054b50u) &&
           bb_append_le16(out, 0) &&
           bb_append_le16(out, 0) &&
           bb_append_le16(out, (u16)count) &&
           bb_append_le16(out, (u16)count) &&
           bb_append_le32(out, (u32)cd_size) &&
           bb_append_le32(out, (u32)cd_offset) &&
           bb_append_le16(out, 0);
}

b8 yzip_write_stored(const char* output_path, const YZIP_INPUT_FILE* files, u32 file_count, char* out_error, u64 error_size) {
    if (!output_path || !output_path[0]) {
        set_err(out_error, error_size, "Empty ZIP output path.");
        return false;
    }
    BYTE_BUF data_out = {0}, cd_out = {0};
    b8 ok = true;
    for (u32 i = 0; ok && i < file_count; ++i) {
        u64 fsize = 0;
        u8* fbytes = filesystem_read_file(files[i].source_path, &fsize);
        if (!fbytes) {
            set_err(out_error, error_size, "Failed to read '%s'.", files[i].source_path);
            ok = false;
            break;
        }
        const u32 crc = ypak_crc32(fbytes, fsize);
        ok = zip_write_entry_record(&data_out, &cd_out, files[i].entry_name, 0, 0, 0, 0, crc, fbytes, fsize, fsize, 0, files[i].align);
        yfree(fbytes);
    }
    const u64 cd_offset = data_out.len;
    const u64 cd_size = cd_out.len;
    ok = ok && bb_append(&data_out, cd_out.data, cd_out.len) && zip_append_eocd(&data_out, file_count, cd_size, cd_offset);
    if (ok) {
        filesystem_create_parent_folders(output_path);
        ok = filesystem_write_file(output_path, data_out.data, data_out.len);
        if (!ok) set_err(out_error, error_size, "Failed to write ZIP '%s'.", output_path);
    }
    bb_free(&cd_out);
    bb_free(&data_out);
    return ok;
}

b8 yzip_extract_to_dir(const char* zip_path, const char* out_dir, char* out_error, u64 error_size) {
    u64 size = 0;
    u8* raw = filesystem_read_file(zip_path, &size);
    if (!raw) {
        set_err(out_error, error_size, "Failed to read ZIP '%s'.", zip_path);
        return false;
    }
    ZIP_ARCHIVE z;
    if (!zip_parse(raw, size, &z)) {
        zip_free(&z);
        set_err(out_error, error_size, "Invalid ZIP archive '%s'.", zip_path);
        return false;
    }
    b8 ok = true;
    for (u32 i = 0; ok && i < z.entry_count; ++i) {
        const ZIP_ENTRY* e = &z.entries[i];
        const u64 nlen = strlen(e->name);
        if (!nlen || e->name[nlen - 1] == '/') continue;
        if (strstr(e->name, "..") != 0 || e->name[0] == '/') continue;
        BYTE_BUF entry_bytes = {0};
        if (!zip_decompress_entry(&z, e, &entry_bytes)) {
            set_err(out_error, error_size, "Failed to extract entry '%s'.", e->name);
            bb_free(&entry_bytes);
            ok = false;
            break;
        }
        char out_path[VFS_PATH_MAX];
        if (snprintf(out_path, sizeof(out_path), "%s/%s", out_dir, e->name) >= (i32)sizeof(out_path) ||
            !filesystem_create_parent_folders(out_path) ||
            !filesystem_write_file(out_path, entry_bytes.data, entry_bytes.len)) {
            set_err(out_error, error_size, "Failed to write '%s'.", out_path);
            ok = false;
        }
        bb_free(&entry_bytes);
    }
    zip_free(&z);
    return ok;
}

b8 yzip_read_entry(const char* zip_path, const char* entry_name, void** out_bytes, u64* out_size) {
    if (out_bytes) *out_bytes = 0;
    if (out_size) *out_size = 0;
    if (!zip_path || !entry_name || !out_bytes) return false;
    u64 size = 0;
    u8* raw = filesystem_read_file(zip_path, &size);
    if (!raw) return false;
    ZIP_ARCHIVE z;
    if (!zip_parse(raw, size, &z)) {
        zip_free(&z);
        return false;
    }
    b8 found = false;
    for (u32 i = 0; i < z.entry_count; ++i) {
        if (strcmp(z.entries[i].name, entry_name) == 0) {
            BYTE_BUF out = {0};
            if (zip_decompress_entry(&z, &z.entries[i], &out)) {
                if (bb_append_u8(&out, 0)) {
                    *out_bytes = out.data;
                    if (out_size) *out_size = out.len - 1u;
                    found = true;
                } else {
                    bb_free(&out);
                }
            }
            break;
        }
    }
    zip_free(&z);
    return found;
}
//END ZIP Parsing

//START Android Binary XML (AXML) String Pool Patcher
static u64 axml_read_len8(const u8* data, u64* io_pos, u64 limit) {
    if (*io_pos >= limit) return 0;
    u64 len = data[(*io_pos)++];
    if ((len & 0x80u) && *io_pos < limit) {
        len = ((len & 0x7Fu) << 8) | data[(*io_pos)++];
    }
    return len;
}

static u64 axml_read_len16(const u8* data, u64* io_pos, u64 limit) {
    if (*io_pos + 2u > limit) return 0;
    u64 len = rd_le16(data + *io_pos);
    *io_pos += 2u;
    if ((len & 0x8000u) && *io_pos + 2u <= limit) {
        len = ((len & 0x7FFFu) << 16) | rd_le16(data + *io_pos);
        *io_pos += 2u;
    }
    return len;
}

static b8 axml_write_len8(BYTE_BUF* b, u64 len) {
    if (len < 0x80u) return bb_append_u8(b, (u8)len);
    return bb_append_u8(b, (u8)(0x80u | ((len >> 8) & 0x7Fu))) && bb_append_u8(b, (u8)(len & 0xFFu));
}

static b8 axml_write_len16(BYTE_BUF* b, u64 len) {
    if (len < 0x8000u) return bb_append_le16(b, (u16)len);
    return bb_append_le16(b, (u16)(0x8000u | ((len >> 16) & 0x7FFFu))) && bb_append_le16(b, (u16)(len & 0xFFFFu));
}

static u64 utf8_char_count(const char* s, u64 byte_len) {
    u64 count = 0;
    for (u64 i = 0; i < byte_len; ++i) {
        if (((u8)s[i] & 0xC0u) != 0x80u) ++count;
    }
    return count;
}

static b8 utf8_to_utf16le_buf(const char* s, u64 byte_len, BYTE_BUF* out, u64* out_units) {
    *out_units = 0;
    u64 i = 0;
    while (i < byte_len) {
        u32 cp = 0;
        const u8 b0 = (u8)s[i];
        if (b0 < 0x80u) { cp = b0; i += 1; }
        else if ((b0 & 0xE0u) == 0xC0u && i + 1 < byte_len) { cp = ((u32)(b0 & 0x1Fu) << 6) | (u32)(s[i + 1] & 0x3Fu); i += 2; }
        else if ((b0 & 0xF0u) == 0xE0u && i + 2 < byte_len) { cp = ((u32)(b0 & 0x0Fu) << 12) | ((u32)(s[i + 1] & 0x3Fu) << 6) | (u32)(s[i + 2] & 0x3Fu); i += 3; }
        else if ((b0 & 0xF8u) == 0xF0u && i + 3 < byte_len) { cp = ((u32)(b0 & 0x07u) << 18) | ((u32)(s[i + 1] & 0x3Fu) << 12) | ((u32)(s[i + 2] & 0x3Fu) << 6) | (u32)(s[i + 3] & 0x3Fu); i += 4; }
        else { cp = '?'; i += 1; }
        if (cp < 0x10000u) {
            if (!bb_append_le16(out, (u16)cp)) return false;
            (*out_units)++;
        } else {
            cp -= 0x10000u;
            if (!bb_append_le16(out, (u16)(0xD800u + (cp >> 10))) || !bb_append_le16(out, (u16)(0xDC00u + (cp & 0x3FFu)))) return false;
            *out_units += 2;
        }
    }
    return true;
}

static b8 utf16le_to_utf8_buf(const u8* src, u64 units, BYTE_BUF* out) {
    for (u64 i = 0; i < units; ++i) {
        u32 cp = rd_le16(src + i * 2u);
        if (cp >= 0xD800u && cp <= 0xDBFFu && i + 1 < units) {
            const u32 lo = rd_le16(src + (i + 1u) * 2u);
            if (lo >= 0xDC00u && lo <= 0xDFFFu) {
                cp = 0x10000u + (((cp - 0xD800u) << 10) | (lo - 0xDC00u));
                ++i;
            }
        }
        if (cp < 0x80u) {
            if (!bb_append_u8(out, (u8)cp)) return false;
        } else if (cp < 0x800u) {
            if (!bb_append_u8(out, (u8)(0xC0u | (cp >> 6))) || !bb_append_u8(out, (u8)(0x80u | (cp & 0x3Fu)))) return false;
        } else if (cp < 0x10000u) {
            if (!bb_append_u8(out, (u8)(0xE0u | (cp >> 12))) || !bb_append_u8(out, (u8)(0x80u | ((cp >> 6) & 0x3Fu))) || !bb_append_u8(out, (u8)(0x80u | (cp & 0x3Fu)))) return false;
        } else {
            if (!bb_append_u8(out, (u8)(0xF0u | (cp >> 18))) || !bb_append_u8(out, (u8)(0x80u | ((cp >> 12) & 0x3Fu))) || !bb_append_u8(out, (u8)(0x80u | ((cp >> 6) & 0x3Fu))) || !bb_append_u8(out, (u8)(0x80u | (cp & 0x3Fu)))) return false;
        }
    }
    return bb_append_u8(out, 0);
}

b8 apk_axml_patch_strings(
    const u8* in_data,
    u64 in_size,
    const char* const* old_strings,
    const char* const* new_strings,
    u32 pair_count,
    u8** out_data,
    u64* out_size) {
    if (!in_data || in_size < 36u || !out_data || !out_size) return false;
    const u16 root_type = rd_le16(in_data);
    const u16 root_hdr = rd_le16(in_data + 2);
    const u32 root_size = rd_le32(in_data + 4);
    if (root_type != 0x0003u || root_hdr < 8u || root_size > in_size || root_hdr + 28u > root_size) return false;

    const u8* sp = in_data + root_hdr;
    const u16 sp_type = rd_le16(sp);
    const u16 sp_hdr = rd_le16(sp + 2);
    const u32 sp_size = rd_le32(sp + 4);
    if (sp_type != 0x0001u || sp_hdr < 28u || root_hdr + sp_size > root_size) return false;

    const u32 str_count = rd_le32(sp + 8);
    const u32 style_count = rd_le32(sp + 12);
    const u32 flags = rd_le32(sp + 16);
    const u32 strings_start = rd_le32(sp + 20);
    const u32 styles_start = rd_le32(sp + 24);
    const b8 is_utf8 = (flags & (1u << 8)) != 0;

    if ((u64)sp_hdr + (u64)(str_count + style_count) * 4u > sp_size || strings_start > sp_size) return false;
    const u64 style_bytes_size = (style_count > 0 && styles_start > 0 && styles_start <= sp_size) ? (sp_size - styles_start) : 0;

    BYTE_BUF new_offsets = {0}, new_str_data = {0};
    b8 ok = true;
    for (u32 i = 0; ok && i < str_count; ++i) {
        const u32 off = rd_le32(sp + sp_hdr + i * 4u);
        u64 abs_pos = (u64)strings_start + off;
        BYTE_BUF decoded = {0};
        if (abs_pos >= sp_size) {
            ok = false;
            break;
        }
        if (is_utf8) {
            (void)axml_read_len8(sp, &abs_pos, sp_size);
            const u64 byte_len = axml_read_len8(sp, &abs_pos, sp_size);
            if (abs_pos + byte_len > sp_size) { ok = false; break; }
            ok = bb_append(&decoded, sp + abs_pos, byte_len) && bb_append_u8(&decoded, 0);
        } else {
            const u64 units = axml_read_len16(sp, &abs_pos, sp_size);
            if (abs_pos + units * 2u > sp_size) { ok = false; break; }
            ok = utf16le_to_utf8_buf(sp + abs_pos, units, &decoded);
        }
        if (!ok) { bb_free(&decoded); break; }

        const char* final_str = (const char*)decoded.data;
        for (u32 p = 0; p < pair_count; ++p) {
            if (old_strings[p] && new_strings[p] && strcmp(final_str, old_strings[p]) == 0) {
                final_str = new_strings[p];
                break;
            }
        }
        const u64 final_len = strlen(final_str);
        ok = bb_append_le32(&new_offsets, (u32)new_str_data.len);
        if (is_utf8) {
            const u64 chars = utf8_char_count(final_str, final_len);
            ok = ok && axml_write_len8(&new_str_data, chars) && axml_write_len8(&new_str_data, final_len) &&
                 bb_append(&new_str_data, final_str, final_len) && bb_append_u8(&new_str_data, 0);
        } else {
            BYTE_BUF u16 = {0};
            u64 units = 0;
            ok = ok && utf8_to_utf16le_buf(final_str, final_len, &u16, &units) &&
                 axml_write_len16(&new_str_data, units) && bb_append(&new_str_data, u16.data, u16.len) && bb_append_le16(&new_str_data, 0);
            bb_free(&u16);
        }
        bb_free(&decoded);
    }

    // Pad string data to 4-byte boundary.
    while (ok && (new_str_data.len & 3u) != 0) ok = bb_append_u8(&new_str_data, 0);

    const u32 new_strings_start = (u32)sp_hdr + (str_count + style_count) * 4u;
    const u32 new_styles_start = style_bytes_size ? (u32)(new_strings_start + new_str_data.len) : 0;
    const u32 new_sp_size = (u32)(new_strings_start + new_str_data.len + style_bytes_size);
    const u64 tail_offset = (u64)root_hdr + sp_size;
    const u64 tail_size = (u64)root_size - tail_offset;
    const u32 new_root_size = (u32)((u64)root_hdr + new_sp_size + tail_size);

    BYTE_BUF out = {0};
    ok = ok && bb_append_le16(&out, root_type) && bb_append_le16(&out, root_hdr) && bb_append_le32(&out, new_root_size);
    if (root_hdr > 8u) ok = ok && bb_append(&out, in_data + 8, root_hdr - 8u);
    ok = ok &&
         bb_append_le16(&out, sp_type) &&
         bb_append_le16(&out, sp_hdr) &&
         bb_append_le32(&out, new_sp_size) &&
         bb_append_le32(&out, str_count) &&
         bb_append_le32(&out, style_count) &&
         bb_append_le32(&out, flags) &&
         bb_append_le32(&out, new_strings_start) &&
         bb_append_le32(&out, new_styles_start);
    if (sp_hdr > 28u) ok = ok && bb_append(&out, sp + 28, sp_hdr - 28u);
    ok = ok && bb_append(&out, new_offsets.data, new_offsets.len);
    if (style_count) ok = ok && bb_append(&out, sp + sp_hdr + str_count * 4u, (u64)style_count * 4u);
    ok = ok && bb_append(&out, new_str_data.data, new_str_data.len);
    if (style_bytes_size) ok = ok && bb_append(&out, sp + styles_start, style_bytes_size);
    if (tail_size) ok = ok && bb_append(&out, in_data + tail_offset, tail_size);

    bb_free(&new_offsets);
    bb_free(&new_str_data);
    if (!ok) {
        bb_free(&out);
        return false;
    }
    *out_data = out.data;
    *out_size = out.len;
    return true;
}
//END AXML Patcher

//START APK Signature Scheme v2
#define APK_SIG_BLOCK_V2_ID 0x7109871au
#define APK_SIG_BLOCK_PAD_ID 0x42726577u
#define APK_SIG_ALGO_ECDSA_SHA256 0x0201u
#define APK_DIGEST_CHUNK_SIZE (1024u * 1024u)
static const char s_apk_sig_magic[16] = "APK Sig Block 42";

typedef struct BYTE_SPAN {
    const u8* ptr;
    u64 len;
} BYTE_SPAN;

static void apk_v2_compute_digest(const BYTE_SPAN sections[3], u8 out_digest[32]) {
    u32 total_chunks = 0;
    for (u32 s = 0; s < 3; ++s) {
        if (sections[s].len == 0) continue;
        total_chunks += (u32)((sections[s].len + APK_DIGEST_CHUNK_SIZE - 1u) / APK_DIGEST_CHUNK_SIZE);
    }
    SHA256_CTX top;
    sha256_init(&top);
    const u8 top_prefix = 0x5Au;
    u8 cnt_le[4];
    wr_le32(cnt_le, total_chunks);
    sha256_update(&top, &top_prefix, 1);
    sha256_update(&top, cnt_le, 4);

    for (u32 s = 0; s < 3; ++s) {
        u64 off = 0;
        while (off < sections[s].len) {
            const u64 rem = sections[s].len - off;
            const u32 chunk_len = (u32)(rem > APK_DIGEST_CHUNK_SIZE ? APK_DIGEST_CHUNK_SIZE : rem);
            SHA256_CTX ch;
            sha256_init(&ch);
            const u8 ch_prefix = 0xA5u;
            u8 len_le[4];
            wr_le32(len_le, chunk_len);
            sha256_update(&ch, &ch_prefix, 1);
            sha256_update(&ch, len_le, 4);
            sha256_update(&ch, sections[s].ptr + off, chunk_len);
            u8 cd[32];
            sha256_final(&ch, cd);
            sha256_update(&top, cd, 32);
            off += chunk_len;
        }
    }
    sha256_final(&top, out_digest);
}

static b8 load_or_create_priv_key(const APK_SIGN_CONFIG* config, u8 out_key[32]) {
    if (config && config->key_file_path && config->key_file_path[0]) {
        if (filesystem_exists(config->key_file_path)) {
            u64 size = 0;
            u8* bytes = filesystem_read_file(config->key_file_path, &size);
            if (bytes && size >= 32u) {
                memcpy(out_key, bytes, 32);
                yfree(bytes);
                return true;
            }
            if (bytes) yfree(bytes);
        }
        // Generate deterministic non-zero key from seed or fallback text and persist it.
        const char* seed = (config->key_seed && config->key_seed[0]) ? config->key_seed : config->key_file_path;
        apk_sha256(seed, strlen(seed), out_key);
        out_key[0] |= 1u;
        out_key[31] |= 1u;
        filesystem_create_parent_folders(config->key_file_path);
        filesystem_write_file(config->key_file_path, out_key, 32);
        return true;
    }
    const char* seed = (config && config->key_seed && config->key_seed[0]) ? config->key_seed : "ywmaa-engine-apk-v2-default-key";
    apk_sha256(seed, strlen(seed), out_key);
    out_key[0] |= 1u;
    out_key[31] |= 1u;
    return true;
}

static b8 build_apk_signing_block(
    const u8 priv_key[32],
    const char* cert_cn,
    const u8 content_digest[32],
    BYTE_BUF* out_block) {
    u8 spki[91];
    if (!apk_ecdsa_p256_public_key(priv_key, spki)) return false;

    BYTE_BUF cert = {0}, digests = {0}, digest_entry = {0}, certs = {0}, signed_data = {0};
    BYTE_BUF sigs = {0}, sig_entry = {0}, signer = {0}, signers = {0}, v2_value = {0}, pairs = {0};
    b8 ok = build_self_signed_cert(priv_key, spki, cert_cn, &cert) &&
            bb_append_le32(&digest_entry, APK_SIG_ALGO_ECDSA_SHA256) &&
            bb_append_prefixed(&digest_entry, content_digest, 32) &&
            bb_append_prefixed(&digests, digest_entry.data, digest_entry.len) &&
            bb_append_prefixed(&certs, cert.data, cert.len) &&
            bb_append_prefixed(&signed_data, digests.data, digests.len) &&
            bb_append_prefixed(&signed_data, certs.data, certs.len) &&
            bb_append_le32(&signed_data, 0);  // additional attributes

    u8 sd_hash[32], sig_der[80];
    u32 sig_len = 0;
    if (ok) {
        apk_sha256(signed_data.data, signed_data.len, sd_hash);
        ok = apk_ecdsa_p256_sign_der(priv_key, sd_hash, sig_der, &sig_len);
    }
    ok = ok &&
         bb_append_le32(&sig_entry, APK_SIG_ALGO_ECDSA_SHA256) &&
         bb_append_prefixed(&sig_entry, sig_der, sig_len) &&
         bb_append_prefixed(&sigs, sig_entry.data, sig_entry.len) &&
         bb_append_prefixed(&signer, signed_data.data, signed_data.len) &&
         bb_append_prefixed(&signer, sigs.data, sigs.len) &&
         bb_append_prefixed(&signer, spki, 91) &&
         bb_append_prefixed(&signers, signer.data, signer.len) &&
         bb_append_prefixed(&v2_value, signers.data, signers.len) &&
         bb_append_le64(&pairs, 4u + v2_value.len) &&
         bb_append_le32(&pairs, APK_SIG_BLOCK_V2_ID) &&
         bb_append(&pairs, v2_value.data, v2_value.len);

    if (ok) {
        // Pad total APK Signing Block to a 4096-byte multiple (Verity padding ID).
        const u64 min_total = 8u + pairs.len + 8u + 16u;
        const u64 rem = min_total % 4096u;
        if (rem != 0) {
            u64 need = 4096u - rem;
            if (need < 12u) need += 4096u;
            ok = bb_append_le64(&pairs, need - 8u) &&
                 bb_append_le32(&pairs, APK_SIG_BLOCK_PAD_ID) &&
                 bb_append_zeros(&pairs, need - 12u);
        }
        const u64 size_of_block = pairs.len + 8u + 16u;
        ok = ok &&
             bb_append_le64(out_block, size_of_block) &&
             bb_append(out_block, pairs.data, pairs.len) &&
             bb_append_le64(out_block, size_of_block) &&
             bb_append(out_block, s_apk_sig_magic, 16);
    }

    bb_free(&cert); bb_free(&digests); bb_free(&digest_entry); bb_free(&certs); bb_free(&signed_data);
    bb_free(&sigs); bb_free(&sig_entry); bb_free(&signer); bb_free(&signers); bb_free(&v2_value); bb_free(&pairs);
    return ok;
}

static b8 sign_zip_bytes(const u8* zip_bytes, u64 zip_size, const APK_SIGN_CONFIG* config, const char* output_path, char* out_error, u64 error_size) {
    u64 eocd_off = 0;
    if (!zip_find_eocd(zip_bytes, zip_size, &eocd_off)) {
        set_err(out_error, error_size, "Invalid ZIP structure (missing EOCD).");
        return false;
    }
    const u64 cd_size = rd_le32(zip_bytes + eocd_off + 12);
    const u64 cd_offset = rd_le32(zip_bytes + eocd_off + 16);
    if (cd_offset > eocd_off || cd_size > eocd_off - cd_offset) {
        set_err(out_error, error_size, "Corrupt ZIP central directory offset.");
        return false;
    }

    // Section 1: ZIP entries [0, cd_offset), Section 3: CD [cd_offset, eocd_off), Section 4: EOCD [eocd_off, zip_size).
    const BYTE_SPAN sections[3] = {
        {zip_bytes, cd_offset},
        {zip_bytes + cd_offset, eocd_off - cd_offset},
        {zip_bytes + eocd_off, zip_size - eocd_off},
    };
    u8 content_digest[32];
    apk_v2_compute_digest(sections, content_digest);

    u8 priv_key[32];
    load_or_create_priv_key(config, priv_key);
    BYTE_BUF sig_block = {0};
    if (!build_apk_signing_block(priv_key, config ? config->cert_cn : 0, content_digest, &sig_block)) {
        bb_free(&sig_block);
        set_err(out_error, error_size, "Failed to build APK v2 signing block.");
        return false;
    }

    const u64 final_size = zip_size + sig_block.len;
    u8* final_buf = yallocate_aligned(final_size, 16, MEMORY_TAG_RESOURCE);
    if (!final_buf) {
        bb_free(&sig_block);
        set_err(out_error, error_size, "Out of memory writing signed APK.");
        return false;
    }
    memcpy(final_buf, zip_bytes, (size_t)cd_offset);
    memcpy(final_buf + cd_offset, sig_block.data, (size_t)sig_block.len);
    memcpy(final_buf + cd_offset + sig_block.len, zip_bytes + cd_offset, (size_t)(zip_size - cd_offset));
    // Update EOCD central directory offset to point past the inserted APK Signing Block.
    wr_le32(final_buf + eocd_off + sig_block.len + 16u, (u32)(cd_offset + sig_block.len));

    filesystem_create_parent_folders(output_path);
    const b8 ok = filesystem_write_file(output_path, final_buf, final_size);
    if (!ok) set_err(out_error, error_size, "Failed to write signed APK '%s'.", output_path);

    yfree(final_buf);
    bb_free(&sig_block);
    return ok;
}

static b8 ends_with_ci(const char* s, const char* suffix) {
    const u64 sl = strlen(s), xl = strlen(suffix);
    if (sl < xl) return false;
    const char* a = s + sl - xl;
    for (u64 i = 0; i < xl; ++i) {
        char ca = a[i], cb = suffix[i];
        if (ca >= 'A' && ca <= 'Z') ca = (char)(ca - 'A' + 'a');
        if (cb >= 'A' && cb <= 'Z') cb = (char)(cb - 'A' + 'a');
        if (ca != cb) return false;
    }
    return true;
}

static b8 is_meta_inf_sig(const char* name) {
    if (strncmp(name, "META-INF/", 9) != 0) return false;
    return strcmp(name, "META-INF/MANIFEST.MF") == 0 ||
           ends_with_ci(name, ".SF") ||
           ends_with_ci(name, ".RSA") ||
           ends_with_ci(name, ".DSA") ||
           ends_with_ci(name, ".EC");
}

static b8 is_launcher_icon(const char* name) {
    return strncmp(name, "res/mipmap", 10) == 0 && strstr(name, "ic_launcher") != 0 && ends_with_ci(name, ".png");
}

static const char* path_basename(const char* p) {
    const char* s = strrchr(p, '/');
    const char* b = strrchr(p, '\\');
    if (b && (!s || b > s)) s = b;
    return s ? s + 1 : p;
}

b8 apk_repackage_and_sign(
    const char* template_apk_path,
    const char* output_apk_path,
    const APK_SIGN_CONFIG* config,
    char* out_error,
    u64 error_size) {
    if (!template_apk_path || !output_apk_path) {
        set_err(out_error, error_size, "Missing APK input/output path.");
        return false;
    }
    u64 tpl_size = 0;
    u8* tpl_raw = filesystem_read_file(template_apk_path, &tpl_size);
    if (!tpl_raw) {
        set_err(out_error, error_size, "Template APK not found: '%s'.", template_apk_path);
        return false;
    }
    ZIP_ARCHIVE z;
    if (!zip_parse(tpl_raw, tpl_size, &z)) {
        zip_free(&z);
        set_err(out_error, error_size, "Template APK is not a valid ZIP: '%s'.", template_apk_path);
        return false;
    }

    u8* icon_bytes = 0;
    u64 icon_size = 0;
    if (config && config->icon_png_path && config->icon_png_path[0]) {
        icon_bytes = filesystem_read_file(config->icon_png_path, &icon_size);
    }

    const char* abi = (config && config->extra_lib_abi && config->extra_lib_abi[0]) ? config->extra_lib_abi : "arm64-v8a";
    BYTE_BUF data_out = {0}, cd_out = {0};
    u32 out_count = 0;
    b8 ok = true;

    for (u32 i = 0; ok && i < z.entry_count; ++i) {
        const ZIP_ENTRY* e = &z.entries[i];
        if (is_meta_inf_sig(e->name)) continue;
        if (config && config->strip_template_assets && strncmp(e->name, "assets/", 7) == 0) continue;
        if (config && config->pak_path && config->pak_path[0] && strcmp(e->name, "assets/game.ypak") == 0) continue;

        // Replace launcher icon PNGs when provided.
        if (icon_bytes && is_launcher_icon(e->name)) {
            ok = zip_write_entry_record(&data_out, &cd_out, e->name, 0, 0, 0, 0, ypak_crc32(icon_bytes, icon_size), icon_bytes, icon_size, icon_size, e->ext_attr, 4);
            ++out_count;
            continue;
        }

        // Patch AndroidManifest.xml string pool if package_name or app_label requested.
        if (config && ((config->package_name && config->package_name[0]) || (config->app_label && config->app_label[0])) &&
            strcmp(e->name, "AndroidManifest.xml") == 0) {
            BYTE_BUF raw_xml = {0};
            if (!zip_decompress_entry(&z, e, &raw_xml)) {
                bb_free(&raw_xml);
                set_err(out_error, error_size, "Failed to decompress AndroidManifest.xml.");
                ok = false;
                break;
            }
            const char* olds[4];
            const char* news[4];
            u32 pc = 0;
            if (config->package_name && config->package_name[0]) {
                olds[pc] = "com.ywmaa.template"; news[pc] = config->package_name; ++pc;
                olds[pc] = "com.ywmaa.ywmaaengine"; news[pc] = config->package_name; ++pc;
            }
            if (config->app_label && config->app_label[0]) {
                olds[pc] = "YwmaaGame"; news[pc] = config->app_label; ++pc;
                olds[pc] = "YwmaaEngine"; news[pc] = config->app_label; ++pc;
            }
            u8* patched = 0;
            u64 patched_size = 0;
            if (apk_axml_patch_strings(raw_xml.data, raw_xml.len, olds, news, pc, &patched, &patched_size)) {
                ok = zip_write_entry_record(&data_out, &cd_out, e->name, 0, 0, 0, 0, ypak_crc32(patched, patched_size), patched, patched_size, patched_size, e->ext_attr, 4);
                yfree(patched);
            } else {
                ok = zip_write_entry_record(&data_out, &cd_out, e->name, 0, 0, 0, 0, ypak_crc32(raw_xml.data, raw_xml.len), raw_xml.data, raw_xml.len, raw_xml.len, e->ext_attr, 4);
            }
            bb_free(&raw_xml);
            ++out_count;
            continue;
        }

        // Preserve original compression & payload verbatim; maintain required alignment for uncompressed .so / resources.arsc.
        u32 align = 0;
        if (e->method == 0) {
            if (ends_with_ci(e->name, ".so")) align = 16384u;
            else if (strcmp(e->name, "resources.arsc") == 0) align = 4u;
        }
        ok = zip_write_entry_record(
            &data_out, &cd_out, e->name, e->method, e->flags, e->mod_time, e->mod_date,
            e->crc32, z.raw + e->data_offset, e->comp_size, e->uncomp_size, e->ext_attr, align);
        ++out_count;
    }

    // Inject assets/game.ypak (Stored, 4-byte aligned so AAsset reads/mmap fast).
    if (ok && config && config->pak_path && config->pak_path[0]) {
        u64 pak_size = 0;
        u8* pak_bytes = filesystem_read_file(config->pak_path, &pak_size);
        if (!pak_bytes) {
            set_err(out_error, error_size, "Failed to read game.ypak at '%s'.", config->pak_path);
            ok = false;
        } else {
            ok = zip_write_entry_record(&data_out, &cd_out, "assets/game.ypak", 0, 0, 0, 0, ypak_crc32(pak_bytes, pak_size), pak_bytes, pak_size, pak_size, 0, 4);
            ++out_count;
            yfree(pak_bytes);
        }
    }

    // Inject extra native libraries under lib/<abi>/ (Stored, 16KB page aligned for Android 15).
    for (u32 i = 0; ok && config && i < config->extra_lib_count; ++i) {
        const APK_EXTRA_LIB* lib = &config->extra_libs[i];
        u64 lsize = 0;
        u8* lbytes = filesystem_read_file(lib->source_path, &lsize);
        if (!lbytes) {
            set_err(out_error, error_size, "Failed to read extra library '%s'.", lib->source_path);
            ok = false;
            break;
        }
        char entry_name[VFS_PATH_MAX];
        const char* base = (lib->entry_name && lib->entry_name[0]) ? lib->entry_name : path_basename(lib->source_path);
        snprintf(entry_name, sizeof(entry_name), "lib/%s/%s", abi, base);
        ok = zip_write_entry_record(&data_out, &cd_out, entry_name, 0, 0, 0, 0, ypak_crc32(lbytes, lsize), lbytes, lsize, lsize, 0, 16384u);
        ++out_count;
        yfree(lbytes);
    }

    const u64 cd_offset = data_out.len;
    const u64 cd_size = cd_out.len;
    ok = ok && bb_append(&data_out, cd_out.data, cd_out.len) && zip_append_eocd(&data_out, out_count, cd_size, cd_offset);
    if (ok) ok = sign_zip_bytes(data_out.data, data_out.len, config, output_apk_path, out_error, error_size);

    yfree(icon_bytes);
    bb_free(&cd_out);
    bb_free(&data_out);
    zip_free(&z);
    return ok;
}

b8 apk_v2_sign_file(const char* input_apk_path, const char* output_apk_path, const APK_SIGN_CONFIG* config, char* out_error, u64 error_size) {
    u64 size = 0;
    u8* raw = filesystem_read_file(input_apk_path, &size);
    if (!raw) {
        set_err(out_error, error_size, "Failed to read APK '%s'.", input_apk_path);
        return false;
    }
    const b8 ok = sign_zip_bytes(raw, size, config, output_apk_path, out_error, error_size);
    yfree(raw);
    return ok;
}

static b8 rd_prefixed(const u8* buf, u64 limit, u64* io_pos, const u8** out_ptr, u32* out_len) {
    if (*io_pos + 4u > limit) return false;
    const u32 n = rd_le32(buf + *io_pos);
    *io_pos += 4u;
    if (*io_pos + n > limit) return false;
    *out_ptr = buf + *io_pos;
    *out_len = n;
    *io_pos += n;
    return true;
}

b8 apk_v2_verify_file(const char* apk_path, APK_VERIFY_RESULT* out_result) {
    if (!out_result) return false;
    memset(out_result, 0, sizeof(*out_result));
    u64 file_size = 0;
    u8* raw = filesystem_read_file(apk_path, &file_size);
    if (!raw) {
        snprintf(out_result->message, sizeof(out_result->message), "Failed to open '%s'.", apk_path ? apk_path : "");
        return false;
    }
    b8 ok = false;
    u64 eocd_off = 0;
    if (!zip_find_eocd(raw, file_size, &eocd_off)) {
        snprintf(out_result->message, sizeof(out_result->message), "Missing ZIP EOCD.");
        goto done;
    }
    const u64 cd_size = rd_le32(raw + eocd_off + 12);
    const u64 cd_offset = rd_le32(raw + eocd_off + 16);
    if (cd_offset < 32u || cd_offset > eocd_off || cd_size > eocd_off - cd_offset) {
        snprintf(out_result->message, sizeof(out_result->message), "Missing APK Signing Block.");
        goto done;
    }
    if (memcmp(raw + cd_offset - 16u, s_apk_sig_magic, 16) != 0) {
        snprintf(out_result->message, sizeof(out_result->message), "APK Sig Block 42 magic not found.");
        goto done;
    }
    const u64 footer_size = rd_le64(raw + cd_offset - 24u);
    if (footer_size < 24u || footer_size + 8u > cd_offset) {
        snprintf(out_result->message, sizeof(out_result->message), "Invalid APK Signing Block footer size.");
        goto done;
    }
    const u64 block_start = cd_offset - (footer_size + 8u);
    const u64 header_size = rd_le64(raw + block_start);
    if (header_size != footer_size) {
        snprintf(out_result->message, sizeof(out_result->message), "APK Signing Block size mismatch.");
        goto done;
    }
    out_result->has_sig_block = true;

    const u8* pairs = raw + block_start + 8u;
    const u64 pairs_len = footer_size - 24u;
    const u8* v2_val = 0;
    u64 v2_len = 0;
    for (u64 pos = 0; pos + 12u <= pairs_len;) {
        const u64 pair_len = rd_le64(pairs + pos);
        pos += 8u;
        if (pair_len < 4u || pos + pair_len > pairs_len) break;
        const u32 id = rd_le32(pairs + pos);
        if (id == APK_SIG_BLOCK_V2_ID) {
            v2_val = pairs + pos + 4u;
            v2_len = pair_len - 4u;
            break;
        }
        pos += pair_len;
    }
    if (!v2_val) {
        snprintf(out_result->message, sizeof(out_result->message), "APK Signature Scheme v2 block (0x7109871a) not found.");
        goto done;
    }

    u64 p = 0;
    const u8 *signers = 0, *signer = 0, *signed_data = 0, *sigs = 0, *pub_key = 0;
    u32 signers_len = 0, signer_len = 0, sd_len = 0, sigs_len = 0, pk_len = 0;
    if (!rd_prefixed(v2_val, v2_len, &p, &signers, &signers_len)) goto malformed;
    p = 0;
    if (!rd_prefixed(signers, signers_len, &p, &signer, &signer_len)) goto malformed;
    p = 0;
    if (!rd_prefixed(signer, signer_len, &p, &signed_data, &sd_len) ||
        !rd_prefixed(signer, signer_len, &p, &sigs, &sigs_len) ||
        !rd_prefixed(signer, signer_len, &p, &pub_key, &pk_len)) {
        goto malformed;
    }

    // Parse digests & cert from signed_data.
    const u8 *digests = 0, *digest_entry = 0, *digest_bytes = 0, *certs = 0, *cert0 = 0;
    u32 digests_len = 0, de_len = 0, db_len = 0, certs_len = 0, cert0_len = 0;
    p = 0;
    if (!rd_prefixed(signed_data, sd_len, &p, &digests, &digests_len) ||
        !rd_prefixed(signed_data, sd_len, &p, &certs, &certs_len)) {
        goto malformed;
    }
    p = 0;
    if (!rd_prefixed(digests, digests_len, &p, &digest_entry, &de_len) || de_len < 8u) goto malformed;
    const u32 digest_algo = rd_le32(digest_entry);
    p = 4;
    if (!rd_prefixed(digest_entry, de_len, &p, &digest_bytes, &db_len) || db_len != 32u) goto malformed;
    p = 0;
    if (!rd_prefixed(certs, certs_len, &p, &cert0, &cert0_len)) goto malformed;
    out_result->cert_size = cert0_len;
    out_result->algorithm_id = digest_algo;

    // Parse signature entry.
    const u8 *sig_entry = 0, *sig_bytes = 0;
    u32 se_len = 0, sb_len = 0;
    p = 0;
    if (!rd_prefixed(sigs, sigs_len, &p, &sig_entry, &se_len) || se_len < 8u) goto malformed;
    const u32 sig_algo = rd_le32(sig_entry);
    p = 4;
    if (!rd_prefixed(sig_entry, se_len, &p, &sig_bytes, &sb_len)) goto malformed;

    if (digest_algo != APK_SIG_ALGO_ECDSA_SHA256 || sig_algo != APK_SIG_ALGO_ECDSA_SHA256 || pk_len != 91u) {
        snprintf(out_result->message, sizeof(out_result->message), "Unsupported APK v2 algorithm (0x%x) or key length (%u).", sig_algo, pk_len);
        goto done;
    }

    // Recompute APK v2 digest with EOCD cd_offset set to pre-sigblock `block_start`.
    const u64 eocd_len = file_size - eocd_off;
    u8* eocd_copy = yallocate_aligned(eocd_len, 8, MEMORY_TAG_RESOURCE);
    if (!eocd_copy) goto done;
    memcpy(eocd_copy, raw + eocd_off, (size_t)eocd_len);
    wr_le32(eocd_copy + 16u, (u32)block_start);

    const BYTE_SPAN sections[3] = {
        {raw, block_start},
        {raw + cd_offset, eocd_off - cd_offset},
        {eocd_copy, eocd_len},
    };
    u8 actual_digest[32];
    apk_v2_compute_digest(sections, actual_digest);
    yfree(eocd_copy);

    out_result->digest_ok = (memcmp(actual_digest, digest_bytes, 32) == 0);
    u8 sd_hash[32];
    apk_sha256(signed_data, sd_len, sd_hash);
    out_result->signature_ok = apk_ecdsa_p256_verify_der(pub_key, sd_hash, sig_bytes, sb_len);
    out_result->ok = out_result->digest_ok && out_result->signature_ok;
    if (out_result->ok) {
        snprintf(out_result->message, sizeof(out_result->message), "APK v2 signature verified (ECDSA-SHA256 P-256).");
        ok = true;
    } else if (!out_result->digest_ok) {
        snprintf(out_result->message, sizeof(out_result->message), "APK v2 content digest mismatch.");
    } else {
        snprintf(out_result->message, sizeof(out_result->message), "APK v2 ECDSA signature verification failed.");
    }
    goto done;

malformed:
    snprintf(out_result->message, sizeof(out_result->message), "Malformed APK v2 signing block.");
done:
    yfree(raw);
    return ok;
}
//END APK Signature Scheme v2
