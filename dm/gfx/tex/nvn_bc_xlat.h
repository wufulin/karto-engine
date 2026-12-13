// MIT License — Karto Engine (Phase E3.1)
// Shared quality gate (PSNR >= 38.0 dB vs bcdec reference) and optional BC1 -> ETC2 (RGB8 / RGB8A1, 0.5 B/px)
// & BC4/BC5 -> EAC (R11 / RG11 UNORM & SNORM, 0.5 / 1.0 B/px) transcoders for GPUs without hardware BC support.
#pragma once
#include <stddef.h>
#include <stdint.h>

// Spec ASTC 4x4 LDR soft decoder for all layouts emitted by bc2astc_body.inc (0 on success, < 0 on unsupported block)
int nvn_astc_soft_decode(const uint8_t blk[16], uint8_t rgba[16][4]);

// Exact PSNR (in dB, 99.0 when lossless) of bc2astc transcoding vs bcdec reference on a w x h region.
// kind: NVN_BCA_BC1_RGBA (1), NVN_BCA_BC2 (2), NVN_BCA_BC3 (3), NVN_BCA_BC1_RGB (4).
// full: 0 = stratified sample up to 2048 blocks (100% of blocks when <= 2048 blocks); 1 = all blocks.
int nvn_bca_psnr(int kind, const uint8_t *src, size_t src_pitch, uint32_t w, uint32_t h, int full, double *out_psnr);

// BC1 -> ETC2 (punch=0: ETC2_R8G8B8 for BC1 RGB; punch=1: ETC2_R8G8B8A1 for BC1 RGBA), 8 bytes per 4x4 block (big-endian)
void nvn_bc1_to_etc2_block(int punch, const uint8_t bc[8], uint8_t etc2[8]);
void nvn_bc1_to_etc2(int punch, const uint8_t *src, size_t src_pitch, uint32_t w, uint32_t h, uint8_t *dst, size_t dst_pitch);
void nvn_etc2_soft_decode(const uint8_t etc2[8], int punch, uint8_t rgba[16][4]);
int nvn_etc2_psnr(int punch, const uint8_t *src, size_t src_pitch, uint32_t w, uint32_t h, int full, double *out_psnr);

// BC4 / BC5 -> EAC (R11 / RG11, snorm=0 UNORM, snorm=1 SNORM), 8 / 16 bytes per 4x4 block (big-endian)
void nvn_bc4_to_eac_block(int snorm, const uint8_t bc[8], uint8_t eac[8]);
void nvn_bc45_to_eac(int is_bc5, int snorm, const uint8_t *src, size_t src_pitch, uint32_t w, uint32_t h, uint8_t *dst, size_t dst_pitch);
void nvn_eac_soft_decode_11(const uint8_t eac[8], int snorm, int out11[16]);
int nvn_eac_psnr(int is_bc5, int snorm, const uint8_t *src, size_t src_pitch, uint32_t w, uint32_t h, int full, double *out_psnr);
