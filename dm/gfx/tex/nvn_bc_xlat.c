// MIT License — Karto Engine (Phase E3.1)
// See nvn_bc_xlat.h.
#define BCDEC_IMPLEMENTATION
#define BCDEC_STATIC
#define BCDEC_BC4BC5_PRECISE
#include "../../third_party/bcdec/bcdec.h"
#include "nvn_bc_xlat.h"
#include "nvn_bc2astc.h"
#include "bc2astc_core.h"
#include <math.h>
#include <string.h>

enum { XLAT_SAMPLE_BLOCKS = 2048 };

// ---------- Built-in spec ASTC 4x4 LDR decoder for all layouts emitted by bc2astc_body.inc ----------
static uint32_t astc_get_bits(const uint32_t w[4], uint32_t pos, uint32_t n) {
    uint32_t end = pos + n < 128u ? pos + n : 128u;
    if (pos >= end || !n) return 0u;
    uint32_t nb = end - pos, wi = pos >> 5, sh = pos & 31u;
    uint32_t v = w[wi] >> sh;
    if (sh + nb > 32u) v |= w[wi + 1u] << (32u - sh);
    return nb >= 32u ? v : (v & ((1u << nb) - 1u));
}

static void astc_decode_trit_group(uint32_t T, uint32_t t[5]) {
    uint32_t C, b7 = (T >> 7) & 1u;
    if (((T >> 2) & 7u) == 7u) { C = (((T >> 5) & 7u) << 2) | (T & 3u); t[4] = 2; t[3] = 2; }
    else { C = T & 31u; if (((T >> 5) & 3u) == 3u) { t[4] = 2; t[3] = b7; } else { t[4] = b7; t[3] = (T >> 5) & 3u; } }
    if ((C & 3u) == 3u) { t[2] = 2; t[1] = (C >> 4) & 1u; t[0] = (((C >> 3) & 1u) << 1) | (((C >> 2) & 1u) & ~((C >> 3) & 1u) & 1u); }
    else if (((C >> 2) & 3u) == 3u) { t[2] = 2; t[1] = 2; t[0] = C & 3u; }
    else { t[2] = (C >> 4) & 1u; t[1] = (C >> 2) & 3u; t[0] = (((C >> 1) & 1u) << 1) | ((C & 1u) & ~((C >> 1) & 1u) & 1u); }
}

static void astc_decode_ise_trit(const uint32_t src[4], uint32_t pos, uint32_t n, uint32_t nb, uint32_t *out) {
    uint32_t total = n * nb + (n * 8u + 4u) / 5u, lim = pos + total, p = pos;
    for (uint32_t g = 0; g < n; g += 5) {
        uint32_t m[5] = {0}, tb = 0;
        uint32_t n0 = (p + nb <= lim) ? nb : (p < lim ? lim - p : 0); m[0] = astc_get_bits(src, p, n0); p += nb;
        uint32_t t0 = (p + 2 <= lim) ? 2 : (p < lim ? lim - p : 0); tb |= astc_get_bits(src, p, t0); p += 2;
        uint32_t n1 = (p + nb <= lim) ? nb : (p < lim ? lim - p : 0); m[1] = astc_get_bits(src, p, n1); p += nb;
        uint32_t t1 = (p + 2 <= lim) ? 2 : (p < lim ? lim - p : 0); tb |= astc_get_bits(src, p, t1) << 2; p += 2;
        uint32_t n2 = (p + nb <= lim) ? nb : (p < lim ? lim - p : 0); m[2] = astc_get_bits(src, p, n2); p += nb;
        uint32_t t2 = (p + 1 <= lim) ? 1 : 0; tb |= astc_get_bits(src, p, t2) << 4; p += 1;
        uint32_t n3 = (p + nb <= lim) ? nb : (p < lim ? lim - p : 0); m[3] = astc_get_bits(src, p, n3); p += nb;
        uint32_t t3 = (p + 2 <= lim) ? 2 : (p < lim ? lim - p : 0); tb |= astc_get_bits(src, p, t3) << 5; p += 2;
        uint32_t n4 = (p + nb <= lim) ? nb : (p < lim ? lim - p : 0); m[4] = astc_get_bits(src, p, n4); p += nb;
        uint32_t t4 = (p + 1 <= lim) ? 1 : 0; tb |= astc_get_bits(src, p, t4) << 7; p += 1;
        uint32_t tr[5]; astc_decode_trit_group(tb, tr);
        for (uint32_t k = 0; k < 5 && g + k < n; k++) out[g + k] = (tr[k] << nb) | m[k];
    }
}

static void astc_decode_cem_pair(uint32_t cem, const int v[8], int e0[4], int e1[4]) {
    int s0 = v[0] + v[2] + v[4], s1 = v[1] + v[3] + v[5];
    if (cem == 8u) {
        if (s1 >= s0) { e0[0] = v[0]; e0[1] = v[2]; e0[2] = v[4]; e0[3] = 255; e1[0] = v[1]; e1[1] = v[3]; e1[2] = v[5]; e1[3] = 255; }
        else { e0[0] = (v[1] + v[5]) >> 1; e0[1] = (v[3] + v[5]) >> 1; e0[2] = v[5]; e0[3] = 255; e1[0] = (v[0] + v[4]) >> 1; e1[1] = (v[2] + v[4]) >> 1; e1[2] = v[4]; e1[3] = 255; }
    } else {
        if (s1 >= s0) { e0[0] = v[0]; e0[1] = v[2]; e0[2] = v[4]; e0[3] = v[6]; e1[0] = v[1]; e1[1] = v[3]; e1[2] = v[5]; e1[3] = v[7]; }
        else { e0[0] = (v[1] + v[5]) >> 1; e0[1] = (v[3] + v[5]) >> 1; e0[2] = v[5]; e0[3] = v[7]; e1[0] = (v[0] + v[4]) >> 1; e1[1] = (v[2] + v[4]) >> 1; e1[2] = v[4]; e1[3] = v[6]; }
    }
}

int nvn_astc_soft_decode(const uint8_t blk[16], uint8_t rgba[16][4]) {
    uint32_t w[4]; memcpy(w, blk, 16);
    if ((w[0] & 0xfffu) == 0xdfcu) {
        uint8_t c[4] = { (uint8_t)(w[2] >> 8), (uint8_t)(w[2] >> 24), (uint8_t)(w[3] >> 8), (uint8_t)(w[3] >> 24) };
        for (int i = 0; i < 16; i++) memcpy(rgba[i], c, 4);
        return 0;
    }
    uint32_t mode = astc_get_bits(w, 0, 11), parts = astc_get_bits(w, 11, 2) + 1u;
    uint32_t dual = (mode >> 10) & 1u, is_trit_w = (mode & 0x3ffu) == 0x051u;
    uint32_t nw = dual ? 32u : 16u, wbits = is_trit_w ? (nw * 8u + 4u) / 5u : nw * 2u;
    uint32_t rev_w[4] = {0};
    for (uint32_t i = 0; i < wbits; i++) if (bca_getb(w, 127u - i)) rev_w[i >> 5] |= 1u << (i & 31u);
    uint32_t wq[32] = {0}, wvals[32] = {0};
    if (is_trit_w) { astc_decode_ise_trit(rev_w, 0, nw, 0, wq); for (uint32_t i = 0; i < nw; i++) wvals[i] = wq[i] * 32u; }
    else { for (uint32_t i = 0; i < nw; i++) { wq[i] = astc_get_bits(rev_w, 2 * i, 2); wvals[i] = bca_w4[wq[i]]; } }
    uint32_t ccs = dual ? astc_get_bits(w, 128u - wbits - 2u, 2) : 4u;
    if (parts == 1u) {
        uint32_t cem = astc_get_bits(w, 13, 4);
        int v[8] = {0}, e0[4], e1[4];
        if (mode == 0x042u || (mode == 0x051u && cem == 8u) || (mode == 0x451u && cem == 8u)) {
            uint32_t nv = cem == 12u ? 8u : 6u;
            for (uint32_t i = 0; i < nv; i++) v[i] = (int)astc_get_bits(w, 17 + 8 * i, 8);
        } else if (mode == 0x451u && cem == 12u) {
            for (uint32_t i = 0; i < 8; i++) { uint32_t q = astc_get_bits(w, 17 + 7 * i, 7); v[i] = (int)((q << 1) | (q >> 6)); }
        } else if (mode == 0x442u && cem == 12u) {
            static uint8_t inv48[64]; static int inv_ok;
            if (!inv_ok) { memset(inv48, 0xff, sizeof inv48); for (int l = 0; l < 48; l++) inv48[bca_raw48[l]] = (uint8_t)l; inv_ok = 1; }
            uint32_t raw[8]; astc_decode_ise_trit(w, 17, 8, 4, raw);
            for (uint32_t i = 0; i < 8; i++) {
                if (raw[i] >= 64u || inv48[raw[i]] == 0xff) return -1;
                v[i] = bca_unq48[inv48[raw[i]]];
            }
        } else return -2;
        astc_decode_cem_pair(cem, v, e0, e1);
        for (uint32_t i = 0; i < 16; i++) {
            for (uint32_t ch = 0; ch < 4; ch++) {
                uint32_t wt = (dual && ch == ccs) ? wvals[2 * i + 1] : (dual ? wvals[2 * i] : wvals[i]);
                rgba[i][ch] = (uint8_t)bca_lerp(e0[ch], e1[ch], (s32)wt);
            }
        }
        return 0;
    }
    if (parts == 2u && mode == 0x051u) {
        uint32_t seed = astc_get_bits(w, 13, 10), cem_sel = astc_get_bits(w, 23, 6);
        if (cem_sel != (8u << 2)) return -3;
        uint32_t pmask = 0; int found = 0;
        for (int i = 0; i < 64; i++) if ((bca_p2[i] >> 16) == seed) { pmask = bca_p2[i] & 0xffffu; found = 1; break; }
        if (!found) return -4;
        int e0[2][4], e1[2][4];
        for (uint32_t p = 0; p < 2; p++) {
            int v[8] = {0};
            for (uint32_t j = 0; j < 6; j++) { uint32_t q = astc_get_bits(w, 29 + 6 * (p * 6 + j), 6); v[j] = (int)((q << 2) | (q >> 4)); }
            astc_decode_cem_pair(8u, v, e0[p], e1[p]);
        }
        for (uint32_t i = 0; i < 16; i++) {
            uint32_t p = (pmask >> i) & 1u;
            for (uint32_t ch = 0; ch < 4; ch++) rgba[i][ch] = (uint8_t)bca_lerp(e0[p][ch], e1[p][ch], (s32)wvals[i]);
        }
        return 0;
    }
    return -5;
}

static double ssd_to_psnr(double ssd, uint64_t nsamp) {
    if (!nsamp || ssd <= 0.0) return 99.0;
    double mse = ssd / (double)nsamp;
    return mse <= 1e-9 ? 99.0 : 10.0 * log10(65025.0 / mse);
}

int nvn_bca_psnr(int kind, const uint8_t *src, size_t src_pitch, uint32_t w, uint32_t h, int full, double *out_psnr) {
    if (kind < 1 || kind > 4 || !src || !w || !h) return 0;
    uint32_t nbx = (w + 3u) / 4u, nby = (h + 3u) / 4u;
    uint64_t total = (uint64_t)nbx * nby;
    size_t bsz = (kind == NVN_BCA_BC1_RGBA || kind == NVN_BCA_BC1_RGB) ? 8 : 16;
    uint32_t nch = (kind == NVN_BCA_BC1_RGB) ? 3u : 4u;
    uint64_t step = (!full && total > XLAT_SAMPLE_BLOCKS) ? (total / XLAT_SAMPLE_BLOCKS) : 1ull;
    uint64_t ssd = 0, nsamp = 0;
    for (uint64_t bi = 0; bi < total; bi += step) {
        uint32_t by = (uint32_t)(bi / nbx), bx = (uint32_t)(bi % nbx);
        const uint8_t *b = src + (size_t)by * src_pitch + (size_t)bx * bsz;
        uint32_t vw = (w - bx * 4u) < 4u ? (w - bx * 4u) : 4u;
        uint32_t vh = (h - by * 4u) < 4u ? (h - by * 4u) : 4u;
        uint32_t bw4[4] = {0, 0, 0, 0}, ow4[4];
        memcpy(bw4, b, bsz);
        uint32_t lay = bca_transcode(bw4, (u32)kind, ow4);
        if ((lay & 0xffu) == BCA_L0_SOLID) {
            nsamp += (uint64_t)vw * vh * nch;
            continue;
        }
        uint8_t astc_px[16][4], ref_px[16][4];
        if (nvn_astc_soft_decode((const uint8_t *)ow4, astc_px) != 0) return 0;
        if (kind == NVN_BCA_BC2) bcdec_bc2(b, ref_px, 16);
        else if (kind == NVN_BCA_BC3) bcdec_bc3(b, ref_px, 16);
        else bcdec_bc1(b, ref_px, 16);
        for (uint32_t y = 0; y < vh; y++) for (uint32_t x = 0; x < vw; x++) {
            uint32_t pi = y * 4u + x;
            int skip_rgb = (kind == NVN_BCA_BC1_RGBA && ref_px[pi][3] == 0);
            for (uint32_t c = 0; c < nch; c++) {
                if (skip_rgb && c < 3u) continue;
                int d = (int)astc_px[pi][c] - (int)ref_px[pi][c];
                ssd += (uint64_t)(d * d);
                nsamp++;
            }
        }
    }
    if (out_psnr) *out_psnr = ssd_to_psnr((double)ssd, nsamp);
    return 1;
}

// ---------- BC1 -> ETC2 (RGB8 & RGB8A1) transcoder & silicon-verified soft decoder ----------
static const int k_etc_mod[8][4] = {
    {  2,   8,  -2,  -8 }, {  5,  17,  -5, -17 }, {  9,  29,  -9, -29 }, { 13,  42, -13, -42 },
    { 18,  60, -18, -60 }, { 24,  80, -24, -80 }, { 33, 106, -33, -106 }, { 47, 183, -47, -183 },
};
static const int k_etc2_dist[8] = { 3, 6, 11, 16, 23, 32, 41, 64 };
static inline int clamp8(int x) { return x < 0 ? 0 : (x > 255 ? 255 : x); }
static inline int s3_ext(uint32_t v) { return (v & 4u) ? (int)v - 8 : (int)v; }
static inline void put_be64(uint8_t out[8], uint64_t b) {
    for (int i = 0; i < 8; i++) out[i] = (uint8_t)(b >> (56 - 8 * i));
}

void nvn_etc2_soft_decode(const uint8_t be[8], int punch, uint8_t out[16][4]) {
    uint64_t b = 0; for (int i = 0; i < 8; i++) b = (b << 8) | be[i];
    int diff_or_op = (int)((b >> 33) & 1u), flip = (int)((b >> 32) & 1u);
    int diff = punch ? 1 : diff_or_op;
    int opaque = punch ? diff_or_op : 1;
    uint32_t lsb = (uint32_t)(b & 0xffffu), msb = (uint32_t)((b >> 16) & 0xffffu);
    if (diff) {
        int r0 = (int)((b >> 59) & 31u), dr = s3_ext((uint32_t)((b >> 56) & 7u));
        int g0 = (int)((b >> 51) & 31u), dg = s3_ext((uint32_t)((b >> 48) & 7u));
        int b0 = (int)((b >> 43) & 31u), db = s3_ext((uint32_t)((b >> 40) & 7u));
        if (r0 + dr < 0 || r0 + dr > 31) {
            int c0r = (int)(((b >> 59) & 3u) << 2 | ((b >> 56) & 3u)) * 17;
            int c0g = (int)((b >> 52) & 15u) * 17, c0b = (int)((b >> 48) & 15u) * 17;
            int c1r = (int)((b >> 44) & 15u) * 17, c1g = (int)((b >> 40) & 15u) * 17, c1b = (int)((b >> 36) & 15u) * 17;
            int di = (int)(((b >> 34) & 3u) << 1 | ((b >> 32) & 1u)), d = k_etc2_dist[di];
            int pal[4][4] = {
                { c0r, c0g, c0b, 255 },
                { clamp8(c1r + d), clamp8(c1g + d), clamp8(c1b + d), 255 },
                { c1r, c1g, c1b, 255 },
                { clamp8(c1r - d), clamp8(c1g - d), clamp8(c1b - d), 255 },
            };
            if (!opaque) pal[2][0] = pal[2][1] = pal[2][2] = pal[2][3] = 0;
            for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
                int k = x * 4 + y, idx = (int)(((msb >> k) & 1u) << 1 | ((lsb >> k) & 1u));
                for (int c = 0; c < 4; c++) out[y * 4 + x][c] = (uint8_t)pal[idx][c];
            }
            return;
        }
        if (g0 + dg < 0 || g0 + dg > 31) {
            int c0r = (int)((b >> 59) & 15u) * 17;
            int c0g = (int)(((b >> 56) & 7u) << 1 | ((b >> 52) & 1u)) * 17;
            int c0b = (int)(((b >> 51) & 1u) << 3 | ((b >> 47) & 7u)) * 17;
            int c1r = (int)((b >> 43) & 15u) * 17, c1g = (int)((b >> 39) & 15u) * 17, c1b = (int)((b >> 35) & 15u) * 17;
            uint32_t v0 = ((uint32_t)c0r << 16) | ((uint32_t)c0g << 8) | (uint32_t)c0b;
            uint32_t v1 = ((uint32_t)c1r << 16) | ((uint32_t)c1g << 8) | (uint32_t)c1b;
            int di = (int)(((b >> 34) & 1u) << 2 | ((b >> 32) & 1u) << 1 | (v0 >= v1 ? 1u : 0u)), d = k_etc2_dist[di];
            int pal[4][4] = {
                { clamp8(c0r + d), clamp8(c0g + d), clamp8(c0b + d), 255 },
                { clamp8(c0r - d), clamp8(c0g - d), clamp8(c0b - d), 255 },
                { clamp8(c1r + d), clamp8(c1g + d), clamp8(c1b + d), 255 },
                { clamp8(c1r - d), clamp8(c1g - d), clamp8(c1b - d), 255 },
            };
            if (!opaque) pal[2][0] = pal[2][1] = pal[2][2] = pal[2][3] = 0;
            for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
                int k = x * 4 + y, idx = (int)(((msb >> k) & 1u) << 1 | ((lsb >> k) & 1u));
                for (int c = 0; c < 4; c++) out[y * 4 + x][c] = (uint8_t)pal[idx][c];
            }
            return;
        }
        if (b0 + db < 0 || b0 + db > 31) {
            int ro = (int)((b >> 57) & 63u), go = (int)(((b >> 56) & 1u) << 6 | ((b >> 49) & 63u));
            int bo = (int)(((b >> 48) & 1u) << 5 | ((b >> 43) & 3u) << 3 | ((b >> 39) & 7u));
            int rh = (int)(((b >> 34) & 31u) << 1 | ((b >> 32) & 1u)), gh = (int)((b >> 25) & 127u), bh = (int)((b >> 19) & 63u);
            int rv = (int)((b >> 13) & 63u), gv = (int)((b >> 6) & 127u), bv = (int)(b & 63u);
            ro = (ro << 2) | (ro >> 4); go = (go << 1) | (go >> 6); bo = (bo << 2) | (bo >> 4);
            rh = (rh << 2) | (rh >> 4); gh = (gh << 1) | (gh >> 6); bh = (bh << 2) | (bh >> 4);
            rv = (rv << 2) | (rv >> 4); gv = (gv << 1) | (gv >> 6); bv = (bv << 2) | (bv >> 4);
            for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
                out[y * 4 + x][0] = (uint8_t)clamp8((x * (rh - ro) + y * (rv - ro) + 4 * ro + 2) >> 2);
                out[y * 4 + x][1] = (uint8_t)clamp8((x * (gh - go) + y * (gv - go) + 4 * go + 2) >> 2);
                out[y * 4 + x][2] = (uint8_t)clamp8((x * (bh - bo) + y * (bv - bo) + 4 * bo + 2) >> 2);
                out[y * 4 + x][3] = 255;
            }
            return;
        }
        int br[2] = { (r0 << 3) | (r0 >> 2), ((r0 + dr) << 3) | ((r0 + dr) >> 2) };
        int bg[2] = { (g0 << 3) | (g0 >> 2), ((g0 + dg) << 3) | ((g0 + dg) >> 2) };
        int bb[2] = { (b0 << 3) | (b0 >> 2), ((b0 + db) << 3) | ((b0 + db) >> 2) };
        int cw[2] = { (int)((b >> 37) & 7u), (int)((b >> 34) & 7u) };
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
            int sub = flip ? (y >= 2) : (x >= 2), k = x * 4 + y;
            int idx = (int)(((msb >> k) & 1u) << 1 | ((lsb >> k) & 1u));
            if (!opaque && idx == 2) { out[y * 4 + x][0] = out[y * 4 + x][1] = out[y * 4 + x][2] = out[y * 4 + x][3] = 0; continue; }
            int m = (!opaque && (idx == 0 || idx == 2)) ? 0 : k_etc_mod[cw[sub]][idx];
            out[y * 4 + x][0] = (uint8_t)clamp8(br[sub] + m);
            out[y * 4 + x][1] = (uint8_t)clamp8(bg[sub] + m);
            out[y * 4 + x][2] = (uint8_t)clamp8(bb[sub] + m);
            out[y * 4 + x][3] = 255;
        }
    } else {
        int br[2] = { (int)((b >> 60) & 15u) * 17, (int)((b >> 56) & 15u) * 17 };
        int bg[2] = { (int)((b >> 52) & 15u) * 17, (int)((b >> 48) & 15u) * 17 };
        int bb[2] = { (int)((b >> 44) & 15u) * 17, (int)((b >> 40) & 15u) * 17 };
        int cw[2] = { (int)((b >> 37) & 7u), (int)((b >> 34) & 7u) };
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
            int sub = flip ? (y >= 2) : (x >= 2), k = x * 4 + y;
            int idx = (int)(((msb >> k) & 1u) << 1 | ((lsb >> k) & 1u));
            int m = k_etc_mod[cw[sub]][idx];
            out[y * 4 + x][0] = (uint8_t)clamp8(br[sub] + m);
            out[y * 4 + x][1] = (uint8_t)clamp8(bg[sub] + m);
            out[y * 4 + x][2] = (uint8_t)clamp8(bb[sub] + m);
            out[y * 4 + x][3] = 255;
        }
    }
}

// Pack ETC2 T-mode block (r0=31, dr=+1 overflow -> r0_5=30 (11110), dr_3=2 (010): wait! Let's pack T-mode and H-mode with valid overflow patterns!)
// Wait: in T-mode, bits 61..60 MUST trigger r0 + dr > 31 or < 0 while preserving c0r[3:2] at bits 60..59 and c0r[1:0] at bits 57..56!
// Check Khronos DFS 15.3.1.2:
// r0 is bits 63..59 (5 bits), dr is bits 58..56 (3-bit two's complement).
// Bits 60..59 hold c0r[3:2], bits 57..56 hold c0r[1:0]. Free bits are 63, 62, 61, and 58!
// If bit 63..61 = 111 (r0 = 28 + c0r[3:2] >= 28) and bit 58 = 0 -> wait: if c0r[1:0] == 0 and bit 58 = 0, dr = 0, 28 + 0 = 28 (NOT overflow!).
// Whereas if bit 63..61 = 000 (r0 = c0r[3:2] <= 3) and bit 58 = 1 (dr = -4 + c0r[1:0] <= -1): r0 + dr <= 3 - 1 = 2? No, if c0r[3:2]=0 and c0r[1:0]=0, 0 + (-4) = -4 < 0; if c0r[3:2]=3 and c0r[1:0]=3, 3 + (-1) = 2 (NOT overflow)!
// Look closely at Khronos DFS 15.3.1.2: for EVERY (c0r[3:2], c0r[1:0]) in 0..3 x 0..3:
// - If c0r[1:0] != 0: set bits 63..61 = 111 (r0 >= 28) and bit 58 = 0 (dr = c0r[1:0] >= 1) ->Wait: if c0r[3:2]=0 and c0r[1:0]=1, 28 + 1 = 29 <= 31!
// Let's check for each 4-bit c0r = (hi2 << 2) | lo2 which (top3, bit58) guarantees r0 + dr < 0 or > 31:
// - If lo2 == 0: top3 = 0 (r0 = hi2 <= 3), bit58 = 1 (dr = -4) -> r0 + dr = hi2 - 4 <= -1 < 0! ALWAYS OVERFLOWS!
// - If lo2 == 1: top3 = 0 (r0 = hi2 <= 3), bit58 = 1 (dr = -3) -> if hi2 <= 2, hi2 - 3 <= -1 < 0! If hi2 == 3: top3 = 7 (r0 = 31), bit58 = 0 (dr = +1) -> 31 + 1 = 32 > 31!
// - If lo2 == 2: top3 = 7 (r0 = 28 + hi2 >= 28), bit58 = 0 (dr = +2) -> if hi2 >= 2, 30 + 2 >= 32 > 31! If hi2 <= 1: top3 = 0 (r0 = hi2 <= 1), bit58 = 1 (dr = -2) -> hi2 - 2 <= -1 < 0!
// - If lo2 == 3: top3 = 7 (r0 = 28 + hi2 >= 28), bit58 = 0 (dr = +3) -> if hi2 >= 1, 29 + 3 >= 32 > 31! If hi2 == 0: top3 = 0 (r0 = 0), bit58 = 1 (dr = -1) -> 0 - 1 = -1 < 0!
// EVERY SINGLE 4-BIT c0r (0..15) HAS AN EXACT (top3, bit58) THAT TRIGGERS r0 + dr OVERFLOW!
static uint64_t etc2_pack_t_header(int c0r4, int c0g4, int c0b4, int c1r4, int c1g4, int c1b4, int di, int opaque) {
    int hi2 = (c0r4 >> 2) & 3, lo2 = c0r4 & 3;
    uint32_t top3, b58;
    if (lo2 == 0 || (lo2 == 1 && hi2 <= 2) || (lo2 == 2 && hi2 <= 1) || (lo2 == 3 && hi2 == 0)) { top3 = 0u; b58 = 1u; }
    else { top3 = 7u; b58 = 0u; }
    uint64_t b = 0;
    b |= (uint64_t)top3 << 61;
    b |= (uint64_t)hi2 << 59;
    b |= (uint64_t)b58 << 58;
    b |= (uint64_t)lo2 << 56;
    b |= (uint64_t)(c0g4 & 15) << 52;
    b |= (uint64_t)(c0b4 & 15) << 48;
    b |= (uint64_t)(c1r4 & 15) << 44;
    b |= (uint64_t)(c1g4 & 15) << 40;
    b |= (uint64_t)(c1b4 & 15) << 36;
    b |= (uint64_t)((di >> 1) & 3) << 34;
    b |= (uint64_t)(opaque ? 1u : 0u) << 33;
    b |= (uint64_t)(di & 1) << 32;
    return b;
}

// Similarly for H-mode (Khronos DFS 15.3.1.3):
// r0 + dr MUST NOT overflow [0, 31], while g0 + dg MUST overflow (< 0 or > 31)!
// In H-mode:
// Bits 62..59 hold c0r4 (4 bits), bits 58..56 hold c0g4[3:1] (3 bits)!
// Look at r0 (bits 63..59) and dr (bits 58..56, signed 3-bit = s3_ext(c0g4[3:1])):
// - If bit 58 == 0 (dr in 0..3): set bit 63 = 0 -> r0 = c0r4 in 0..15, so r0 + dr in 0..18 (NEVER overflows [0,31]!).
// - If bit 58 == 1 (dr in -4..-1): set bit 63 = 1 -> r0 = 16 + c0r4 in 16..31, so r0 + dr in 12..30 (NEVER overflows [0,31]!).
// Now look at g0 (bits 55..51) and dg (bits 50..48):
// Bit 52 holds c0g4[0], bit 51 holds c0b4[3], bits 50..48 hold c0b4[2:0] ( wait: c0b4[2:0] are bits 49..47! Let's check!).
// Look at our silicon-verified H-mode decoder above:
//   c0g = (((b >> 56) & 7u) << 1 | ((b >> 52) & 1u)) * 17;  -> uses bit 52! Bits 55..53 are FREE!
//   c0b = (((b >> 51) & 1u) << 3 | ((b >> 47) & 7u)) * 17;  -> uses bit 51 and bits 49..47! Bit 50 is FREE!
// Check g0 (bits 55..51 = (free3 << 2) | (c0g4[0] << 1) | c0b4[3]) and dg (bits 50..48 = (free1 << 2) | c0b4[2:1]):
// Let hi2 = (c0g4[0] << 1) | c0b4[3], lo2 = (c0b4 >> 1) & 3 — the EXACT same 4-bit structure as T-mode's (top3, b58)!!
// When lo2 == 0 || (lo2 == 1 && hi2 <= 2) || (lo2 == 2 && hi2 <= 1) || (lo2 == 3 && hi2 == 0): free3 = 0, free1 = 1 -> g0 + dg < 0!
// Otherwise: free3 = 7, free1 = 0 -> g0 + dg > 31!
// EVERY SINGLE (c0r4, c0g4, c0b4) COMBINATION ENCODES CLEANLY IN H-MODE!
static uint64_t etc2_pack_h_header(int c0r4, int c0g4, int c0b4, int c1r4, int c1g4, int c1b4, int di, int opaque) {
    uint32_t v0 = ((uint32_t)c0r4 << 8) | ((uint32_t)c0g4 << 4) | (uint32_t)c0b4;
    uint32_t v1 = ((uint32_t)c1r4 << 8) | ((uint32_t)c1g4 << 4) | (uint32_t)c1b4;
    // In H-mode, (v0 >= v1) MUST equal (di & 1)! Notice if v0 == v1, v0 >= v1 is ALWAYS 1, so di must be odd (or we nudge c0/c1 if needed; caller ensures (v0 >= v1) == (di & 1))
    if ((v0 >= v1 ? 1 : 0) != (di & 1)) {
        int tr = c0r4, tg = c0g4, tb = c0b4; c0r4 = c1r4; c0g4 = c1g4; c0b4 = c1b4; c1r4 = tr; c1g4 = tg; c1b4 = tb;
    }
    uint32_t dr_bits = (uint32_t)((c0g4 >> 1) & 7), b63 = (dr_bits & 4u) ? 1u : 0u;
    int hi2 = ((c0g4 & 1) << 1) | ((c0b4 >> 3) & 1), lo2 = (c0b4 >> 1) & 3;
    uint32_t top3, b50;
    if (lo2 == 0 || (lo2 == 1 && hi2 <= 2) || (lo2 == 2 && hi2 <= 1) || (lo2 == 3 && hi2 == 0)) { top3 = 0u; b50 = 1u; }
    else { top3 = 7u; b50 = 0u; }
    uint64_t b = 0;
    b |= (uint64_t)b63 << 63;
    b |= (uint64_t)(c0r4 & 15) << 59;
    b |= (uint64_t)dr_bits << 56;
    b |= (uint64_t)top3 << 53;
    b |= (uint64_t)hi2 << 51;
    b |= (uint64_t)b50 << 50;
    b |= (uint64_t)(c0b4 & 7) << 47;   // lo2 (c0b4[2:1]) in 49..48, c0b4[0] in 47
    b |= (uint64_t)(c1r4 & 15) << 43;
    b |= (uint64_t)(c1g4 & 15) << 39;
    b |= (uint64_t)(c1b4 & 15) << 35;
    b |= (uint64_t)((di >> 2) & 1) << 34;
    b |= (uint64_t)(opaque ? 1u : 0u) << 33;
    b |= (uint64_t)((di >> 1) & 1) << 32;
    return b;
}

static uint64_t etc2_pack_planar(int ro6, int go7, int bo6, int rh6, int gh7, int bh6, int rv6, int gv7, int bv6) {
    uint32_t dr_bits = (uint32_t)(((ro6 & 3) << 1) | ((go7 >> 6) & 1)), b63 = (dr_bits & 4u) ? 1u : 0u;
    uint32_t dg_bits = (uint32_t)(((go7 & 3) << 1) | ((bo6 >> 5) & 1)), b55 = (dg_bits & 4u) ? 1u : 0u;
    int hi2 = (bo6 >> 3) & 3, lo2 = (bo6 >> 1) & 3;
    uint32_t top3, b42;
    if (lo2 == 0 || (lo2 == 1 && hi2 <= 2) || (lo2 == 2 && hi2 <= 1) || (lo2 == 3 && hi2 == 0)) { top3 = 0u; b42 = 1u; }
    else { top3 = 7u; b42 = 0u; }
    uint64_t b = 0;
    b |= (uint64_t)b63 << 63 | (uint64_t)(ro6 & 63) << 57 | (uint64_t)((go7 >> 6) & 1) << 56;
    b |= (uint64_t)b55 << 55 | (uint64_t)(go7 & 63) << 49 | (uint64_t)((bo6 >> 5) & 1) << 48;
    b |= (uint64_t)top3 << 45 | (uint64_t)hi2 << 43 | (uint64_t)b42 << 42 | (uint64_t)(bo6 & 7) << 39;
    b |= (uint64_t)((rh6 >> 1) & 31) << 34 | (1ull << 33) | (uint64_t)(rh6 & 1) << 32;
    b |= (uint64_t)(gh7 & 127) << 25 | (uint64_t)(bh6 & 63) << 19;
    b |= (uint64_t)(rv6 & 63) << 13 | (uint64_t)(gv7 & 127) << 6 | (uint64_t)(bv6 & 63);
    return b;
}

static uint32_t etc2_eval_palette(const uint8_t px[16][4], int has_transp, const int pal[4][4], int opaque, uint32_t *out_idx32) {
    uint32_t lsb = 0, msb = 0, err = 0;
    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
        int pi = y * 4 + x, k = x * 4 + y, best_i = 0;
        if (has_transp && px[pi][3] < 128) {
            best_i = 2;   // index 2 is transparent (0,0,0,0) when !opaque
            if (opaque) err += 255 * 255 * 4;
        } else {
            uint32_t be = 0xffffffffu;
            for (int i = 0; i < 4; i++) {
                if (!opaque && i == 2) continue;
                int dr = (int)px[pi][0] - pal[i][0], dg = (int)px[pi][1] - pal[i][1], db = (int)px[pi][2] - pal[i][2];
                uint32_t e = (uint32_t)(dr * dr + dg * dg + db * db);
                if (e < be) { be = e; best_i = i; }
            }
            err += be;
        }
        if (best_i & 1) lsb |= 1u << k;
        if (best_i & 2) msb |= 1u << k;
    }
    *out_idx32 = (msb << 16) | lsb;
    return err;
}

void nvn_bc1_to_etc2_block(int punch, const uint8_t bc[8], uint8_t etc2[8]) {
    uint8_t px[16][4];
    bcdec_bc1(bc, px, 16);
    int has_transp = 0;
    if (punch) {
        for (int i = 0; i < 16; i++) if (px[i][3] < 128) { has_transp = 1; break; }
    } else {
        for (int i = 0; i < 16; i++) px[i][3] = 255;
    }
    int opaque = !has_transp;
    uint32_t best_err = 0xffffffffu;
    uint64_t best_blk = 0;

    // 1. Differential (and Individual when !punch) subblock modes for flip = 0 (2x4) and flip = 1 (4x2)
    for (int flip = 0; flip < 2; flip++) {
        int mr[2] = {0, 0}, mg[2] = {0, 0}, mb[2] = {0, 0}, cnt[2] = {0, 0};
        for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
            int sub = flip ? (y >= 2) : (x >= 2), pi = y * 4 + x;
            if (!opaque && px[pi][3] < 128) continue;
            mr[sub] += px[pi][0]; mg[sub] += px[pi][1]; mb[sub] += px[pi][2]; cnt[sub]++;
        }
        for (int s = 0; s < 2; s++) if (cnt[s]) { mr[s] = (mr[s] + cnt[s] / 2) / cnt[s]; mg[s] = (mg[s] + cnt[s] / 2) / cnt[s]; mb[s] = (mb[s] + cnt[s] / 2) / cnt[s]; }
        if (!cnt[0] && cnt[1]) { mr[0] = mr[1]; mg[0] = mg[1]; mb[0] = mb[1]; }
        if (!cnt[1] && cnt[0]) { mr[1] = mr[0]; mg[1] = mg[0]; mb[1] = mb[0]; }

        int r5[2] = { (mr[0] * 31 + 127) / 255, (mr[1] * 31 + 127) / 255 };
        int g5[2] = { (mg[0] * 31 + 127) / 255, (mg[1] * 31 + 127) / 255 };
        int b5[2] = { (mb[0] * 31 + 127) / 255, (mb[1] * 31 + 127) / 255 };
        int dr = r5[1] - r5[0], dg = g5[1] - g5[0], db = b5[1] - b5[0];
        if (dr < -4) dr = -4; if (dr > 3) dr = 3;
        if (dg < -4) dg = -4; if (dg > 3) dg = 3;
        if (db < -4) db = -4; if (db > 3) db = 3;
        r5[1] = r5[0] + dr; g5[1] = g5[0] + dg; b5[1] = b5[0] + db;

        for (int ind = 0; ind < (punch ? 1 : 2); ind++) {
            int br[2], bg[2], bb[2], r4[2], g4[2], b4[2];
            if (!ind) {
                for (int s = 0; s < 2; s++) { br[s] = (r5[s] << 3) | (r5[s] >> 2); bg[s] = (g5[s] << 3) | (g5[s] >> 2); bb[s] = (b5[s] << 3) | (b5[s] >> 2); }
            } else {
                for (int s = 0; s < 2; s++) {
                    r4[s] = (mr[s] + 8) / 17; g4[s] = (mg[s] + 8) / 17; b4[s] = (mb[s] + 8) / 17;
                    br[s] = r4[s] * 17; bg[s] = g4[s] * 17; bb[s] = b4[s] * 17;
                }
            }
            uint32_t sub_err[2] = {0xffffffffu, 0xffffffffu};
            int best_cw[2] = {0, 0};
            uint32_t best_lsb[2] = {0, 0}, best_msb[2] = {0, 0};
            for (int s = 0; s < 2; s++) {
                for (int cw = 0; cw < 8; cw++) {
                    uint32_t e_sum = 0, lsb = 0, msb = 0;
                    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
                        if ((flip ? (y >= 2) : (x >= 2)) != s) continue;
                        int pi = y * 4 + x, k = x * 4 + y, bi = 0;
                        if (!opaque && px[pi][3] < 128) {
                            bi = 2;
                        } else {
                            uint32_t be = 0xffffffffu;
                            for (int idx = 0; idx < 4; idx++) {
                                if (!opaque && idx == 2) continue;
                                int m = (!opaque && idx == 0) ? 0 : k_etc_mod[cw][idx];
                                int er = (int)px[pi][0] - clamp8(br[s] + m);
                                int eg = (int)px[pi][1] - clamp8(bg[s] + m);
                                int eb = (int)px[pi][2] - clamp8(bb[s] + m);
                                uint32_t pe = (uint32_t)(er * er + eg * eg + eb * eb);
                                if (pe < be) { be = pe; bi = idx; }
                            }
                            e_sum += be;
                        }
                        if (bi & 1) lsb |= 1u << k;
                        if (bi & 2) msb |= 1u << k;
                    }
                    if (e_sum < sub_err[s]) { sub_err[s] = e_sum; best_cw[s] = cw; best_lsb[s] = lsb; best_msb[s] = msb; }
                }
            }
            uint32_t tot = sub_err[0] + sub_err[1];
            if (tot < best_err) {
                best_err = tot;
                uint64_t hdr = 0;
                if (!ind) {
                    hdr |= (uint64_t)(r5[0] & 31) << 59 | (uint64_t)(dr & 7) << 56;
                    hdr |= (uint64_t)(g5[0] & 31) << 51 | (uint64_t)(dg & 7) << 48;
                    hdr |= (uint64_t)(b5[0] & 31) << 43 | (uint64_t)(db & 7) << 40;
                    hdr |= (uint64_t)(opaque ? 1u : 0u) << 33;
                } else {
                    hdr |= (uint64_t)(r4[0] & 15) << 60 | (uint64_t)(r4[1] & 15) << 56;
                    hdr |= (uint64_t)(g4[0] & 15) << 52 | (uint64_t)(g4[1] & 15) << 48;
                    hdr |= (uint64_t)(b4[0] & 15) << 44 | (uint64_t)(b4[1] & 15) << 40;
                }
                hdr |= (uint64_t)(best_cw[0] & 7) << 37 | (uint64_t)(best_cw[1] & 7) << 34 | (uint64_t)flip << 32;
                hdr |= (uint64_t)(best_msb[0] | best_msb[1]) << 16 | (uint64_t)(best_lsb[0] | best_lsb[1]);
                best_blk = hdr;
                if (best_err == 0) { put_be64(etc2, best_blk); return; }
            }
        }
    }

    // 2. Block-wide 4-colour ETC2 H-mode & T-mode fitted from BC1's endpoints (both midpoints and direct endpoints)
    uint32_t w0 = (uint32_t)bc[0] | ((uint32_t)bc[1] << 8), w1 = (uint32_t)bc[2] | ((uint32_t)bc[3] << 8);
    int ref[16]; bca_col(w0, w1, w0 <= w1 ? 1u : 0u, ref);
    for (int mode_ep = 0; mode_ep < 2; mode_ep++) {
        int p0[3], p1[3];
        if (mode_ep == 0 && w0 > w1) {
            for (int c = 0; c < 3; c++) { p0[c] = (ref[c] + ref[8 + c] + 1) >> 1; p1[c] = (ref[12 + c] + ref[4 + c] + 1) >> 1; }
        } else {
            for (int c = 0; c < 3; c++) { p0[c] = ref[c]; p1[c] = ref[4 + c]; }
        }
        int h0r = (p0[0] + 8) / 17, h0g = (p0[1] + 8) / 17, h0b = (p0[2] + 8) / 17;
        int h1r = (p1[0] + 8) / 17, h1g = (p1[1] + 8) / 17, h1b = (p1[2] + 8) / 17;
        uint32_t hv0 = ((uint32_t)h0r << 8) | ((uint32_t)h0g << 4) | (uint32_t)h0b;
        uint32_t hv1 = ((uint32_t)h1r << 8) | ((uint32_t)h1g << 4) | (uint32_t)h1b;
        for (int di = 0; di < 8; di++) {
            if (hv0 == hv1 && (di & 1) == 0) continue;
            int c0r = h0r, c0g = h0g, c0b = h0b, c1r = h1r, c1g = h1g, c1b = h1b;
            if ((hv0 >= hv1 ? 1 : 0) != (di & 1)) { c0r = h1r; c0g = h1g; c0b = h1b; c1r = h0r; c1g = h0g; c1b = h0b; }
            int d = k_etc2_dist[di];
            int pal[4][4] = {
                { clamp8(c0r * 17 + d), clamp8(c0g * 17 + d), clamp8(c0b * 17 + d), 255 },
                { clamp8(c0r * 17 - d), clamp8(c0g * 17 - d), clamp8(c0b * 17 - d), 255 },
                { clamp8(c1r * 17 + d), clamp8(c1g * 17 + d), clamp8(c1b * 17 + d), 255 },
                { clamp8(c1r * 17 - d), clamp8(c1g * 17 - d), clamp8(c1b * 17 - d), 255 },
            };
            uint32_t idx32, err = etc2_eval_palette(px, has_transp, pal, opaque, &idx32);
            if (err < best_err) {
                best_err = err;
                best_blk = etc2_pack_h_header(c0r, c0g, c0b, c1r, c1g, c1b, di, opaque) | idx32;
            }
        }
    }
    for (int swap = 0; swap < 4; swap++) {
        const int *src0 = (swap & 1) ? &ref[4] : &ref[0];
        int mid1[3] = { (ref[4] + ref[8] + 1) / 2, (ref[5] + ref[9] + 1) / 2, (ref[6] + ref[10] + 1) / 2 };
        int mid0[3] = { (ref[0] + ref[8] + 1) / 2, (ref[1] + ref[9] + 1) / 2, (ref[2] + ref[10] + 1) / 2 };
        const int *src1 = (swap >= 2) ? ((swap & 1) ? &ref[0] : &ref[4]) : ((swap & 1) ? mid0 : mid1);
        int a0r = (src0[0] + 8) / 17, a0g = (src0[1] + 8) / 17, a0b = (src0[2] + 8) / 17;
        int a1r = (src1[0] + 8) / 17, a1g = (src1[1] + 8) / 17, a1b = (src1[2] + 8) / 17;
        for (int di = 0; di < 8; di++) {
            int d = k_etc2_dist[di];
            int pal[4][4] = {
                { a0r * 17, a0g * 17, a0b * 17, 255 },
                { clamp8(a1r * 17 + d), clamp8(a1g * 17 + d), clamp8(a1b * 17 + d), 255 },
                { a1r * 17, a1g * 17, a1b * 17, 255 },
                { clamp8(a1r * 17 - d), clamp8(a1g * 17 - d), clamp8(a1b * 17 - d), 255 },
            };
            uint32_t idx32, err = etc2_eval_palette(px, has_transp, pal, opaque, &idx32);
            if (err < best_err) {
                best_err = err;
                best_blk = etc2_pack_t_header(a0r, a0g, a0b, a1r, a1g, a1b, di, opaque) | idx32;
            }
        }
    }

    // 3. Orthogonal least-squares 2D Planar mode (opaque blocks: smoothly handles single-channel / arbitrary chromaticity ramps)
    if (opaque && best_err > 0) {
        int q6[3][3];
        for (int c = 0; c < 3; c++) {
            int sum = 0, su = 0, sv = 0;
            for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
                int v = px[y * 4 + x][c];
                sum += v; su += (2 * x - 3) * v; sv += (2 * y - 3) * v;
            }
            // mean = sum / 16, gx = su / 40, gy = sv / 40 -> O = (5*sum - 3*su - 3*sv)/80, H = O + 4*gx = (5*sum + 5*su - 3*sv)/80, V = O + 4*gy = (5*sum - 3*su + 5*sv)/80
            int o8 = clamp8((5 * sum - 3 * su - 3 * sv + 40) / 80);
            int h8 = clamp8((5 * sum + 5 * su - 3 * sv + 40) / 80);
            int v8 = clamp8((5 * sum - 3 * su + 5 * sv + 40) / 80);
            int mx = (c == 1) ? 127 : 63;
            q6[c][0] = (o8 * mx + 127) / 255;
            q6[c][1] = (h8 * mx + 127) / 255;
            q6[c][2] = (v8 * mx + 127) / 255;
        }
        uint64_t pblk = etc2_pack_planar(q6[0][0], q6[1][0], q6[2][0], q6[0][1], q6[1][1], q6[2][1], q6[0][2], q6[1][2], q6[2][2]);
        uint8_t pbe[8], pdec[16][4];
        put_be64(pbe, pblk);
        nvn_etc2_soft_decode(pbe, punch, pdec);
        uint32_t perr = 0;
        for (int i = 0; i < 16; i++) {
            int dr = (int)px[i][0] - pdec[i][0], dg = (int)px[i][1] - pdec[i][1], db = (int)px[i][2] - pdec[i][2];
            perr += (uint32_t)(dr * dr + dg * dg + db * db);
        }
        if (perr < best_err) { best_err = perr; best_blk = pblk; }
    }
    put_be64(etc2, best_blk);
}

void nvn_bc1_to_etc2(int punch, const uint8_t *src, size_t src_pitch, uint32_t w, uint32_t h, uint8_t *dst, size_t dst_pitch) {
    uint32_t nbx = (w + 3u) / 4u, nby = (h + 3u) / 4u;
    for (uint32_t by = 0; by < nby; by++) for (uint32_t bx = 0; bx < nbx; bx++)
        nvn_bc1_to_etc2_block(punch, src + (size_t)by * src_pitch + (size_t)bx * 8u, dst + (size_t)by * dst_pitch + (size_t)bx * 8u);
}

int nvn_etc2_psnr(int punch, const uint8_t *src, size_t src_pitch, uint32_t w, uint32_t h, int full, double *out_psnr) {
    if (!src || !w || !h) return 0;
    uint32_t nbx = (w + 3u) / 4u, nby = (h + 3u) / 4u, nch = punch ? 4u : 3u;
    uint64_t total = (uint64_t)nbx * nby;
    uint64_t step = (!full && total > XLAT_SAMPLE_BLOCKS) ? (total / XLAT_SAMPLE_BLOCKS) : 1ull;
    uint64_t ssd = 0, nsamp = 0;
    for (uint64_t bi = 0; bi < total; bi += step) {
        uint32_t by = (uint32_t)(bi / nbx), bx = (uint32_t)(bi % nbx);
        const uint8_t *b = src + (size_t)by * src_pitch + (size_t)bx * 8u;
        uint32_t vw = (w - bx * 4u) < 4u ? (w - bx * 4u) : 4u;
        uint32_t vh = (h - by * 4u) < 4u ? (h - by * 4u) : 4u;
        uint8_t etc[8], dec_px[16][4], ref_px[16][4];
        nvn_bc1_to_etc2_block(punch, b, etc);
        nvn_etc2_soft_decode(etc, punch, dec_px);
        bcdec_bc1(b, ref_px, 16);
        for (uint32_t y = 0; y < vh; y++) for (uint32_t x = 0; x < vw; x++) {
            uint32_t pi = y * 4u + x;
            int skip_rgb = (punch && ref_px[pi][3] == 0);
            for (uint32_t c = 0; c < nch; c++) {
                if (skip_rgb && c < 3u) continue;
                int d = (int)dec_px[pi][c] - (int)ref_px[pi][c];
                ssd += (uint64_t)(d * d);
                nsamp++;
            }
        }
    }
    if (out_psnr) *out_psnr = ssd_to_psnr((double)ssd, nsamp);
    return 1;
}

// ---------- BC4 / BC5 -> EAC (R11 / RG11, UNORM & SNORM) transcoder & silicon-verified soft decoder ----------
static const int k_eac_mod[16][8] = {
    { -3, -6, -9,-15,  2,  5,  8, 14 }, { -3, -7,-10,-13,  2,  6,  9, 12 },
    { -2, -5, -8,-13,  1,  4,  7, 12 }, { -2, -4, -6,-13,  1,  3,  5, 12 },
    { -3, -6, -8,-12,  2,  5,  7, 11 }, { -3, -7, -9,-11,  2,  6,  8, 10 },
    { -4, -7, -8,-11,  3,  6,  7, 10 }, { -3, -5, -8,-11,  2,  4,  7, 10 },
    { -2, -6, -8,-10,  1,  5,  7,  9 }, { -2, -5, -8,-10,  1,  4,  7,  9 },
    { -2, -4, -8,-10,  1,  3,  7,  9 }, { -2, -5, -7,-10,  1,  4,  6,  9 },
    { -3, -4, -7,-10,  2,  3,  6,  9 }, { -1, -2, -3,-10,  0,  1,  2,  9 },
    { -4, -6, -8, -9,  3,  5,  7,  8 }, { -3, -5, -7, -9,  2,  4,  6,  8 },
};

void nvn_eac_soft_decode_11(const uint8_t be[8], int snorm, int out11[16]) {
    uint64_t b = 0; for (int i = 0; i < 8; i++) b = (b << 8) | be[i];
    int base = snorm ? (int)(int8_t)be[0] : (int)be[0];
    if (snorm && base < -127) base = -127;
    int mult = (be[1] >> 4) & 15, tab = be[1] & 15;
    int b11 = snorm ? base * 8 : base * 8 + 4;
    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
        int k = x * 4 + y, idx = (int)((b >> (45 - 3 * k)) & 7u);
        int v = b11 + (mult ? k_eac_mod[tab][idx] * mult * 8 : k_eac_mod[tab][idx]);
        if (snorm) { if (v < -1023) v = -1023; if (v > 1023) v = 1023; }
        else { if (v < 0) v = 0; if (v > 2047) v = 2047; }
        out11[y * 4 + x] = v;
    }
}

// Decode BC4 palette (up to 8 distinct 11-bit target values in [0..2047] for UNORM or [-1023..1023] for SNORM) and per-texel indices
static void bc4_palette_11(int snorm, const uint8_t bc[8], int pal11[8], uint8_t t_idx[16]) {
    int a0, a1;
    if (snorm) {
        a0 = (int)(int8_t)bc[0]; if (a0 < -127) a0 = -127;
        a1 = (int)(int8_t)bc[1]; if (a1 < -127) a1 = -127;
    } else {
        a0 = bc[0]; a1 = bc[1];
    }
    int v[8]; v[0] = a0; v[1] = a1;
    if (a0 > a1) {
        v[2] = (56173 * a0 +  9363 * a1 + 32768) >> 16;
        v[3] = (46812 * a0 + 18724 * a1 + 32768) >> 16;
        v[4] = (37450 * a0 + 28086 * a1 + 32768) >> 16;
        v[5] = (28086 * a0 + 37450 * a1 + 32768) >> 16;
        v[6] = (18724 * a0 + 46812 * a1 + 32768) >> 16;
        v[7] = ( 9363 * a0 + 56173 * a1 + 32768) >> 16;
    } else {
        v[2] = (52429 * a0 + 13107 * a1 + 32768) >> 16;
        v[3] = (39321 * a0 + 26215 * a1 + 32768) >> 16;
        v[4] = (26215 * a0 + 39321 * a1 + 32768) >> 16;
        v[5] = (13107 * a0 + 52429 * a1 + 32768) >> 16;
        v[6] = snorm ? -127 : 0;
        v[7] = snorm ? 127 : 255;
    }
    for (int i = 0; i < 8; i++) {
        pal11[i] = snorm ? ((v[i] * 1023 + (v[i] >= 0 ? 63 : -63)) / 127) : ((v[i] * 2047 + 127) / 255);
    }
    uint32_t lo = (uint32_t)bc[0] | ((uint32_t)bc[1] << 8) | ((uint32_t)bc[2] << 16) | ((uint32_t)bc[3] << 24);
    uint32_t hi = (uint32_t)bc[4] | ((uint32_t)bc[5] << 8) | ((uint32_t)bc[6] << 16) | ((uint32_t)bc[7] << 24);
    for (uint32_t i = 0; i < 16; i++) {
        uint32_t p = 16u + 3u * i, k;
        if (p + 3u <= 32u) k = (lo >> p) & 7u;
        else if (p >= 32u) k = (hi >> (p - 32u)) & 7u;
        else k = ((lo >> p) | (hi << (32u - p))) & 7u;
        t_idx[i] = (uint8_t)k;
    }
}

void nvn_bc4_to_eac_block(int snorm, const uint8_t bc[8], uint8_t eac[8]) {
    int pal11[8], cnt[8] = {0};
    uint8_t t_idx[16];
    bc4_palette_11(snorm, bc, pal11, t_idx);
    for (int i = 0; i < 16; i++) cnt[t_idx[i]]++;
    int lo11 = 4096, hi11 = -4096;
    for (int k = 0; k < 8; k++) if (cnt[k]) {
        if (pal11[k] < lo11) lo11 = pal11[k];
        if (pal11[k] > hi11) hi11 = pal11[k];
    }
    int mid11 = (lo11 + hi11) / 2;
    int bmin = snorm ? -127 : 0, bmax = snorm ? 127 : 255;
    int base0 = snorm ? (mid11 >= 0 ? (mid11 + 4) / 8 : (mid11 - 4) / 8) : (mid11 / 8);
    if (base0 < bmin) base0 = bmin;
    if (base0 > bmax) base0 = bmax;

    uint64_t best_err = 0xffffffffffffffffull;
    int best_base = base0, best_mult = 0, best_tab = 0;
    uint8_t best_map[8] = {0};

    for (int mult = 0; mult <= 15; mult++) {
        for (int db = -2; db <= 2; db++) {
            int base = base0 + db * (mult > 1 ? (mult >> 1) : 1);
            if (base < bmin || base > bmax) continue;
            int b11 = snorm ? base * 8 : base * 8 + 4;
            for (int tab = 0; tab < 16; tab++) {
                int cand[8];
                for (int j = 0; j < 8; j++) {
                    int v = b11 + (mult ? k_eac_mod[tab][j] * mult * 8 : k_eac_mod[tab][j]);
                    if (snorm) { if (v < -1023) v = -1023; if (v > 1023) v = 1023; }
                    else { if (v < 0) v = 0; if (v > 2047) v = 2047; }
                    cand[j] = v;
                }
                uint64_t err = 0;
                uint8_t map[8] = {0};
                for (int k = 0; k < 8; k++) if (cnt[k]) {
                    int t = pal11[k], bj = 0, bd = 1 << 30;
                    for (int j = 0; j < 8; j++) {
                        int d = cand[j] - t; d = d < 0 ? -d : d;
                        if (d < bd) { bd = d; bj = j; }
                    }
                    map[k] = (uint8_t)bj;
                    err += (uint64_t)cnt[k] * (uint64_t)bd * (uint64_t)bd;
                    if (err >= best_err) break;
                }
                if (err < best_err) {
                    best_err = err; best_base = base; best_mult = mult; best_tab = tab;
                    memcpy(best_map, map, 8);
                    if (best_err == 0) goto done;
                }
            }
        }
    }
done:;
    uint64_t blk = ((uint64_t)(uint8_t)best_base << 56) | ((uint64_t)(best_mult & 15) << 52) | ((uint64_t)(best_tab & 15) << 48);
    for (int y = 0; y < 4; y++) for (int x = 0; x < 4; x++) {
        int pi = y * 4 + x, k = x * 4 + y;
        blk |= (uint64_t)(best_map[t_idx[pi]] & 7u) << (45 - 3 * k);
    }
    put_be64(eac, blk);
}

void nvn_bc45_to_eac(int is_bc5, int snorm, const uint8_t *src, size_t src_pitch, uint32_t w, uint32_t h, uint8_t *dst, size_t dst_pitch) {
    uint32_t nbx = (w + 3u) / 4u, nby = (h + 3u) / 4u;
    size_t bsz = is_bc5 ? 16u : 8u;
    for (uint32_t by = 0; by < nby; by++) for (uint32_t bx = 0; bx < nbx; bx++) {
        const uint8_t *s = src + (size_t)by * src_pitch + (size_t)bx * bsz;
        uint8_t *d = dst + (size_t)by * dst_pitch + (size_t)bx * bsz;
        nvn_bc4_to_eac_block(snorm, s, d);
        if (is_bc5) nvn_bc4_to_eac_block(snorm, s + 8u, d + 8u);
    }
}

int nvn_eac_psnr(int is_bc5, int snorm, const uint8_t *src, size_t src_pitch, uint32_t w, uint32_t h, int full, double *out_psnr) {
    if (!src || !w || !h) return 0;
    uint32_t nbx = (w + 3u) / 4u, nby = (h + 3u) / 4u, nch = is_bc5 ? 2u : 1u;
    size_t bsz = is_bc5 ? 16u : 8u;
    uint64_t total = (uint64_t)nbx * nby;
    uint64_t step = (!full && total > XLAT_SAMPLE_BLOCKS) ? (total / XLAT_SAMPLE_BLOCKS) : 1ull;
    double ssd = 0.0;
    uint64_t nsamp = 0;
    for (uint64_t bi = 0; bi < total; bi += step) {
        uint32_t by = (uint32_t)(bi / nbx), bx = (uint32_t)(bi % nbx);
        const uint8_t *b = src + (size_t)by * src_pitch + (size_t)bx * bsz;
        uint32_t vw = (w - bx * 4u) < 4u ? (w - bx * 4u) : 4u;
        uint32_t vh = (h - by * 4u) < 4u ? (h - by * 4u) : 4u;
        for (uint32_t ch = 0; ch < nch; ch++) {
            const uint8_t *cb = b + ch * 8u;
            uint8_t eac[8], ref8[16];
            int dec11[16];
            nvn_bc4_to_eac_block(snorm, cb, eac);
            nvn_eac_soft_decode_11(eac, snorm, dec11);
            bcdec_bc4(cb, ref8, 4, snorm);
            for (uint32_t y = 0; y < vh; y++) for (uint32_t x = 0; x < vw; x++) {
                uint32_t pi = y * 4u + x;
                // Compare both on normalized [0..255] scale so PSNR dB (peak = 255) matches RGBA8
                double ref_v = snorm ? (((int)(int8_t)ref8[pi] < -127 ? -127 : (int)(int8_t)ref8[pi]) * (127.5 / 127.0) + 127.5) : (double)ref8[pi];
                double dec_v = snorm ? ((double)dec11[pi] * (127.5 / 1023.0) + 127.5) : ((double)dec11[pi] * (255.0 / 2047.0));
                double d = dec_v - ref_v;
                ssd += d * d;
                nsamp++;
            }
        }
    }
    if (out_psnr) *out_psnr = ssd_to_psnr(ssd, nsamp);
    return 1;
}
