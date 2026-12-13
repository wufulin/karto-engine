// BC1 (RGBA & RGB) / BC2 / BC3 → ASTC 4x4 transcoder (bc2astc_core.h, nvn_bc2astc.c): per-category error against bcdec,
// with ARM's astcenc (full mode) and a built-in spec ASTC 4x4 block decoder (--unit mode, ASan+UBSan).
// Usage: t_bc2astc [-v] [--unit]

#define BCDEC_IMPLEMENTATION
#define BCDEC_STATIC
#define BCDEC_BC4BC5_PRECISE
#include "../../../third_party/bcdec/bcdec.h"
#include "../bc2astc_core.h"
#include "../nvn_bc2astc.h"
#include "../nvn_bc_xlat.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

char *mkdtemp(char *);   // POSIX; not visible under the default feature level here
static int checks, fails, verbose;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("  ✗ "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint64_t rng = 0x9E3779B97F4A7C15ull;
static uint32_t rnd32(void) { rng ^= rng << 13; rng ^= rng >> 7; rng ^= rng << 17; return (uint32_t)(rng >> 16); }
static uint32_t rndn(uint32_t n) { return rnd32() % n; }

static char tmpdir[256]; static const char *astcenc;

// ---------- Built-in spec ASTC 4x4 LDR decoder for all layouts emitted by bc2astc_body.inc (used in --unit mode) ----------
static uint32_t get_bits(const uint32_t w[4], uint32_t pos, uint32_t n) {
    uint32_t v = 0;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t p = pos + i;
        if (p < 128u && ((w[p >> 5] >> (p & 31u)) & 1u)) v |= 1u << i;
    }
    return v;
}
static void decode_trit_group(uint32_t T, uint32_t t[5]) {
    uint32_t C, b7 = (T >> 7) & 1u;
    if (((T >> 2) & 7u) == 7u) { C = (((T >> 5) & 7u) << 2) | (T & 3u); t[4] = 2; t[3] = 2; }
    else { C = T & 31u; if (((T >> 5) & 3u) == 3u) { t[4] = 2; t[3] = b7; } else { t[4] = b7; t[3] = (T >> 5) & 3u; } }
    if ((C & 3u) == 3u) { t[2] = 2; t[1] = (C >> 4) & 1u; t[0] = (((C >> 3) & 1u) << 1) | (((C >> 2) & 1u) & ~((C >> 3) & 1u) & 1u); }
    else if (((C >> 2) & 3u) == 3u) { t[2] = 2; t[1] = 2; t[0] = C & 3u; }
    else { t[2] = (C >> 4) & 1u; t[1] = (C >> 2) & 3u; t[0] = (((C >> 1) & 1u) << 1) | ((C & 1u) & ~((C >> 1) & 1u) & 1u); }
}
static void decode_ise_trit(const uint32_t src[4], uint32_t pos, uint32_t n, uint32_t nb, uint32_t *out) {
    uint32_t total = n * nb + (n * 8u + 4u) / 5u, lim = pos + total, p = pos;
    for (uint32_t g = 0; g < n; g += 5) {
        uint32_t m[5] = {0}, tb = 0;
        uint32_t n0 = (p + nb <= lim) ? nb : (p < lim ? lim - p : 0); m[0] = get_bits(src, p, n0); p += nb;
        uint32_t t0 = (p + 2 <= lim) ? 2 : (p < lim ? lim - p : 0); tb |= get_bits(src, p, t0); p += 2;
        uint32_t n1 = (p + nb <= lim) ? nb : (p < lim ? lim - p : 0); m[1] = get_bits(src, p, n1); p += nb;
        uint32_t t1 = (p + 2 <= lim) ? 2 : (p < lim ? lim - p : 0); tb |= get_bits(src, p, t1) << 2; p += 2;
        uint32_t n2 = (p + nb <= lim) ? nb : (p < lim ? lim - p : 0); m[2] = get_bits(src, p, n2); p += nb;
        uint32_t t2 = (p + 1 <= lim) ? 1 : 0; tb |= get_bits(src, p, t2) << 4; p += 1;
        uint32_t n3 = (p + nb <= lim) ? nb : (p < lim ? lim - p : 0); m[3] = get_bits(src, p, n3); p += nb;
        uint32_t t3 = (p + 2 <= lim) ? 2 : (p < lim ? lim - p : 0); tb |= get_bits(src, p, t3) << 5; p += 2;
        uint32_t n4 = (p + nb <= lim) ? nb : (p < lim ? lim - p : 0); m[4] = get_bits(src, p, n4); p += nb;
        uint32_t t4 = (p + 1 <= lim) ? 1 : 0; tb |= get_bits(src, p, t4) << 7; p += 1;
        uint32_t tr[5]; decode_trit_group(tb, tr);
        for (uint32_t k = 0; k < 5 && g + k < n; k++) out[g + k] = (tr[k] << nb) | m[k];
    }
}
static void decode_cem_pair(uint32_t cem, const int v[8], int e0[4], int e1[4]) {
    if (cem == 8u) {
        int s0 = v[0] + v[2] + v[4], s1 = v[1] + v[3] + v[5];
        if (s1 >= s0) { e0[0] = v[0]; e0[1] = v[2]; e0[2] = v[4]; e0[3] = 255; e1[0] = v[1]; e1[1] = v[3]; e1[2] = v[5]; e1[3] = 255; }
        else { e0[0] = (v[1] + v[5]) >> 1; e0[1] = (v[3] + v[5]) >> 1; e0[2] = v[5]; e0[3] = 255; e1[0] = (v[0] + v[4]) >> 1; e1[1] = (v[2] + v[4]) >> 1; e1[2] = v[4]; e1[3] = 255; }
    } else {   // CEM 12 (LDR RGBA Direct)
        int s0 = v[0] + v[2] + v[4], s1 = v[1] + v[3] + v[5];
        if (s1 >= s0) { e0[0] = v[0]; e0[1] = v[2]; e0[2] = v[4]; e0[3] = v[6]; e1[0] = v[1]; e1[1] = v[3]; e1[2] = v[5]; e1[3] = v[7]; }
        else { e0[0] = (v[1] + v[5]) >> 1; e0[1] = (v[3] + v[5]) >> 1; e0[2] = v[5]; e0[3] = v[7]; e1[0] = (v[0] + v[4]) >> 1; e1[1] = (v[2] + v[4]) >> 1; e1[2] = v[4]; e1[3] = v[6]; }
    }
}
static int astc_soft_decode(const uint8_t blk[16], uint8_t rgba[16][4]) {
    uint32_t w[4]; memcpy(w, blk, 16);
    if ((w[0] & 0xfffu) == 0xdfcu) {   // constant-colour void-extent
        uint8_t c[4] = { (uint8_t)(w[2] >> 8), (uint8_t)(w[2] >> 24), (uint8_t)(w[3] >> 8), (uint8_t)(w[3] >> 24) };
        for (int i = 0; i < 16; i++) memcpy(rgba[i], c, 4);
        return 0;
    }
    uint32_t mode = get_bits(w, 0, 11), parts = get_bits(w, 11, 2) + 1u;
    uint32_t dual = (mode >> 10) & 1u, is_trit_w = (mode & 0x3ffu) == 0x051u;
    uint32_t nw = dual ? 32u : 16u, wbits = is_trit_w ? (nw * 8u + 4u) / 5u : nw * 2u;
    uint32_t rev_w[4] = {0};
    for (uint32_t i = 0; i < wbits; i++) if (bca_getb(w, 127u - i)) bca_putl(rev_w, i, 128, 1, 1);
    uint32_t wq[32] = {0}, wvals[32] = {0};
    if (is_trit_w) { decode_ise_trit(rev_w, 0, nw, 0, wq); for (uint32_t i = 0; i < nw; i++) wvals[i] = wq[i] * 32u; }
    else { for (uint32_t i = 0; i < nw; i++) { wq[i] = get_bits(rev_w, 2 * i, 2); wvals[i] = bca_w4[wq[i]]; } }
    uint32_t ccs = dual ? get_bits(w, 128u - wbits - 2u, 2) : 4u;
    if (parts == 1u) {
        uint32_t cem = get_bits(w, 13, 4);
        int v[8] = {0}, e0[4], e1[4];
        if (mode == 0x042u || (mode == 0x051u && cem == 8u) || (mode == 0x451u && cem == 8u)) {
            uint32_t nv = cem == 12u ? 8u : 6u;
            for (uint32_t i = 0; i < nv; i++) v[i] = (int)get_bits(w, 17 + 8 * i, 8);
        } else if (mode == 0x451u && cem == 12u) {
            for (uint32_t i = 0; i < 8; i++) { uint32_t q = get_bits(w, 17 + 7 * i, 7); v[i] = (int)((q << 1) | (q >> 6)); }
        } else if (mode == 0x442u && cem == 12u) {
            uint32_t raw[8]; decode_ise_trit(w, 17, 8, 4, raw);
            for (uint32_t i = 0; i < 8; i++) {
                int found = 0;
                for (int l = 0; l < 48; l++) if (bca_raw48[l] == raw[i]) { v[i] = bca_unq48[l]; found = 1; break; }
                if (!found) return -1;
            }
        } else return -2;
        decode_cem_pair(cem, v, e0, e1);
        for (uint32_t i = 0; i < 16; i++) {
            for (uint32_t ch = 0; ch < 4; ch++) {
                uint32_t wt = (dual && ch == ccs) ? wvals[2 * i + 1] : (dual ? wvals[2 * i] : wvals[i]);
                rgba[i][ch] = (uint8_t)bca_lerp(e0[ch], e1[ch], (s32)wt);
            }
        }
        return 0;
    }
    if (parts == 2u && mode == 0x051u) {
        uint32_t seed = get_bits(w, 13, 10), cem_sel = get_bits(w, 23, 6);
        if (cem_sel != (8u << 2)) return -3;
        uint32_t pmask = 0; int found = 0;
        for (int i = 0; i < 64; i++) if ((bca_p2[i] >> 16) == seed) { pmask = bca_p2[i] & 0xffffu; found = 1; break; }
        if (!found) return -4;
        int e0[2][4], e1[2][4];
        for (uint32_t p = 0; p < 2; p++) {
            int v[8] = {0};
            for (uint32_t j = 0; j < 6; j++) { uint32_t q = get_bits(w, 29 + 6 * (p * 6 + j), 6); v[j] = (int)((q << 2) | (q >> 4)); }
            decode_cem_pair(8u, v, e0[p], e1[p]);
        }
        for (uint32_t i = 0; i < 16; i++) {
            uint32_t p = (pmask >> i) & 1u;
            for (uint32_t ch = 0; ch < 4; ch++) rgba[i][ch] = (uint8_t)bca_lerp(e0[p][ch], e1[p][ch], (s32)wvals[i]);
        }
        return 0;
    }
    return -5;
}

// ---------- ASTC decode through astcenc: N blocks in one row-major image (nbx wide) → RGBA8 pixels (4*nbx wide) ----------
static int astc_decode(const uint8_t *blocks, int nbx, int nby, int srgb, uint8_t *rgba) {
    char in[300], out[300], cmd[900];
    snprintf(in, sizeof in, "%s/in.astc", tmpdir); snprintf(out, sizeof out, "%s/out.ktx", tmpdir);
    FILE *f = fopen(in, "wb"); if (!f) return -1;
    int w = nbx * 4, h = nby * 4;
    uint8_t hd[16] = {0x13, 0xAB, 0xA1, 0x5C, 4, 4, 1, (uint8_t)w, (uint8_t)(w >> 8), (uint8_t)(w >> 16), (uint8_t)h, (uint8_t)(h >> 8), (uint8_t)(h >> 16), 1, 0, 0};
    fwrite(hd, 1, 16, f); fwrite(blocks, 16, (size_t)nbx * nby, f); fclose(f);
    snprintf(out, sizeof out, "%s/out.tga", tmpdir);
    snprintf(cmd, sizeof cmd, "\"%s\" %s \"%s\" \"%s\" >/dev/null 2>&1", astcenc, srgb ? "-ds" : "-dl", in, out);
    if (system(cmd) != 0) return -2;
    f = fopen(out, "rb"); if (!f) return -3;
    fseek(f, 0, SEEK_END); long fs = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t *d = malloc(fs); if (fread(d, 1, fs, f) != (size_t)fs) { fclose(f); free(d); return -4; } fclose(f);
    int type = d[2], bpp = d[16], top = (d[17] >> 5) & 1, tw = d[12] | d[13] << 8, th = d[14] | d[15] << 8;
    if ((type != 2 && type != 10) || bpp != 32 || tw != w || th != h) { free(d); return -5; }
    const uint8_t *p = d + 18 + d[0]; size_t npx = (size_t)w * h, i = 0; uint8_t *lin = malloc(npx * 4);
    while (i < npx) {
        if (type == 2) { memcpy(lin + i * 4, p, 4); p += 4; i++; continue; }
        int hd = *p++, cnt = (hd & 127) + 1;
        for (int k = 0; k < cnt && i < npx; k++, i++) { memcpy(lin + i * 4, p, 4); if (hd & 128) continue; p += 4; }
        if (hd & 128) p += 4;
    }
    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
        const uint8_t *s = lin + ((size_t)(top ? y : h - 1 - y) * w + x) * 4; uint8_t *o = rgba + ((size_t)y * w + x) * 4;
        o[0] = s[2]; o[1] = s[1]; o[2] = s[0]; o[3] = s[3];
    }
    free(lin); free(d);
    return 0;
}

// ---------- block generators ----------
enum { K1 = NVN_BCA_BC1_RGBA, K2 = NVN_BCA_BC2, K3 = NVN_BCA_BC3, K4 = NVN_BCA_BC1_RGB };
typedef struct { const char *name; int kind; void (*gen)(uint8_t b[16]); int (*ok)(const uint8_t b[16]); int layout, swap, max_rgb; double psnr_rgb; int max_a; double psnr_a; } cat_t;

static void put16(uint8_t *b, uint32_t v) { b[0] = (uint8_t)v; b[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *b, uint32_t v) { put16(b, v & 0xffff); put16(b + 2, v >> 16); }
static uint32_t get32(const uint8_t *b) { return b[0] | b[1] << 8 | b[2] << 16 | (uint32_t)b[3] << 24; }
static void colblk(uint8_t *b, uint32_t c0, uint32_t c1, uint32_t ix) { put16(b, c0); put16(b + 2, c1); put32(b + 4, ix); }
static uint32_t rampidx(void) { uint32_t ix = 0; for (int i = 0; i < 16; i++) ix |= (uint32_t)(((i & 3) + (i >> 2)) * 3 / 6) << (2 * i); return ix; }
static uint32_t rnd565(void) { return rndn(65536); }
static void esums(const uint8_t *cb, int *s0, int *s1) {
    uint32_t w[4] = {get32(cb), 0, 0, 0}; int ref[16]; bca_col(w[0] & 0xffff, w[0] >> 16, 0, ref);
    *s0 = ref[0] + ref[1] + ref[2]; *s1 = ref[4] + ref[5] + ref[6];
}
static int sums7(const uint8_t *cb, int *s0, int *s1) {
    uint32_t w = get32(cb); int ref[16]; bca_col(w & 0xffff, w >> 16, 1, ref); *s0 = 0; *s1 = 0;
    for (int c = 0; c < 3; c++) { int q0 = bca_near7(ref[c]), q1 = bca_near7(ref[4 + c]); *s0 += (q0 << 1) | (q0 >> 6); *s1 += (q1 << 1) | (q1 >> 6); }
    return 0;
}

static void g_bc1_op(uint8_t *b) { uint32_t a = rnd565(), c = rnd565(); if (a == c) c ^= 0x20; if (a < c) { uint32_t t = a; a = c; c = t; } colblk(b, a, c, rnd32()); }
static int ok_bc1_noswap(const uint8_t *b) { int s0, s1; esums(b, &s0, &s1); return s1 >= s0; }
static int ok_bc1_swap(const uint8_t *b) { int s0, s1; esums(b, &s0, &s1); return s1 < s0; }
static void g_bc1_ramp(uint8_t *b) { uint32_t a = rnd565(), c = (a & 0xffe0) ^ 0x0841; if (a < c) { uint32_t t = a; a = c; c = t; } colblk(b, a, c, rampidx()); }
static void g_bc1_pt(uint8_t *b) { uint32_t a = rnd565(), c = rnd565(); if (a > c) { uint32_t t = a; a = c; c = t; } colblk(b, a, c, rnd32()); }
static int ok_pt_noswap(const uint8_t *b) { int s0, s1; sums7(b, &s0, &s1); return s1 >= s0; }
static int ok_pt_swap(const uint8_t *b) { int s0, s1; sums7(b, &s0, &s1); return s1 < s0; }
static void g_bc1_pt_no3(uint8_t *b) { uint32_t a = rnd565(), c = rnd565(); if (a > c) { uint32_t t = a; a = c; c = t; } uint32_t ix = 0; for (int i = 0; i < 16; i++) ix |= rndn(3) << (2 * i); colblk(b, a, c, ix); }
static void g_bc1_pt_edge(uint8_t *b) {
    uint32_t pick = rndn(4); uint32_t a = pick == 0 ? 0 : rnd565(), c = pick == 1 ? 0xffff : rnd565(); if (a > c) { uint32_t t = a; a = c; c = t; } colblk(b, a, c, rnd32()); }
static void g_bc1_solid(uint8_t *b) { uint32_t a = rnd565(); colblk(b, a, a, rnd32()); }
static void g_bc1_all(uint8_t *b) { for (int i = 0; i < 8; i++) b[i] = (uint8_t)rnd32(); }
static void g_bc1_rgb_edge(uint8_t *b) {   // structured black region (half-block / corner / row from bca_p2) + arbitrary 3-colour endpoints
    uint32_t a = rnd565(), c = rnd565(); if (a > c) { uint32_t t = a; a = c; c = t; }
    uint32_t m = bca_p2[rndn(64)] & 0xffffu; if (rndn(2)) m = (~m) & 0xffffu;
    uint32_t ix = 0;
    for (int i = 0; i < 16; i++) ix |= (((m >> i) & 1u) ? 3u : rndn(3)) << (2 * i);
    colblk(b, a, c, ix);
}
static void g_bc1_rgb_speck(uint8_t *b) {   // saturated endpoints where one channel is shared (e.g. c0=0x07E0, c1=0xFFFF) and random indices including 3
    static const uint16_t pairs[6][2] = { {0x07E0, 0xFFFF}, {0x001F, 0xFFFF}, {0xF800, 0xFFFF}, {0x07FF, 0xFFFF}, {0x001F, 0x07FF}, {0x07E0, 0xFFE0} };
    uint32_t p = rndn(6); colblk(b, pairs[p][0], pairs[p][1], rnd32() | 0xC0u);
}

static void alpha2(uint8_t *b, uint32_t (*f)(int)) { uint32_t lo = 0, hi = 0; for (int i = 0; i < 8; i++) lo |= f(i) << (4 * i); for (int i = 8; i < 16; i++) hi |= f(i) << (4 * (i - 8)); put32(b, lo); put32(b + 4, hi); }
static uint32_t alpha_k = 0;
static uint32_t af_const(int i) { (void)i; return alpha_k; }
static uint32_t af_rand(int i) { (void)i; return rndn(16); }
static uint32_t af_ramp(int i) { return (uint32_t)((i & 3) * 4 + (i >> 2) * 1 + (alpha_k & 3)) % 16; }
static void colorpart(uint8_t *b, int mode) {
    uint32_t a = rnd565(), c = rnd565();
    if (mode == 1) { a = rnd565() & 0x7bef; c = rnd565() | 0x8410; }
    if (mode == 2) { a = rnd565() | 0x8410; c = rnd565() & 0x7bef; }
    colblk(b + 8, a, c, rnd32());
}
static void g_bc2_a255(uint8_t *b) { alpha_k = 15; alpha2(b, af_const); colorpart(b, 0); }
static void g_bc2_const(uint8_t *b) { alpha_k = rndn(15); alpha2(b, af_const); colorpart(b, 0); }
static void g_bc2_rand(uint8_t *b) { alpha2(b, af_rand); colorpart(b, 0); }
static void g_bc2_ramp(uint8_t *b) { alpha_k = rndn(4); alpha2(b, af_ramp); colorpart(b, 0); }
static void g_bc2_swap(uint8_t *b) { alpha2(b, af_ramp); colorpart(b, 2); }
static void g_bc2_noswap(uint8_t *b) { alpha2(b, af_ramp); colorpart(b, 1); }
static void bc3a(uint8_t *b, uint32_t a0, uint32_t a1, uint64_t ix) { b[0] = (uint8_t)a0; b[1] = (uint8_t)a1; for (int i = 0; i < 6; i++) b[2 + i] = (uint8_t)(ix >> (8 * i)); }
static uint64_t ix3(int mode) {
    uint64_t ix = 0;
    for (int i = 0; i < 16; i++) { uint64_t v = mode == 0 ? rndn(8) : (mode == 1 ? rndn(6) : (uint64_t)(((i & 3) + (i >> 2)) * 7 / 6)); ix |= v << (3 * i); }
    return ix;
}
static void g_bc3_a255(uint8_t *b) { bc3a(b, 255, 255, ix3(1)); colorpart(b, 0); }
static void g_bc3_const(uint8_t *b) { uint32_t a = rndn(255); bc3a(b, a, a, ix3(1)); colorpart(b, 0); }
static void g_bc3_rand8(uint8_t *b) { uint32_t a = rndn(256), c = rndn(256); if (a < c) { uint32_t t = a; a = c; c = t; } if (a == c) a++; bc3a(b, a & 255, c, ix3(0)); colorpart(b, 0); }
static void g_bc3_rand6(uint8_t *b) { uint32_t a = rndn(256), c = rndn(256); if (a > c) { uint32_t t = a; a = c; c = t; } bc3a(b, a, c, ix3(0)); colorpart(b, 0); }
static void g_bc3_ramp(uint8_t *b) { bc3a(b, 255, rndn(100), ix3(2)); colorpart(b, 0); }
static void g_bc3_swap(uint8_t *b) { bc3a(b, 255, rndn(100), ix3(2)); colorpart(b, 2); }
static void g_bc3_noswap(uint8_t *b) { bc3a(b, 255, rndn(100), ix3(2)); colorpart(b, 1); }

static uint32_t af_gentle(int i) { return alpha_k + (uint32_t)((i & 3) + (i >> 2)) * 2 / 6; }
static void g_bc2_gentle(uint8_t *b) { alpha_k = rndn(13); alpha2(b, af_gentle); colorpart(b, 0); }
static void g_bc2_const_swap(uint8_t *b) { alpha_k = rndn(15); alpha2(b, af_const); colorpart(b, 2); }
static void g_bc3_gentle(uint8_t *b) { uint32_t a1 = rndn(200), a0 = a1 + 8 + rndn(25); bc3a(b, a0, a1, ix3(2)); colorpart(b, 0); }
static void g_bc3_gentle_noise(uint8_t *b) { uint32_t a1 = rndn(200), a0 = a1 + 8 + rndn(25); bc3a(b, a0, a1, ix3(0)); colorpart(b, 0); }
static void g_solid1(uint8_t *b) { uint32_t a = rnd565(), c = rnd565(); if (a == c) c ^= 1; if (a < c) { uint32_t t = a; a = c; c = t; } colblk(b, a, c, 0x55555555u * rndn(4)); }
static void g_solid2(uint8_t *b) { alpha_k = rndn(16); alpha2(b, af_const); colorpart(b, 0); put32(b + 12, 0x55555555u * rndn(4)); }
static void g_solid3(uint8_t *b) { uint32_t a = rndn(256); bc3a(b, a, a, 0); colorpart(b, 0); put32(b + 12, 0x55555555u * rndn(4)); }
static const cat_t cats[] = {
    // name                        kind gen             ok             layout swap rgb psnr   a   psnrA
    {"solid blocks, bc1 rgba",     K1, g_solid1,       0,             0, 0, 0, 99.0, 0, 99.0},
    {"solid blocks, bc1 rgb",      K4, g_solid1,       0,             0, 0, 0, 99.0, 0, 99.0},
    {"solid blocks, bc2",          K2, g_solid2,       0,             0, 0, 0, 99.0, 0, 99.0},
    {"solid blocks, bc3",          K3, g_solid3,       0,             0, 0, 0, 99.0, 0, 99.0},
    {"bc1 opaque random",          K1, g_bc1_op,       0,             1, -1, 3, 50.0, 0, 99.0},
    {"bc1 opaque, no swap",        K1, g_bc1_op,       ok_bc1_noswap, 1, 0, 3, 50.0, 0, 99.0},
    {"bc1 opaque, swap forced",    K1, g_bc1_op,       ok_bc1_swap,   1, 1, 3, 50.0, 0, 99.0},
    {"bc1 opaque ramp",            K1, g_bc1_ramp,     0,             1, -1, 3, 50.0, 0, 99.0},
    {"bc1 punch-through",          K1, g_bc1_pt,       0,             3, -1, 2, 49.0, 0, 99.0},
    {"bc1 punch-through, no swap", K1, g_bc1_pt,       ok_pt_noswap,  3, 0, 2, 49.0, 0, 99.0},
    {"bc1 punch-through, swap",    K1, g_bc1_pt,       ok_pt_swap,    3, 1, 2, 49.0, 0, 99.0},
    {"bc1 3-colour, no index 3",   K1, g_bc1_pt_no3,   0,             3, -1, 2, 49.0, 0, 99.0},
    {"bc1 punch, black/white end", K1, g_bc1_pt_edge,  0,             3, -1, 2, 49.0, 0, 99.0},
    {"bc1 rgba c0==c1",            K1, g_bc1_solid,    0,            -1, -1, 2, 49.0, 0, 99.0},
    {"bc1 rgba any 8 bytes",       K1, g_bc1_all,      0,            -1, -1, 3, 50.0, 0, 99.0},
    {"bc1 rgb 3-col, no index 3",  K4, g_bc1_pt_no3,   0,             5, -1, 1, 54.0, 0, 99.0},
    {"bc1 rgb c0==c1 (black+col)", K4, g_bc1_solid,    0,            -1, 0, 0, 99.0, 0, 99.0},
    {"bc1 rgb 3-col, 2-part edge", K4, g_bc1_rgb_edge, 0,             5, -1, 3, 47.0, 0, 99.0},
    {"bc1 rgb 3-col, speck pairs", K4, g_bc1_rgb_speck,0,            -1, -1, 2, 52.0, 0, 99.0},
    {"bc1 rgb 3-col, random",      K4, g_bc1_pt,       0,             5, -1, 140, 24.0, 0, 99.0},
    {"bc2 alpha 15/15",            K2, g_bc2_a255,     0,             1, -1, 3, 50.0, 0, 99.0},
    {"bc2 uniform alpha",          K2, g_bc2_const,    0,             2, -1, 3, 50.0, 0, 99.0},
    {"bc2 random alpha",           K2, g_bc2_rand,     0,             4, -1, 8, 43.0, 60, 21.0},
    {"bc2 alpha ramp",             K2, g_bc2_ramp,     0,             4, -1, 8, 43.0, 40, 21.0},
    {"bc2 gentle alpha ramp",      K2, g_bc2_gentle,   0,             4, -1, 8, 43.0, 12, 38.0},
    {"bc2 uniform alpha, swap",    K2, g_bc2_const_swap, 0,           2, 1, 3, 50.0, 0, 99.0},
    {"bc2 ramp, no swap",          K2, g_bc2_noswap,   0,             4, 0, 8, 43.0, 40, 21.0},
    {"bc2 ramp, swap forced",      K2, g_bc2_swap,     0,             4, 1, 8, 43.0, 40, 21.0},
    {"bc3 alpha 255",              K3, g_bc3_a255,     0,             1, -1, 3, 50.0, 0, 99.0},
    {"bc3 uniform alpha",          K3, g_bc3_const,    0,             2, -1, 3, 50.0, 0, 99.0},
    {"bc3 random, 8 levels",       K3, g_bc3_rand8,    0,            -1, -1, 8, 43.0, 80, 22.0},
    {"bc3 random, 6 levels",       K3, g_bc3_rand6,    0,            -1, -1, 8, 43.0, 80, 22.0},
    {"bc3 alpha ramp",             K3, g_bc3_ramp,     0,             4, -1, 8, 43.0, 40, 22.0},
    {"bc3 gentle ramp (<=32)",     K3, g_bc3_gentle,   0,             4, -1, 8, 43.0, 12, 38.0},
    {"bc3 gentle noise (<=32)",    K3, g_bc3_gentle_noise, 0,         4, -1, 8, 43.0, 12, 38.0},
    {"bc3 ramp, no swap",          K3, g_bc3_noswap,   0,             4, 0, 8, 43.0, 40, 22.0},
    {"bc3 ramp, swap forced",      K3, g_bc3_swap,     0,             4, 1, 8, 43.0, 40, 22.0},
};

// ---------- reference decode (bcdec; BC1 RGB forces opaque alpha so index 3 in 3-colour mode is (0, 0, 0, 255)) ----------
static void ref_decode(int kind, const uint8_t *b, uint8_t px[16][4]) {
    if (kind == K1 || kind == K4) {
        bcdec_bc1(b, px, 16);
        if (kind == K4) for (int i = 0; i < 16; i++) px[i][3] = 255;
    } else if (kind == K2) bcdec_bc2(b, px, 16);
    else bcdec_bc3(b, px, 16);
}

typedef struct { int n, layout[6], swapped; int maxrgb, maxa, bad_rgb3; double se_rgb, se_a; int nrgb, na; } stat_t;

static int run_cat(const cat_t *c, int n, int srgb, stat_t *st, uint8_t *bcs, uint8_t *astc) {
    memset(st, 0, sizeof *st);
    for (int i = 0; i < n; i++) {
        uint8_t *b = bcs + (size_t)i * 16; int tries = 0;
        do { memset(b, 0, 16); c->gen(b); } while (c->ok && !c->ok(b + ((c->kind == K1 || c->kind == K4) ? 0 : 8)) && ++tries < 1000);
        uint32_t w[4], o[4]; memcpy(w, b, 16);
        uint32_t r = bca_transcode(w, (u32)c->kind, o);
        st->layout[r & 0xff]++; if (r & BCA_SWAPPED) st->swapped++;
        memcpy(astc + (size_t)i * 16, o, 16);
    }
    int nbx = 64, nby = (n + nbx - 1) / nbx;
    uint8_t *img = malloc((size_t)nbx * nby * 16 * 16);
    uint8_t *padded = calloc((size_t)nbx * nby, 16); memcpy(padded, astc, (size_t)n * 16);
    for (int i = n; i < nbx * nby; i++) { uint32_t o[4], bc[4] = {0, 0, 0, 0}; bca_transcode(bc, 1, o); memcpy(padded + (size_t)i * 16, o, 16); }
    int rc = astc_decode(padded, nbx, nby, srgb, img);
    if (rc) { printf("  astcenc decode failed (%d)\n", rc); free(img); free(padded); return rc; }
    for (int i = 0; i < n; i++) {
        const uint8_t *b = bcs + (size_t)i * 16;
        uint8_t ref[16][4]; ref_decode(c->kind, b, ref);
        uint32_t c0 = b[0] | b[1] << 8, c1 = b[2] | b[3] << 8, ix = get32(b + 4);
        int bx = i % nbx, by = i / nbx;
        for (int t = 0; t < 16; t++) {
            const uint8_t *p = img + (((size_t)(by * 4 + t / 4) * nbx * 4) + bx * 4 + (t & 3)) * 4;
            int skip = c->kind == K1 && ref[t][3] == 0;   // BC1 RGBA transparent texel only: BC1 RGB index 3 is opaque black and MUST match (0,0,0,255)
            if (c->kind == K4 && c0 <= c1 && ((ix >> (2 * t)) & 3u) == 3u) {
                if (p[0] != 0 || p[1] != 0 || p[2] != 0 || p[3] != 255) st->bad_rgb3++;
            }
            for (int k = 0; k < 4; k++) {
                if (skip && k < 3) continue;
                int d = abs((int)p[k] - (int)ref[t][k]);
                if (k < 3) { if (d > st->maxrgb) st->maxrgb = d; st->se_rgb += (double)d * d; st->nrgb++; }
                else { if (d > st->maxa) st->maxa = d; st->se_a += (double)d * d; st->na++; }
            }
        }
    }
    st->n = n; free(img); free(padded); return 0;
}
static double psnr(double se, int n) { if (se == 0) return 99.0; return 10.0 * log10(255.0 * 255.0 / (se / n)); }

// ---------- checks that do not need astcenc ----------
static void check_trit_table(void) {
    for (int T = 0; T < 256; T++) {
        uint32_t t[5]; decode_trit_group((uint32_t)T, t);
        int k = (int)(t[0] + 3 * t[1] + 9 * t[2] + 27 * t[3] + 81 * t[4]);
        if (k < 243) { int e = bca_trit_enc[k]; CHECK(e < 256, "trit table entry %d", k); }
    }
    for (int k = 0; k < 243; k++) {
        uint32_t t[5]; decode_trit_group(bca_trit_enc[k], t);
        CHECK((int)(t[0] + 3 * t[1] + 9 * t[2] + 27 * t[3] + 81 * t[4]) == k, "trit table: entry %d decodes to a different trit vector", k);
    }
}
static void check_col_vs_bcdec(void) {
    int bad = 0;
    for (int i = 0; i < 20000; i++) {
        uint8_t b[8]; for (int k = 0; k < 8; k++) b[k] = (uint8_t)rnd32();
        uint8_t px[16][4]; bcdec_bc1(b, px, 16);
        uint32_t c0 = b[0] | b[1] << 8, c1 = b[2] | b[3] << 8, ix = get32(b + 4); int ref[16]; bca_col(c0, c1, c0 <= c1, ref);
        for (int t = 0; t < 16; t++) { int k = (ix >> (2 * t)) & 3; for (int c = 0; c < 4; c++) if (ref[k * 4 + c] != px[t][c]) bad++; }
    }
    CHECK(bad == 0, "bca_col differs from bcdec in %d values", bad);
}
static void check_bc1_rgb_opaque_black(void) {   // regression for PR #1563 review item 1: BC1 RGB three-colour index 3 must decode to (0, 0, 0, 255)
    // 1. Explicit saturated green/white case from review: c0=0x07E0 (0,255,0), c1=0xFFFF (255,255,255), rows of index 0, 1, 2, 3
    uint8_t ex[8] = {0xE0, 0x07, 0xFF, 0xFF, 0x00, 0x55, 0xAA, 0xFF}, astc[16], dec[16][4], ref[16][4];
    nvn_bc2astc(0x41, ex, 8, 4, 4, astc, 16);
    ref_decode(K4, ex, ref);
    CHECK(astc_soft_decode(astc, dec) == 0, "BC1 RGB c0=0x07E0, c1=0xFFFF block failed ASTC decode");
    int ex_bad = 0;
    for (int t = 0; t < 16; t++) for (int c = 0; c < 4; c++) if (dec[t][c] != ref[t][c]) ex_bad++;
    CHECK(ex_bad == 0, "BC1 RGB c0=0x07E0, c1=0xFFFF differs in %d channel values (got idx3=(%u,%u,%u,%u), expected (0,0,0,255))",
          ex_bad, dec[12][0], dec[12][1], dec[12][2], dec[12][3]);

    // 2. All-index-3 block in BC1 RGB (0x41 / 0x45) must decode to (0,0,0,255), whereas BC1 RGBA (0x42 / 0x46) decodes to (0,0,0,0)
    uint8_t all3[8] = {0xE0, 0x07, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, astc_rgba[16], dec_rgba[16][4];
    nvn_bc2astc(0x45, all3, 8, 4, 4, astc, 16);
    nvn_bc2astc(0x46, all3, 8, 4, 4, astc_rgba, 16);
    CHECK(astc_soft_decode(astc, dec) == 0 && astc_soft_decode(astc_rgba, dec_rgba) == 0, "all-index-3 BC1 blocks failed ASTC decode");
    CHECK(dec[0][0] == 0 && dec[0][1] == 0 && dec[0][2] == 0 && dec[0][3] == 255, "BC1 RGB all-index-3 must decode to (0,0,0,255)");
    CHECK(dec_rgba[0][3] == 0, "BC1 RGBA all-index-3 must decode to alpha 0");
}

int main(int argc, char **argv) {
    int unit_only = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-v")) verbose = 1;
        else if (!strcmp(argv[i], "--unit")) unit_only = 1;
    }
    astcenc = getenv("ASTCENC") ? getenv("ASTCENC") : "astcenc";

    printf("[table / decode]\n");
    check_trit_table(); check_col_vs_bcdec(); check_bc1_rgb_opaque_black();
    {   // Phase E3.1: PSNR >= 38 dB gate, ETC2 & EAC transcoders
        uint8_t bc1_img[16 * 8], bc1_planar[16 * 8], bc4_img[16 * 8];
        for (int i = 0; i < 16; i++) g_bc1_ramp(bc1_img + i * 8);
        // Monotone horizontal BC1 gradient (BC1 weights 0 -> idx 0, 1/3 -> idx 2, 2/3 -> idx 3, 1 -> idx 1 along x = 0..3)
        static const uint8_t bc_mon[4] = {0, 2, 3, 1};
        uint32_t mon_ix = 0;
        for (int p = 0; p < 16; p++) mon_ix |= (uint32_t)bc_mon[p & 3] << (2 * p);
        for (int i = 0; i < 16; i++) colblk(bc1_planar + i * 8, 0xCE59u, 0x3186u, mon_ix);
        double psnr_astc = 0, psnr_etc2_mon = 0, psnr_etc2_chr = 0;
        CHECK(nvn_bca_psnr(K4, bc1_img, 4 * 8, 16, 16, 1, &psnr_astc) && psnr_astc >= 48.0, "nvn_bca_psnr BC1 ramp %.2f < 48 dB", psnr_astc);
        CHECK(nvn_etc2_psnr(0, bc1_planar, 4 * 8, 16, 16, 1, &psnr_etc2_mon) && psnr_etc2_mon >= 40.0, "nvn_etc2_psnr monotone BC1 %.2f < 40 dB", psnr_etc2_mon);
        CHECK(nvn_etc2_psnr(0, bc1_img, 4 * 8, 16, 16, 1, &psnr_etc2_chr) && psnr_etc2_chr < 38.0, "nvn_etc2_psnr failed to flag non-monotone chrominance stripe (%.2f dB)", psnr_etc2_chr);
        // Adversarial BC1 RGB speckle block (c0=0x07FF cyan, c1=0xFFE0 yellow -> 3 distinct channel vectors + checkerboard index 3 matching no 2-partition seed -> < 38 dB)
        uint8_t speck_img[16 * 8];
        for (int i = 0; i < 16; i++) {
            uint8_t sb[8] = {0xFF, 0x07, 0xE0, 0xFF, 0xE4, 0x1B, 0xE4, 0x1B};
            memcpy(speck_img + i * 8, sb, 8);
        }
        double psnr_bad = 0;
        CHECK(nvn_bca_psnr(K4, speck_img, 4 * 8, 16, 16, 1, &psnr_bad) && psnr_bad < 38.0, "nvn_bca_psnr failed to flag <38 dB adversarial block (got %.2f dB)", psnr_bad);
        for (int i = 0; i < 16; i++) {
            bc4_img[i * 8 + 0] = (uint8_t)(40 + i * 10);
            bc4_img[i * 8 + 1] = (uint8_t)(20 + i * 10);
            for (int k = 2; k < 8; k++) bc4_img[i * 8 + k] = (uint8_t)rnd32();
        }
        double psnr_eac = 0;
        CHECK(nvn_eac_psnr(0, 0, bc4_img, 4 * 8, 16, 16, 1, &psnr_eac) && psnr_eac >= 45.0, "nvn_eac_psnr smooth BC4 %.2f < 45 dB", psnr_eac);
    }

    // public interface: format map, level helper against the block helper, zero block, layout/swap coverage & pixel accuracy
    {
        uint32_t pf; int k; int ok = 1;
        for (uint32_t f = 0x40; f <= 0x4a; f++) {
            int r = nvn_bc_astc_fmt(f, &pf, &k);
            int want_k = (f == 0x41 || f == 0x45) ? K4 : ((f == 0x42 || f == 0x46) ? K1 : ((f == 0x43 || f == 0x47) ? K2 : K3));
            if (f < 0x41 || f > 0x48) ok &= !r; else ok &= r && k == want_k && pf == (f >= 0x45 ? 186u : 204u);
        }
        CHECK(ok, "nvn_bc_astc_fmt maps formats wrongly (must distinguish BC1 RGB 0x41/0x45 from BC1 RGBA 0x42/0x46)");
        uint8_t src[4 * 3 * 16], dst[4 * 3 * 16], ref[16]; for (size_t i = 0; i < sizeof src; i++) src[i] = (uint8_t)rnd32();
        CHECK(nvn_bc2astc(0x41, src, 3 * 8, 10, 7, dst, 3 * 16) == 0, "nvn_bc2astc 0x41 failed");
        int same1 = 1; for (int by = 0; by < 2; by++) for (int bx = 0; bx < 3; bx++) { nvn_bc2astc_block(K4, src + by * 24 + bx * 8, ref); same1 &= !memcmp(ref, dst + by * 48 + bx * 16, 16); }
        CHECK(same1, "nvn_bc2astc(0x41) differs from nvn_bc2astc_block(NVN_BCA_BC1_RGB)");
        CHECK(nvn_bc2astc(0x44, src, 3 * 16, 10, 7, dst, 3 * 16) == 0, "nvn_bc2astc 0x44 failed");
        int same = 1; for (int by = 0; by < 2; by++) for (int bx = 0; bx < 3; bx++) { nvn_bc2astc_block(K3, src + by * 48 + bx * 16, ref); same &= !memcmp(ref, dst + by * 48 + bx * 16, 16); }
        CHECK(same, "nvn_bc2astc differs from nvn_bc2astc_block"); CHECK(nvn_bc2astc(0x49, src, 24, 8, 8, dst, 32) == -1, "BC4 must be refused");
        static const uint8_t want_zero[16] = {0xFC, 0xFD, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0, 0, 0, 0, 0, 0, 0, 0};
        uint8_t z[16]; nvn_astc_zero_block(z);
        CHECK(!memcmp(z, want_zero, 16), "nvn_astc_zero_block does not match void-extent constant-zero block");
        if (unit_only) {
            const int NU = 512;
            for (size_t ci = 0; ci < sizeof cats / sizeof *cats; ci++) {
                const cat_t *c = &cats[ci];
                int lay[6] = {0}, swapped = 0, det_bad = 0, dec_bad = 0, maxrgb = 0, maxa = 0, bad_rgb3 = 0, nrgb = 0, na = 0;
                double se_rgb = 0, se_a = 0;
                for (int i = 0; i < NU; i++) {
                    uint8_t b[16] = {0}, o1[16], o2[16], dec[16][4], want[16][4]; int tries = 0;
                    do { memset(b, 0, 16); c->gen(b); } while (c->ok && !c->ok(b + ((c->kind == K1 || c->kind == K4) ? 0 : 8)) && ++tries < 1000);
                    uint32_t r1 = nvn_bc2astc_block(c->kind, b, o1);
                    uint32_t r2 = nvn_bc2astc_block(c->kind, b, o2);
                    if (r1 != r2 || memcmp(o1, o2, 16) != 0) det_bad++;
                    lay[r1 & 0xff]++; if (r1 & BCA_SWAPPED) swapped++;
                    if (astc_soft_decode(o1, dec) != 0) { dec_bad++; continue; }
                    ref_decode(c->kind, b, want);
                    uint32_t c0 = b[0] | b[1] << 8, c1 = b[2] | b[3] << 8, ix = get32(b + 4);
                    for (int t = 0; t < 16; t++) {
                        int skip = c->kind == K1 && want[t][3] == 0;
                        if (c->kind == K4 && c0 <= c1 && ((ix >> (2 * t)) & 3u) == 3u) {
                            if (dec[t][0] != 0 || dec[t][1] != 0 || dec[t][2] != 0 || dec[t][3] != 255) bad_rgb3++;
                        }
                        for (int ch = 0; ch < 4; ch++) {
                            if (skip && ch < 3) continue;
                            int d = abs((int)dec[t][ch] - (int)want[t][ch]);
                            if (ch < 3) { if (d > maxrgb) maxrgb = d; se_rgb += (double)d * d; nrgb++; }
                            else { if (d > maxa) maxa = d; se_a += (double)d * d; na++; }
                        }
                    }
                }
                CHECK(det_bad == 0, "%s: non-deterministic output", c->name);
                CHECK(dec_bad == 0, "%s: %d blocks failed spec ASTC decode", c->name, dec_bad);
                CHECK(bad_rgb3 == 0, "%s: %d BC1 RGB index-3 texels did not decode to exact (0,0,0,255)", c->name, bad_rgb3);
                if (c->layout >= 0) CHECK(lay[c->layout] + (c->layout ? lay[0] : 0) == NU && (c->layout == 0 || lay[0] <= NU / 50 + 4), "%s: unexpected layout distribution", c->name);
                if (c->swap == 0) CHECK(swapped == 0, "%s: unexpected swap (%d)", c->name, swapped);
                if (c->swap == 1) CHECK(swapped == NU, "%s: expected all swapped (%d/%d)", c->name, swapped, NU);
                CHECK(maxrgb <= c->max_rgb, "%s: RGB max error %d > %d", c->name, maxrgb, c->max_rgb);
                CHECK(psnr(se_rgb, nrgb) >= c->psnr_rgb, "%s: RGB PSNR %.2f < %.1f", c->name, psnr(se_rgb, nrgb), c->psnr_rgb);
                CHECK(maxa <= c->max_a, "%s: alpha max error %d > %d", c->name, maxa, c->max_a);
                CHECK(psnr(se_a, na) >= c->psnr_a, "%s: alpha PSNR %.2f < %.1f", c->name, psnr(se_a, na), c->psnr_a);
            }
            printf("t_bc2astc --unit: %d checks, %d failed\n", checks, fails);
            return fails != 0;
        }
        const char *td = getenv("TMPDIR") ? getenv("TMPDIR") : "/tmp";
        snprintf(tmpdir, sizeof tmpdir, "%s/t_bc2astc.XXXXXX", td); if (!mkdtemp(tmpdir)) { printf("mkdtemp failed\n"); return 1; }
        uint8_t img[16 * 4];
        int rc = astc_decode(z, 1, 1, 0, img); if (rc) { printf("astcenc decode failed (%d) with %s (set ASTCENC)\n", rc, astcenc); return 1; }
        int zero = 1; for (int i = 0; i < 64; i++) zero &= img[i] == 0;
        CHECK(zero, "the zero block does not decode to (0,0,0,0)");
    }

    printf("\n%-30s %6s  %-33s %5s | %5s %5s %7s | %5s %5s %7s\n", "category (linear)", "blocks", "layouts L0 L1a L1b L2 L3 L4", "swap", "maxRGB", "", "PSNR", "maxA", "", "PSNR");
    const int N = 4096; uint8_t *bcs = malloc((size_t)N * 16), *astc = malloc((size_t)N * 16);
    for (int srgb = 0; srgb < 2; srgb++) {
        if (srgb) printf("\n[sRGB: astcenc -ds against the same bcdec bytes]\n");
        for (size_t ci = 0; ci < sizeof cats / sizeof *cats; ci++) {
            if (srgb && (ci % 3)) continue;
            stat_t st; if (run_cat(&cats[ci], N, srgb, &st, bcs, astc)) { CHECK(0, "%s: astcenc failed", cats[ci].name); continue; }
            { const cat_t *c = &cats[ci];
              CHECK(st.bad_rgb3 == 0, "%s: %d BC1 RGB index-3 texels did not decode to exact (0,0,0,255)", c->name, st.bad_rgb3);
              if (c->layout >= 0) CHECK(st.layout[c->layout] + (c->layout ? st.layout[0] : 0) == st.n && (c->layout == 0 || st.layout[0] <= st.n / 100 + 8), "%s: layouts are not all %d", c->name, c->layout);
              if (c->swap == 0) CHECK(st.swapped == 0, "%s: %d blocks swapped, none expected", c->name, st.swapped);
              if (c->swap == 1) CHECK(st.swapped == st.n, "%s: only %d of %d blocks swapped", c->name, st.swapped, st.n);
              CHECK(st.maxrgb <= c->max_rgb, "%s: RGB max error %d > %d", c->name, st.maxrgb, c->max_rgb);
              CHECK(psnr(st.se_rgb, st.nrgb) >= c->psnr_rgb, "%s: RGB PSNR %.2f < %.1f", c->name, psnr(st.se_rgb, st.nrgb), c->psnr_rgb);
              CHECK(st.maxa <= c->max_a, "%s: alpha max error %d > %d", c->name, st.maxa, c->max_a);
              CHECK(psnr(st.se_a, st.na) >= c->psnr_a, "%s: alpha PSNR %.2f < %.1f", c->name, psnr(st.se_a, st.na), c->psnr_a); }
            printf("%-30s %6d  %5d %4d %4d %4d %4d %4d %5d | %5d %5s %7.2f | %5d %5s %7.2f\n", cats[ci].name, st.n, st.layout[0], st.layout[1], st.layout[2], st.layout[3], st.layout[4], st.layout[5], st.swapped,
                   st.maxrgb, "", psnr(st.se_rgb, st.nrgb), st.maxa, "", psnr(st.se_a, st.na));
        }
    }
    free(bcs); free(astc);
    char cmd[400]; snprintf(cmd, sizeof cmd, "rm -rf \"%s\"", tmpdir); if (system(cmd)) {}
    printf("\n%d checks, %d failed\n", checks, fails);
    return fails != 0;
}
