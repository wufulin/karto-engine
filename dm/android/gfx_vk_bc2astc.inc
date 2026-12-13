// MIT License — Karto Engine (Phase E3.1)
// ---------------- BC1-3 -> ASTC 4x4 GPU compute transcoding, optional ETC2/EAC modes & PSNR >= 38 dB quality gate ----------------
// Included by gfx_vk.c right after gfx_vk_bcdec.inc.
// Switches (env.txt / defaults.txt):
//   DM_VK_BC_MODE=astc|decode|etc2|astc+eac   (default: astc when !has_bc && has_astc; DM_NO_BC_ASTC=0 forces decode; DM_VK_BC_EAC=1 enables astc+eac)
//   DM_VK_BC_MIN_PSNR=<float>                 (default: 38.0 dB vs bcdec reference; <= 0 disables PSNR gate)
//   DM_VK_BC_PSNR_FULL=0|1                    (default: 0 = stratified up to 2048 blocks per check; 1 = 100% of blocks)
//   DM_NO_BC_ASTC_KEEP=0|1                    (default: 1 = honour <DM_ROOT>/bc3_keep_rgba8.tsv via nvn_texkey)

#include "nvn_bc2astc.h"
#include "nvn_bc_xlat.h"
#include "nvn_texkey.h"

enum { BCA_MODE_DECODE = 0, BCA_MODE_ASTC = 1, BCA_MODE_ETC2 = 2, BCA_MODE_ASTC_EAC = 3 };

static const uint32_t k_bca_cs[] =
#include "shaders/bc2astc.comp.inc"
;
static VkShaderModule g_bca_m;
static VkDescriptorSetLayout g_bca_dsl;
static VkPipelineLayout g_bca_pl;
static VkPipeline g_bca_p;

typedef struct { uint32_t bw, bh, src_stride_w, kind; } bca_pc;

// Live & cumulative VRAM and PSNR telemetry (protected by g_bk on texture replay paths)
static uint64_t g_bca_live_n, g_bca_live_xlat_n, g_bca_live_fb_n;
static uint64_t g_bca_xlat_bytes, g_bca_xlat_rgba8;
static uint64_t g_bca_live_bytes, g_bca_live_rgba8;
static uint64_t g_bca_eac_live_n, g_bca_eac_live_bytes, g_bca_eac_live_raw;
static uint64_t g_bca_dispatches, g_bca_blocks, g_bca_zero_clears;
static uint64_t g_bca_psnr_checks, g_bca_fb_keep, g_bca_fb_psnr, g_bca_fb_inplace, g_bca_fb_etc2_astc;
static double g_bca_psnr_min = 99.0, g_bca_psnr_sum = 0.0;

static int bca_mode(void) {
    static int m = -1;
    if (m >= 0) return m;
    if (g_vk.has_bc) { m = BCA_MODE_DECODE; return m; }
    const char *no_astc = getenv("DM_NO_BC_ASTC");
    const char *e = getenv("DM_VK_BC_MODE");
    const char *eac = getenv("DM_VK_BC_EAC");
    if ((no_astc && *no_astc == '0') || (e && (!strcmp(e, "decode") || !strcmp(e, "0") || !strcmp(e, "rgba8")))) m = BCA_MODE_DECODE;
    else if (e && !strcmp(e, "etc2") && g_vk.has_etc2) m = BCA_MODE_ETC2;
    else if (((e && !strcmp(e, "astc+eac")) || (eac && *eac == '1')) && g_vk.has_astc && g_vk.has_etc2) m = BCA_MODE_ASTC_EAC;
    else if (g_vk.has_astc) m = BCA_MODE_ASTC;
    else if (g_vk.has_etc2 && e && !strcmp(e, "etc2")) m = BCA_MODE_ETC2;
    else m = BCA_MODE_DECODE;
    const char *mn = m == BCA_MODE_ASTC ? "astc (BC1-3 -> ASTC 4x4 on GPU)" :
                     m == BCA_MODE_ETC2 ? "etc2 (BC1 -> ETC2 0.5 B/px, BC2-3 -> ASTC 4x4)" :
                     m == BCA_MODE_ASTC_EAC ? "astc+eac (BC1-3 -> ASTC 4x4, BC4-5 -> EAC R11/RG11)" :
                     "decode (CPU bcdec -> RGBA8/R8/RG8)";
    LOG("[vk] BC transcode mode: %s (has_bc=%d has_astc=%d has_etc2=%d; DM_VK_BC_MODE)", mn, g_vk.has_bc, g_vk.has_astc, g_vk.has_etc2);
    return m;
}

static double bca_min_psnr(void) {
    static double th = -1.0;
    if (th < 0.0) {
        const char *e = getenv("DM_VK_BC_MIN_PSNR");
        th = (e && *e) ? atof(e) : 38.0;
        if (th < 0.0) th = 0.0;
        LOG("[vk] BC transcode quality gate: min PSNR %.1f dB vs bcdec (DM_VK_BC_MIN_PSNR, full=%d)",
            th, getenv("DM_VK_BC_PSNR_FULL") && atoi(getenv("DM_VK_BC_PSNR_FULL")) != 0);
    }
    return th;
}

static int bca_psnr_full(void) {
    static int v = -1;
    if (v < 0) { const char *e = getenv("DM_VK_BC_PSNR_FULL"); v = e && atoi(e) != 0; }
    return v;
}

// ---------- bc3_keep_rgba8.tsv lookup (same nvn_texkey contract as nvn_mtl.m) ----------
static uint64_t *g_bca_keep_keys;
static size_t g_bca_keep_n;
static int g_bca_keep_loaded;
static nvn_hmap g_bca_keep_dec = {.klen = 8};   // serial -> 1 allow, 2 keep RGBA8

static int bca_keep_cmp(const void *a, const void *b) {
    uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
    return x < y ? -1 : (x > y ? 1 : 0);
}

static int bca_keep_on(void) {
    static int v = -1;
    if (v < 0) { const char *e = getenv("DM_NO_BC_ASTC_KEEP"); v = !(e && *e == '0'); }
    return v;
}

static void bca_keep_init(void) {
    if (g_bca_keep_loaded) return;
    g_bca_keep_loaded = 1;
    if (!bca_keep_on()) return;
    char path[768] = "";
    const char *explicit_p = getenv("DM_BC3_KEEP_TSV"), *root = getenv("DM_ROOT"), *spv = getenv("DM_SPV_DIR");
    if (explicit_p && *explicit_p) snprintf(path, sizeof path, "%s", explicit_p);
    else if (root && *root) snprintf(path, sizeof path, "%s/bc3_keep_rgba8.tsv", root);
    else if (spv && *spv) snprintf(path, sizeof path, "%s/../bc3_keep_rgba8.tsv", spv);
    if (!path[0]) return;
    FILE *f = fopen(path, "r");
    if (!f) return;
    size_t cap = 64, cnt = 0;
    g_bca_keep_keys = malloc(cap * sizeof *g_bca_keep_keys);
    char line[256];
    while (g_bca_keep_keys && fgets(line, sizeof line, f)) {
        if (line[0] == '#' || line[0] == '\n' || line[0] == '\r' || !line[0]) continue;
        unsigned long long k = strtoull(line, NULL, 16);
        if (!k) continue;
        if (cnt == cap) { cap *= 2; g_bca_keep_keys = realloc(g_bca_keep_keys, cap * sizeof *g_bca_keep_keys); }
        if (g_bca_keep_keys) g_bca_keep_keys[cnt++] = (uint64_t)k;
    }
    fclose(f);
    if (g_bca_keep_keys && cnt) qsort(g_bca_keep_keys, cnt, sizeof *g_bca_keep_keys, bca_keep_cmp);
    g_bca_keep_n = cnt;
    LOG("[vk] BC3 keep table (%s): %zu textures stay RGBA8", path, cnt);
}

static int bca_keep_hit(const tex_t *t) {
    bca_keep_init();
    if (!g_bca_keep_n || !bca_keep_on() || !t->has_layout || !t->mem || !t->L.size) return 0;
    if (t->pool && nvn_sparse_pool(t->pool)) return 0;
    if (t->serial) {
        intptr_t dec = (intptr_t)nvn_hm_get(&g_bca_keep_dec, &t->serial);
        if (dec) return dec == 2;
    }
    uint64_t span = t->L.size < 65536 ? t->L.size : 65536;
    if (!span || !mtl_addr((uint64_t)(uintptr_t)t->mem, span, NULL, NULL)) return 0;
    uint32_t kf = t->d.format == 0x48 ? 0x44 : (uint32_t)t->d.format;
    uint64_t key = nvn_texkey(t->mem, t->L.size, kf, t->d.width, t->d.height, t->d.levels ? t->d.levels : 1);
    int hit = bsearch(&key, g_bca_keep_keys, g_bca_keep_n, sizeof *g_bca_keep_keys, bca_keep_cmp) != NULL;
    if (t->serial) nvn_hm_put(&g_bca_keep_dec, &t->serial, (void *)(intptr_t)(hit ? 2 : 1));
    if (hit) g_bca_fb_keep++;
    return hit;
}

// ---------- Uncompressed baseline size & live memory accounting ----------
static uint64_t bca_uncomp_bytes(const vtex *v, int bpp) {
    uint64_t tot = 0;
    for (uint32_t l = 0; l < v->levels; l++) {
        uint32_t w = v->w >> l ? v->w >> l : 1, h = v->h >> l ? v->h >> l : 1;
        uint32_t z = v->type == VK_IMAGE_TYPE_3D ? (v->d >> l ? v->d >> l : 1) : 1;
        tot += (uint64_t)w * h * z * v->layers * (uint64_t)bpp;
    }
    return tot;
}

static void bca_mem_in(vtex *v, uint64_t msz) {
    if (v->nvfmt >= VK_FORMAT_BC1_RGB_UNORM_BLOCK && v->nvfmt <= VK_FORMAT_BC3_SRGB_BLOCK) {
        uint64_t raw = bca_uncomp_bytes(v, 4);
        int is_xlat = conv_is_block(v->conv);
        v->bca_base_bytes = raw;
        v->bca_tracked = is_xlat ? 1 : 2;
        g_bca_live_n++;
        if (is_xlat) {
            g_bca_live_xlat_n++;
            g_bca_xlat_bytes += msz;
            g_bca_xlat_rgba8 += raw;
        } else {
            g_bca_live_fb_n++;
        }
        g_bca_live_bytes += msz;
        g_bca_live_rgba8 += raw;
    } else if (v->nvfmt >= VK_FORMAT_BC4_UNORM_BLOCK && v->nvfmt <= VK_FORMAT_BC5_SNORM_BLOCK && conv_is_eac(v->conv)) {
        int bpp = (v->nvfmt == VK_FORMAT_BC5_UNORM_BLOCK || v->nvfmt == VK_FORMAT_BC5_SNORM_BLOCK) ? 2 : 1;
        uint64_t raw = bca_uncomp_bytes(v, bpp);
        v->bca_base_bytes = raw;
        v->bca_tracked = 3;
        g_bca_eac_live_n++;
        g_bca_eac_live_bytes += msz;
        g_bca_eac_live_raw += raw;
    }
}

static void bca_mem_out(vtex *v, uint64_t msz) {
    if (v->bca_tracked == 1 || v->bca_tracked == 2) {
        if (g_bca_live_n) g_bca_live_n--;
        if (v->bca_tracked == 1) {
            if (g_bca_live_xlat_n) g_bca_live_xlat_n--;
            g_bca_xlat_bytes = g_bca_xlat_bytes >= msz ? g_bca_xlat_bytes - msz : 0;
            g_bca_xlat_rgba8 = g_bca_xlat_rgba8 >= v->bca_base_bytes ? g_bca_xlat_rgba8 - v->bca_base_bytes : 0;
        } else {
            if (g_bca_live_fb_n) g_bca_live_fb_n--;
        }
        g_bca_live_bytes = g_bca_live_bytes >= msz ? g_bca_live_bytes - msz : 0;
        g_bca_live_rgba8 = g_bca_live_rgba8 >= v->bca_base_bytes ? g_bca_live_rgba8 - v->bca_base_bytes : 0;
        v->bca_tracked = 0; v->bca_base_bytes = 0;
    } else if (v->bca_tracked == 3) {
        if (g_bca_eac_live_n) g_bca_eac_live_n--;
        g_bca_eac_live_bytes = g_bca_eac_live_bytes >= msz ? g_bca_eac_live_bytes - msz : 0;
        g_bca_eac_live_raw = g_bca_eac_live_raw >= v->bca_base_bytes ? g_bca_eac_live_raw - v->bca_base_bytes : 0;
        v->bca_tracked = 0; v->bca_base_bytes = 0;
    }
}

static void bca_record_psnr(double psnr) {
    g_bca_psnr_checks++;
    g_bca_psnr_sum += psnr;
    if (psnr < g_bca_psnr_min) g_bca_psnr_min = psnr;
}

static int bca_check_slice_psnr(int conv, const uint8_t *src, size_t pitch, uint32_t w, uint32_t h, double *out_psnr) {
    double th = bca_min_psnr();
    if (th <= 0.0) { if (out_psnr) *out_psnr = 99.0; return 1; }
    double psnr = 99.0;
    int full = bca_psnr_full(), ok = 0;
    if (conv_is_bca(conv)) ok = nvn_bca_psnr(conv - CONV_BCA_BC1_RGBA + 1, src, pitch, w, h, full, &psnr);
    else if (conv_is_etc2(conv)) ok = nvn_etc2_psnr(conv == CONV_ETC2_RGBA1, src, pitch, w, h, full, &psnr);
    else if (conv_is_eac(conv)) ok = nvn_eac_psnr(conv == CONV_EAC_RG11 || conv == CONV_EAC_RG11S,
                                                  conv == CONV_EAC_R11S || conv == CONV_EAC_RG11S, src, pitch, w, h, full, &psnr);
    if (out_psnr) *out_psnr = psnr;
    if (!ok || psnr < th) return 0;
    bca_record_psnr(psnr);
    return 1;
}

// ---------- Format selection at vt_create ----------
static int bca_fmt_supported(VkFormat f) {
    VkFormatProperties fp;
    vkGetPhysicalDeviceFormatProperties(g_vk.pd, f, &fp);
    VkFormatFeatureFlags need = VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT | VK_FORMAT_FEATURE_TRANSFER_DST_BIT;
    return (fp.optimalTilingFeatures & need) == need;
}

static VkFormat bca_target(const tex_t *t, VkFormat nf, int *conv, int *px) {
    int mode = bca_mode();
    if (mode == BCA_MODE_DECODE || !t || t->d.target == NVN_TEXTURE_TARGET_BUFFER ||
        t->d.target == NVN_TEXTURE_TARGET_3D || t->d.samples > 1)
        return bc_target(nf, conv, px);

    uint32_t mtl_pf = 0; int kind = 0;
    if (nvn_bc_astc_fmt((uint32_t)t->d.format, &mtl_pf, &kind)) {
        int srgb = t->d.format >= 0x45;
        if (kind == NVN_BCA_BC3 && bca_keep_hit(t)) return bc_target(nf, conv, px);

        // Pre-check level 0 PSNR when guest storage is already present & readable (packaged / initial-content textures)
        int can_precheck = !is_linear(t) && t->mem && t->L.size && !(t->pool && nvn_sparse_pool(t->pool)) &&
                           (t->has_layout || nvn_hm_get(&g_cpuw, &t->serial)) &&
                           mtl_addr((uint64_t)(uintptr_t)t->mem, t->L.size, NULL, NULL) && mem_any(t->mem, t->L.size);
        uint8_t *l0 = NULL;
        size_t l0_pitch = 0;
        uint32_t w0 = t->d.width ? t->d.width : 1, h0 = t->d.height ? t->d.height : 1;
        if (can_precheck && bca_min_psnr() > 0.0) {
            int bw, bh, bpb = nvn_fmt_bpb(t->d.format, &bw, &bh);
            if (bpb > 0) {
                l0_pitch = (size_t)((w0 + bw - 1) / bw) * (size_t)bpb;
                size_t rows = (h0 + bh - 1) / bh;
                l0 = malloc(l0_pitch * rows);
                if (l0 && nvn_deswizzle(&t->d, 0, 0, t->mem, l0, l0_pitch) != 0) { free(l0); l0 = NULL; }
            }
        }

        if (mode == BCA_MODE_ETC2 && (kind == NVN_BCA_BC1_RGB || kind == NVN_BCA_BC1_RGBA)) {
            int punch = (kind == NVN_BCA_BC1_RGBA);
            VkFormat ef = punch ? (srgb ? VK_FORMAT_ETC2_R8G8B8A1_SRGB_BLOCK : VK_FORMAT_ETC2_R8G8B8A1_UNORM_BLOCK)
                                : (srgb ? VK_FORMAT_ETC2_R8G8B8_SRGB_BLOCK   : VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK);
            int ec = punch ? CONV_ETC2_RGBA1 : CONV_ETC2_RGB;
            if (bca_fmt_supported(ef)) {
                double psnr = 99.0;
                if (!l0 || bca_check_slice_psnr(ec, l0, l0_pitch, w0, h0, &psnr)) {
                    free(l0); *conv = ec; *px = 0; return ef;
                }
                g_bca_fb_etc2_astc++;
            }
        }

        if (g_vk.has_astc) {
            VkFormat af = srgb ? VK_FORMAT_ASTC_4x4_SRGB_BLOCK : VK_FORMAT_ASTC_4x4_UNORM_BLOCK;
            int ac = CONV_BCA_BC1_RGBA + (kind - 1);
            if (bca_fmt_supported(af)) {
                double psnr = 99.0;
                if (!l0 || bca_check_slice_psnr(ac, l0, l0_pitch, w0, h0, &psnr)) {
                    free(l0); *conv = ac; *px = 0; return af;
                }
                g_bca_fb_psnr++;
                static int nlog;
                if (nlog++ < 8) LOG("[vk] BC->ASTC quality gate precheck fallback (PSNR %.2f < %.1f dB): ser=%llu %ux%u fmt %#x stays RGBA8",
                                    psnr, bca_min_psnr(), (unsigned long long)t->serial, w0, h0, t->d.format);
            }
        }
        free(l0);
        return bc_target(nf, conv, px);
    }

    if (mode == BCA_MODE_ASTC_EAC && t->d.format >= 0x49 && t->d.format <= 0x4C) {
        int is_bc5 = (t->d.format >= 0x4B), snorm = ((t->d.format - 0x49) & 1) != 0;
        VkFormat ef = is_bc5 ? (snorm ? VK_FORMAT_EAC_R11G11_SNORM_BLOCK : VK_FORMAT_EAC_R11G11_UNORM_BLOCK)
                             : (snorm ? VK_FORMAT_EAC_R11_SNORM_BLOCK    : VK_FORMAT_EAC_R11_UNORM_BLOCK);
        int ec = is_bc5 ? (snorm ? CONV_EAC_RG11S : CONV_EAC_RG11) : (snorm ? CONV_EAC_R11S : CONV_EAC_R11);
        if (bca_fmt_supported(ef)) {
            int can_precheck = !is_linear(t) && t->mem && t->L.size && !(t->pool && nvn_sparse_pool(t->pool)) &&
                               (t->has_layout || nvn_hm_get(&g_cpuw, &t->serial)) &&
                               mtl_addr((uint64_t)(uintptr_t)t->mem, t->L.size, NULL, NULL) && mem_any(t->mem, t->L.size);
            if (can_precheck && bca_min_psnr() > 0.0) {
                int bw, bh, bpb = nvn_fmt_bpb(t->d.format, &bw, &bh);
                uint32_t w0 = t->d.width ? t->d.width : 1, h0 = t->d.height ? t->d.height : 1;
                size_t l0_pitch = (size_t)((w0 + bw - 1) / bw) * (size_t)bpb, rows = (h0 + bh - 1) / bh;
                uint8_t *l0 = bpb > 0 ? malloc(l0_pitch * rows) : NULL;
                if (l0 && nvn_deswizzle(&t->d, 0, 0, t->mem, l0, l0_pitch) == 0) {
                    double psnr = 99.0;
                    if (!bca_check_slice_psnr(ec, l0, l0_pitch, w0, h0, &psnr)) {
                        free(l0); g_bca_fb_psnr++; return bc_target(nf, conv, px);
                    }
                }
                free(l0);
            }
            *conv = ec; *px = 0; return ef;
        }
    }

    return bc_target(nf, conv, px);
}

// ---------- GPU compute pipeline & descriptor recycling for bc2astc.comp ----------
static int bca_init(void) {
    static int failed;
    if (g_bca_p) return 1;
    if (failed) return 0;
    VkShaderModuleCreateInfo mc = {.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof k_bca_cs, .pCode = k_bca_cs};
    VkDescriptorSetLayoutBinding b[2] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
    };
    VkDescriptorSetLayoutCreateInfo dl = {.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 2, .pBindings = b};
    VkPushConstantRange pr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(bca_pc)};
    VkPipelineLayoutCreateInfo pl = {.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pushConstantRangeCount = 1, .pPushConstantRanges = &pr};
    int ok = vkCreateShaderModule(g_vk.dev, &mc, NULL, &g_bca_m) == VK_SUCCESS &&
             vkCreateDescriptorSetLayout(g_vk.dev, &dl, NULL, &g_bca_dsl) == VK_SUCCESS;
    pl.pSetLayouts = &g_bca_dsl;
    ok = ok && vkCreatePipelineLayout(g_vk.dev, &pl, NULL, &g_bca_pl) == VK_SUCCESS;
    VkComputePipelineCreateInfo ci = {
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .layout = g_bca_pl,
        .stage = {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = g_bca_m, .pName = "main"},
    };
    uint64_t t0 = clock_gettime_nsec_np(CLOCK_MONOTONIC);
    ok = ok && vkCreateComputePipelines(g_vk.dev, pcache(), 1, &ci, NULL, &g_bca_p) == VK_SUCCESS;
    if (!ok) {
        failed = 1; g_bca_p = VK_NULL_HANDLE;
        RED_ONCE(210, "bc2astc compute pipeline failed to build: falling back to CPU bc2astc transcoding");
        return 0;
    }
    LOG("[vk] bc2astc GPU compute pipeline ready (%.1f ms)", (clock_gettime_nsec_np(CLOCK_MONOTONIC) - t0) / 1e6);
    return 1;
}

static VkDescriptorSet bca_set(VkBuffer ib, VkDeviceSize io, VkDeviceSize in, VkBuffer ob, VkDeviceSize oo, VkDeviceSize on) {
    chunk *c = cur(); if (!c) return VK_NULL_HANDLE;
    if (c->bca_used == c->nbca) {
        VkDescriptorSet s = ds_alloc(g_bca_dsl); if (!s) return VK_NULL_HANDLE;
        if (c->nbca == c->cbca) { c->cbca = c->cbca ? 2 * c->cbca : 16; c->bca = realloc(c->bca, (size_t)c->cbca * sizeof *c->bca); }
        c->bca[c->nbca++] = s;
    }
    VkDescriptorSet set = c->bca[c->bca_used++];
    VkDescriptorBufferInfo bi[2] = {{ib, io, in}, {ob, oo, on}};
    VkWriteDescriptorSet w[2] = {
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, set, 0, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi[0], NULL},
        {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, NULL, set, 1, 0, 1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, NULL, &bi[1], NULL},
    };
    vkUpdateDescriptorSets(g_vk.dev, 2, w, 0, NULL);
    return set;
}

static int bca_dispatch(uint32_t kind, VkBuffer ib, VkDeviceSize io, VkDeviceSize in, uint32_t bw, uint32_t bh, uint32_t src_stride_w,
                        VkBuffer ob, VkDeviceSize oo, VkDeviceSize on) {
    VkDeviceSize lim = g_vk.props.limits.maxStorageBufferRange;
    if (!bw || !bh || (lim && (in > lim || on > lim)) || !bca_init()) return 0;
    VkDescriptorSet set = bca_set(ib, io, in, ob, oo, on);
    VkCommandBuffer c = cb();
    if (!set || !c) return 0;
    bca_pc pc = {bw, bh, src_stride_w, kind};
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_COMPUTE, g_bca_p);
    vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_COMPUTE, g_bca_pl, 0, 1, &set, 0, NULL);
    vkCmdPushConstants(c, g_bca_pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof pc, &pc);
    vkCmdDispatch(c, (bw + 7) / 8, (bh + 7) / 8, 1);
    bf_reset();
    crumb('c', "bc2astc", "", (bw + 7) / 8, (bh + 7) / 8);
    g_bca_dispatches++;
    g_bca_blocks += (uint64_t)bw * bh;
    return 1;
}

// Fill every mip/layer of an uninitialized ASTC texture with valid void-extent zero blocks (0,0,0,0) so unstreamed mips never render error magenta
static void bca_clear_zero(vtex *v) {
    if (!v || !conv_is_bca(v->conv)) return;
    uint32_t bw0 = (v->w + 3u) / 4u, bh0 = (v->h + 3u) / 4u;
    VkDeviceSize nout = (VkDeviceSize)bw0 * bh0 * 16u;
    stg_sl out_sl = stg_take(nout, 16);
    if (!out_sl.p) return;
    int gpu_ok = bca_dispatch(0u, out_sl.b, out_sl.off, 16u, bw0, bh0, 0u, out_sl.b, out_sl.off, nout);
    if (!gpu_ok) {
        uint8_t zb[16]; nvn_astc_zero_block(zb);
        for (uint32_t i = 0; i < bw0 * bh0; i++) memcpy(out_sl.p + (size_t)i * 16u, zb, 16);
    }
    VkCommandBuffer c = cb(); if (!c) return;
    if (gpu_ok) cb_barrier();
    for (uint32_t l = 0; l < v->levels; l++) {
        uint32_t lw = v->w >> l ? v->w >> l : 1, lh = v->h >> l ? v->h >> l : 1;
        for (uint32_t y = 0; y < v->layers; y++) {
            VkBufferImageCopy r = {.bufferOffset = out_sl.off, .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, y, 1}, .imageExtent = {lw, lh, 1}};
            vkCmdCopyBufferToImage(c, out_sl.b, v->img, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
        }
    }
    cb_barrier();
    g_bca_zero_clears++;
}

// ---------- In-place fallback from block-transcoded ASTC/ETC2/EAC image to decoded RGBA8/R8/RG8 (or ASTC in ETC2 mode) ----------
static int vt_recreate_as(vtex *v, VkFormat new_f, int new_conv, int new_px, const char *why, double psnr) {
    VkFormatProperties fp; vkGetPhysicalDeviceFormatProperties(g_vk.pd, new_f, &fp);
    VkFormatFeatureFlags ff = fp.optimalTilingFeatures;
    VkImageUsageFlags u = 0;
    if (ff & VK_FORMAT_FEATURE_TRANSFER_SRC_BIT) u |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (ff & VK_FORMAT_FEATURE_TRANSFER_DST_BIT) u |= VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (ff & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) u |= VK_IMAGE_USAGE_SAMPLED_BIT;
    if (ff & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) u |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if ((v->desc.flags & NVN_TEXTURE_FLAGS_IMAGE) && (ff & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)) u |= VK_IMAGE_USAGE_STORAGE_BIT;
    int comp = new_f >= VK_FORMAT_BC1_RGB_UNORM_BLOCK && new_f <= VK_FORMAT_ASTC_12x12_SRGB_BLOCK;
    int mut = v->aspect == VK_IMAGE_ASPECT_COLOR_BIT && !comp, fixed = 0;
    VkFormat fl[2] = {new_f, srgb_twin(new_f)};
    VkImageFormatListCreateInfoKHR fli = {.sType = VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO_KHR, .viewFormatCount = fl[1] ? 2 : 1, .pViewFormats = fl};
    if (mut && !(u & VK_IMAGE_USAGE_STORAGE_BIT) && ubwc_on()) { fixed = 1; mut = fl[1] != VK_FORMAT_UNDEFINED; }
    if (comp && fl[1]) { mut = 1; fixed = g_fmt_list; }
    VkImageCreateInfo ic = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = v->type, .format = new_f, .extent = {v->w, v->h, v->d},
        .mipLevels = v->levels, .arrayLayers = v->layers, .samples = v->samples, .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = u, .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
        .flags = ((v->desc.target == 8 || v->desc.target == 9) && v->layers % 6 == 0 ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0) |
                 ((u & VK_IMAGE_USAGE_STORAGE_BIT) || mut ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT : 0),
        .pNext = (fixed && mut) ? &fli : NULL,
    };
    VkImage img = VK_NULL_HANDLE;
    if (vkCreateImage(g_vk.dev, &ic, NULL, &img) != VK_SUCCESS) return 0;
    VkMemoryRequirements mr; vkGetImageMemoryRequirements(g_vk.dev, img, &mr);
    uint64_t msz = 0; uint32_t mty = 0;
    VkDeviceMemory mem = img_mem(&mr, &msz, &mty);
    if (!mem) { vkDestroyImage(g_vk.dev, img, NULL); return 0; }
    vkBindImageMemory(g_vk.dev, img, mem, 0);
    VkCommandBuffer c = cb();
    if (!c) { vkDestroyImage(g_vk.dev, img, NULL); vkFreeMemory(g_vk.dev, mem, NULL); return 0; }
    cb_barrier();
    VkImageMemoryBarrier b = {
        .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT,
        .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED, .newLayout = VK_IMAGE_LAYOUT_GENERAL,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image = img, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS},
    };
    vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);

    VkFormatProperties fs; vkGetPhysicalDeviceFormatProperties(g_vk.pd, v->fmt, &fs);
    int can_blit = !comp && (fs.optimalTilingFeatures & VK_FORMAT_FEATURE_BLIT_SRC_BIT) && (ff & VK_FORMAT_FEATURE_BLIT_DST_BIT);
    if (can_blit && (v->gpu_w || v->filled || v->pkg)) {
        for (uint32_t l = 0; l < v->levels; l++) {
            int32_t lw = (int32_t)(v->w >> l ? v->w >> l : 1), lh = (int32_t)(v->h >> l ? v->h >> l : 1);
            for (uint32_t y = 0; y < v->layers; y++) {
                VkImageBlit bl = {.srcSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, y, 1}, .srcOffsets = {{0, 0, 0}, {lw, lh, 1}},
                                  .dstSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, l, y, 1}, .dstOffsets = {{0, 0, 0}, {lw, lh, 1}}};
                vkCmdBlitImage(c, v->img, VK_IMAGE_LAYOUT_GENERAL, img, VK_IMAGE_LAYOUT_GENERAL, 1, &bl, VK_FILTER_NEAREST);
            }
        }
    } else if (!comp) {
        VkImageSubresourceRange rg = {VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
        VkClearColorValue z = {{0}};
        vkCmdClearColorImage(c, img, VK_IMAGE_LAYOUT_GENERAL, &z, 1, &rg);
    }
    cb_barrier();

    vkb_frame_forget(v->serial);
    views_drop(v->img);
    dead_add(3, (uint64_t)v->img);
    vt_mem_drop(v);   // calls im_out -> bca_mem_out under old conv
    v->vm.iv = VK_NULL_HANDLE;
    v->img = img; v->mem = mem; v->mem_type = mty;
    v->fmt = new_f; v->conv = new_conv; v->px = new_px;
    v->usage = u; v->ext_store = 0; v->mutable_ = mut || (u & VK_IMAGE_USAGE_STORAGE_BIT); v->fixed_fmt = fixed;
    g_vt_gen++;
    im_in(v, msz);    // records under new_conv
    if (comp) bca_clear_zero(v);
    g_bca_fb_inplace++;
    if (!comp) g_bca_fb_psnr++;
    static int nlog;
    if (nlog++ < 12) LOG("[vk] BC quality gate in-place fallback (%s, PSNR %.2f < %.1f dB): ser=%llu %ux%u fmt %#x -> vk%d",
                         why, psnr, bca_min_psnr(), (unsigned long long)v->serial, v->w, v->h, v->desc.format, (int)new_f);
    return 1;
}

static int vt_fallback_decode(vtex *v, const char *why, double psnr) {
    int nc = 0, npx = 0;
    VkFormat nf = bc_target(v->nvfmt, &nc, &npx);
    return vt_recreate_as(v, nf, nc, npx, why, psnr);
}

// ---------- Packaged / initial-content upload (vt_upload_) for block-transcoded textures ----------
static int bca_upload_tex(vtex *v, const tex_t *t, const uint8_t *src, int bw, int bh, int bpb, size_t *out_bytes) {
    // 1. Deswizzle level 0 layer 0 first to run PSNR >= 38 dB gate if not already pre-checked
    uint32_t w0 = v->w, h0 = v->h;
    size_t p0 = (size_t)((w0 + bw - 1) / bw) * (size_t)bpb, r0 = (h0 + bh - 1) / bh;
    uint8_t *l0 = malloc(p0 * r0);
    if (!l0) return 0;
    if (is_linear(t)) {
        size_t srow = t->L.layer_size / (r0 ? r0 : 1);
        for (size_t r = 0; r < r0; r++) {
            size_t cp = srow < p0 ? srow : p0;
            memcpy(l0 + r * p0, src + r * srow, cp);
            if (cp < p0) memset(l0 + r * p0 + cp, 0, p0 - cp);
        }
    } else if (nvn_deswizzle(&t->d, 0, 0, src, l0, p0) != 0) {
        RED_ONCE(21, "deswizzle failed format %#x target %d", t->d.format, t->d.target);
        free(l0); return 0;
    }

    double psnr = 99.0;
    if (!bca_check_slice_psnr(v->conv, l0, p0, w0, h0, &psnr)) {
        // In ETC2 mode, try ASTC 4x4 fallback before RGBA8!
        if (conv_is_etc2(v->conv) && g_vk.has_astc) {
            uint32_t mtl_pf = 0; int kind = 0;
            if (nvn_bc_astc_fmt((uint32_t)t->d.format, &mtl_pf, &kind)) {
                int ac = CONV_BCA_BC1_RGBA + (kind - 1);
                VkFormat af = t->d.format >= 0x45 ? VK_FORMAT_ASTC_4x4_SRGB_BLOCK : VK_FORMAT_ASTC_4x4_UNORM_BLOCK;
                double apsnr = 99.0;
                if (bca_check_slice_psnr(ac, l0, p0, w0, h0, &apsnr) && vt_recreate_as(v, af, ac, 0, "ETC2->ASTC4x4", psnr)) {
                    g_bca_fb_etc2_astc++;
                    goto transcode_now;
                }
            }
        }
        free(l0);
        if (!vt_fallback_decode(v, "upload", psnr)) return 0;
        return -1;   // caller falls through to standard CPU bc_decode upload path
    }

transcode_now:;
    int is_astc = conv_is_bca(v->conv);
    size_t dst_bpb = is_astc ? 16u : (v->conv == CONV_EAC_RG11 || v->conv == CONV_EAC_RG11S ? 16u : 8u);
    size_t sbo_al = g_vk.props.limits.minStorageBufferOffsetAlignment;
    if (sbo_al < 16u) sbo_al = 16u;
    size_t total_in = 0, total_out = 0, copy_bytes = 0;
    for (unsigned l = 0; l < v->levels; l++) {
        uint32_t w = v->w >> l ? v->w >> l : 1, h = v->h >> l ? v->h >> l : 1;
        uint32_t nbx = (w + 3u) / 4u, nby = (h + 3u) / 4u;
        size_t in_sz = (size_t)nbx * nby * (size_t)bpb, out_sz = (size_t)nbx * nby * dst_bpb;
        total_in += ((in_sz + sbo_al - 1u) / sbo_al * sbo_al) * v->layers;
        total_out += ((out_sz + sbo_al - 1u) / sbo_al * sbo_al) * v->layers;
        copy_bytes += out_sz * v->layers;
    }

    if (is_astc) {
        uint32_t kind = (uint32_t)(v->conv - CONV_BCA_BC1_RGBA + 1);
        stg_sl in_sl = stg_take(total_in, 16), out_sl = stg_take(total_out, 16);
        if (!in_sl.p || !out_sl.p) { free(l0); return 0; }
        size_t ioff = 0, ooff = 0;
        for (unsigned l = 0; l < v->levels; l++) {
            uint32_t w = v->w >> l ? v->w >> l : 1, h = v->h >> l ? v->h >> l : 1;
            uint32_t nbx = (w + 3u) / 4u, nby = (h + 3u) / 4u;
            size_t pitch = (size_t)nbx * (size_t)bpb, in_sz = pitch * nby, out_sz = (size_t)nbx * nby * 16u;
            size_t in_step = (in_sz + sbo_al - 1u) / sbo_al * sbo_al, out_step = (out_sz + sbo_al - 1u) / sbo_al * sbo_al;
            for (unsigned y = 0; y < v->layers; y++) {
                if (l == 0 && y == 0) memcpy(in_sl.p + ioff, l0, in_sz);
                else if (is_linear(t)) memset(in_sl.p + ioff, 0, in_sz);
                else if (nvn_deswizzle(&t->d, l, y, src, in_sl.p + ioff, pitch) != 0) { free(l0); return 0; }
                int gpu_ok = bca_dispatch(kind, in_sl.b, in_sl.off + ioff, in_sz, nbx, nby, nbx * (bpb == 8 ? 2u : 4u), out_sl.b, out_sl.off + ooff, out_sz);
                if (!gpu_ok) nvn_bc2astc((uint32_t)t->d.format, in_sl.p + ioff, pitch, w, h, out_sl.p + ooff, (size_t)nbx * 16u);
                ioff += in_step; ooff += out_step;
            }
        }
        free(l0);
        VkCommandBuffer c = cb(); if (!c) return 0;
        cb_barrier();
        ooff = 0;
        for (unsigned l = 0; l < v->levels; l++) {
            uint32_t w = v->w >> l ? v->w >> l : 1, h = v->h >> l ? v->h >> l : 1;
            size_t out_sz = (size_t)((w + 3u) / 4u) * ((h + 3u) / 4u) * 16u;
            size_t out_step = (out_sz + sbo_al - 1u) / sbo_al * sbo_al;
            for (unsigned y = 0; y < v->layers; y++) {
                VkBufferImageCopy r = {.bufferOffset = out_sl.off + ooff, .imageSubresource = {v->aspect, l, y, 1}, .imageExtent = {w, h, 1}};
                vkCmdCopyBufferToImage(c, out_sl.b, v->img, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
                ooff += out_step;
            }
        }
        cb_barrier();
        *out_bytes = copy_bytes;
        return 1;
    }

    // ETC2 or EAC evaluation path
    stg_sl out_sl = stg_take(total_out, 16);
    if (!out_sl.p) { free(l0); return 0; }
    VkCommandBuffer c = cb(); if (!c) { free(l0); return 0; }
    uint8_t *tmp = NULL; size_t ooff = 0;
    for (unsigned l = 0; l < v->levels; l++) {
        uint32_t w = v->w >> l ? v->w >> l : 1, h = v->h >> l ? v->h >> l : 1;
        uint32_t nbx = (w + 3u) / 4u, nby = (h + 3u) / 4u;
        size_t pitch = (size_t)nbx * (size_t)bpb, in_sz = pitch * nby, dpitch = (size_t)nbx * dst_bpb, out_sz = dpitch * nby;
        for (unsigned y = 0; y < v->layers; y++) {
            const uint8_t * slice_in = l0;
            if (!(l == 0 && y == 0)) {
                tmp = realloc(tmp, in_sz);
                if (nvn_deswizzle(&t->d, l, y, src, tmp, pitch) != 0) { free(tmp); free(l0); return 0; }
                slice_in = tmp;
            }
            if (conv_is_etc2(v->conv)) nvn_bc1_to_etc2(v->conv == CONV_ETC2_RGBA1, slice_in, pitch, w, h, out_sl.p + ooff, dpitch);
            else nvn_bc45_to_eac(v->conv == CONV_EAC_RG11 || v->conv == CONV_EAC_RG11S,
                                 v->conv == CONV_EAC_R11S || v->conv == CONV_EAC_RG11S, slice_in, pitch, w, h, out_sl.p + ooff, dpitch);
            VkBufferImageCopy r = {.bufferOffset = out_sl.off + ooff, .imageSubresource = {v->aspect, l, y, 1}, .imageExtent = {w, h, 1}};
            vkCmdCopyBufferToImage(c, out_sl.b, v->img, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
            ooff += out_sz;
        }
    }
    free(tmp); free(l0);
    cb_barrier();
    *out_bytes = total_out;
    return 1;
}

// ---------- Streamed CopyBufferToTexture (copy_b2t) for block-transcoded textures ----------
static int bca_copy_b2t(vtex *v, const p_copy_b2t *c, unsigned level, unsigned layer0, size_t rb, size_t rows, size_t row, size_t img, int is3d, int nz) {
    uint32_t cw = (uint32_t)c->r.width, ch = (uint32_t)c->r.height;
    uint32_t nbx = (cw + 3u) / 4u, nby = (ch + 3u) / 4u;
    if (!nbx || !nby) return 1;

    // 1. Quality gate check on level 0 (or large subregions >= 16x16; tiny 1x1-8x8 mip tail updates follow level 0's format)
    if (level == 0 || (cw >= 16u && ch >= 16u)) {
        for (int z = 0; z < nz; z++) {
            const uint8_t *src = (const uint8_t *)c->src + (size_t)z * img;
            double psnr = 99.0;
            if (!bca_check_slice_psnr(v->conv, src, row, cw, ch, &psnr)) {
                if (conv_is_etc2(v->conv) && g_vk.has_astc) {
                    uint32_t mtl_pf = 0; int kind = 0;
                    if (nvn_bc_astc_fmt((uint32_t)c->tex->d.format, &mtl_pf, &kind)) {
                        int ac = CONV_BCA_BC1_RGBA + (kind - 1);
                        VkFormat af = c->tex->d.format >= 0x45 ? VK_FORMAT_ASTC_4x4_SRGB_BLOCK : VK_FORMAT_ASTC_4x4_UNORM_BLOCK;
                        double apsnr = 99.0;
                        if (bca_check_slice_psnr(ac, src, row, cw, ch, &apsnr) && vt_recreate_as(v, af, ac, 0, "copy_b2t ETC2->ASTC4x4", psnr)) {
                            g_bca_fb_etc2_astc++;
                            break;
                        }
                    }
                }
                if (!vt_fallback_decode(v, "copy_b2t", psnr)) return 1;
                return 0;   // caller falls through to CPU bc_decode path on the newly converted RGBA8/R8/RG8 vtex!
            }
        }
    }

    // Clamp imageExtent against mip bounds as required by Vulkan for compressed copies
    uint32_t mip_w = v->w >> level ? v->w >> level : 1, mip_h = v->h >> level ? v->h >> level : 1;
    uint32_t xo = (uint32_t)c->r.xoffset, yo = (uint32_t)c->r.yoffset;
    if (xo >= mip_w || yo >= mip_h) return 1;
    uint32_t ew = xo + cw > mip_w ? mip_w - xo : cw;
    uint32_t eh = yo + ch > mip_h ? mip_h - yo : ch;

    if (conv_is_bca(v->conv)) {
        uint32_t kind = (uint32_t)(v->conv - CONV_BCA_BC1_RGBA + 1);
        size_t bpb = (kind == NVN_BCA_BC1_RGBA || kind == NVN_BCA_BC1_RGB) ? 8u : 16u;
        size_t in_slice = (size_t)nbx * nby * bpb, out_slice = (size_t)nbx * nby * 16u;
        for (int z = 0; z < nz; z++) {
            const uint8_t *src = (const uint8_t *)c->src + (size_t)z * img;
            stg_sl in_sl = stg_take(in_slice, 16), out_sl = stg_take(out_slice, 16);
            if (!in_sl.p || !out_sl.p) return 1;
            if (row == rb) memcpy(in_sl.p, src, rb * rows);
            else for (size_t y = 0; y < rows; y++) memcpy(in_sl.p + y * rb, src + y * row, rb);
            int gpu_ok = bca_dispatch(kind, in_sl.b, in_sl.off, in_slice, nbx, nby, nbx * (bpb == 8u ? 2u : 4u), out_sl.b, out_sl.off, out_slice);
            if (!gpu_ok) nvn_bc2astc((uint32_t)c->tex->d.format, in_sl.p, rb, cw, ch, out_sl.p, (size_t)nbx * 16u);
            VkCommandBuffer cbuf = cb(); if (!cbuf) return 1;
            if (gpu_ok) cb_barrier();
            VkBufferImageCopy r = {
                .bufferOffset = out_sl.off,
                .bufferRowLength = nbx * 4u,
                .bufferImageHeight = nby * 4u,
                .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, is3d ? 0 : layer0 + (unsigned)c->r.zoffset + (unsigned)z, 1},
                .imageOffset = {(int32_t)xo, (int32_t)yo, is3d ? c->r.zoffset + z : 0},
                .imageExtent = {ew, eh, 1},
            };
            vkCmdCopyBufferToImage(cbuf, out_sl.b, v->img, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
        }
        cb_barrier();
        return 1;
    }

    // ETC2 or EAC copy_b2t
    size_t dst_bpb = (v->conv == CONV_EAC_RG11 || v->conv == CONV_EAC_RG11S) ? 16u : 8u;
    size_t dpitch = (size_t)nbx * dst_bpb, out_slice = dpitch * nby;
    stg_sl out_sl = stg_take(out_slice * (size_t)nz, 16);
    VkCommandBuffer cbuf = cb();
    if (!out_sl.p || !cbuf) return 1;
    for (int z = 0; z < nz; z++) {
        const uint8_t *src = (const uint8_t *)c->src + (size_t)z * img;
        uint8_t *dst = out_sl.p + (size_t)z * out_slice;
        if (conv_is_etc2(v->conv)) nvn_bc1_to_etc2(v->conv == CONV_ETC2_RGBA1, src, row, cw, ch, dst, dpitch);
        else nvn_bc45_to_eac(v->conv == CONV_EAC_RG11 || v->conv == CONV_EAC_RG11S,
                             v->conv == CONV_EAC_R11S || v->conv == CONV_EAC_RG11S, src, row, cw, ch, dst, dpitch);
        VkBufferImageCopy r = {
            .bufferOffset = out_sl.off + (size_t)z * out_slice,
            .bufferRowLength = nbx * 4u,
            .bufferImageHeight = nby * 4u,
            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, is3d ? 0 : layer0 + (unsigned)c->r.zoffset + (unsigned)z, 1},
            .imageOffset = {(int32_t)xo, (int32_t)yo, is3d ? c->r.zoffset + z : 0},
            .imageExtent = {ew, eh, 1},
        };
        vkCmdCopyBufferToImage(cbuf, out_sl.b, v->img, VK_IMAGE_LAYOUT_GENERAL, 1, &r);
    }
    cb_barrier();
    return 1;
}

static VkFormat bca_view_format(const vtex *v, VkFormat f) {
    if (conv_is_bca(v->conv) && f >= VK_FORMAT_BC1_RGB_UNORM_BLOCK && f <= VK_FORMAT_BC3_SRGB_BLOCK)
        return (f & 1) ? VK_FORMAT_ASTC_4x4_UNORM_BLOCK : VK_FORMAT_ASTC_4x4_SRGB_BLOCK;
    if (v->conv == CONV_ETC2_RGB && f >= VK_FORMAT_BC1_RGB_UNORM_BLOCK && f <= VK_FORMAT_BC1_RGBA_SRGB_BLOCK)
        return (f & 1) ? VK_FORMAT_ETC2_R8G8B8_UNORM_BLOCK : VK_FORMAT_ETC2_R8G8B8_SRGB_BLOCK;
    if (v->conv == CONV_ETC2_RGBA1 && f >= VK_FORMAT_BC1_RGB_UNORM_BLOCK && f <= VK_FORMAT_BC1_RGBA_SRGB_BLOCK)
        return (f & 1) ? VK_FORMAT_ETC2_R8G8B8A1_UNORM_BLOCK : VK_FORMAT_ETC2_R8G8B8A1_SRGB_BLOCK;
    if (conv_is_eac(v->conv)) {
        if (f == VK_FORMAT_BC4_UNORM_BLOCK) return VK_FORMAT_EAC_R11_UNORM_BLOCK;
        if (f == VK_FORMAT_BC4_SNORM_BLOCK) return VK_FORMAT_EAC_R11_SNORM_BLOCK;
        if (f == VK_FORMAT_BC5_UNORM_BLOCK) return VK_FORMAT_EAC_R11G11_UNORM_BLOCK;
        if (f == VK_FORMAT_BC5_SNORM_BLOCK) return VK_FORMAT_EAC_R11G11_SNORM_BLOCK;
    }
    int c, px;
    return bc_target(f, &c, &px);
}

static void bca_stat(void) {
    if (!g_bca_live_n && !g_bca_eac_live_n && !g_bca_dispatches && !g_bca_fb_psnr && !g_bca_fb_keep) return;
    double xlat_pct = g_bca_xlat_rgba8 ? 100.0 * (1.0 - (double)g_bca_xlat_bytes / (double)g_bca_xlat_rgba8) : 0.0;
    double saved_pct = g_bca_live_rgba8 ? 100.0 * (1.0 - (double)g_bca_live_bytes / (double)g_bca_live_rgba8) : 0.0;
    double psnr_mean = g_bca_psnr_checks ? g_bca_psnr_sum / (double)g_bca_psnr_checks : 0.0;
    double psnr_min = g_bca_psnr_checks ? g_bca_psnr_min : 0.0;
    LOG("[vk] BC1-3 transcode: transcoded %llu: %.1f MB vs %.1f MB RGBA8 (%.1f%% saved) | all BC1-3 %llu (%llu RGBA8 fallback): %.1f MB vs %.1f MB RGBA8 (%.1f%% saved); "
        "GPU bc2astc dispatches %llu (%llu blocks, %llu zero clears); PSNR gate checks %llu (min %.2f dB, mean %.2f dB, gate %.1f dB), "
        "fallbacks: keep_tsv=%llu psnr_rgba8=%llu inplace=%llu etc2->astc=%llu",
        (unsigned long long)g_bca_live_xlat_n, g_bca_xlat_bytes / 1048576.0, g_bca_xlat_rgba8 / 1048576.0, xlat_pct,
        (unsigned long long)g_bca_live_n, (unsigned long long)g_bca_live_fb_n,
        g_bca_live_bytes / 1048576.0, g_bca_live_rgba8 / 1048576.0, saved_pct,
        (unsigned long long)g_bca_dispatches, (unsigned long long)g_bca_blocks, (unsigned long long)g_bca_zero_clears,
        (unsigned long long)g_bca_psnr_checks, psnr_min, psnr_mean, bca_min_psnr(),
        (unsigned long long)g_bca_fb_keep, (unsigned long long)g_bca_fb_psnr,
        (unsigned long long)g_bca_fb_inplace, (unsigned long long)g_bca_fb_etc2_astc);
    if (g_bca_eac_live_n) {
        double eac_pct = g_bca_eac_live_raw ? 100.0 * (1.0 - (double)g_bca_eac_live_bytes / (double)g_bca_eac_live_raw) : 0.0;
        LOG("[vk] BC4-5 -> EAC: %llu live: %.1f MB vs %.1f MB R8/RG8 (%.1f%% saved)",
            (unsigned long long)g_bca_eac_live_n, g_bca_eac_live_bytes / 1048576.0, g_bca_eac_live_raw / 1048576.0, eac_pct);
    }
}
