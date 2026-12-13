// Storage-buffer bounds table for Vulkan (dm/gfx/nvn/dmsh_abi.h DMSH_SBLEN_BANK, slot 27).
// The offline translator (dmsh_xlate) enables TranslationFlags.MetalStorageBounds, so every game storage
// buffer guards its loads, stores, and atomics against c[DMSH_SBLEN_BANK]:
//   words [2*s, 2*s + 1] = {before_words, total_words} for storage slot s in 0..DMSH_SBLEN_SLOTS-1;
//   vec4s [16 + s]       = {sparse_pt_lo, sparse_pt_hi, first_page_word_bias, end_word} (0 on Vulkan).
// Vulkan binds each storage buffer at its own start address (VkDescriptorBufferInfo.offset = ao), so
// before_words is 0 and total_words is bound_bytes >> 2 (0 when unbound: loads return 0, stores drop).
// Self-contained (no Vulkan headers) for dm/tools/tests/test_vk_sblen.py.
#pragma once
#include <stdint.h>
#include <string.h>
#include "../gfx/nvn/dmsh_abi.h"

enum { VK_SBLEN_WORDS = DMSH_SBLEN_BYTES / 4 };

static inline void vk_sblen_init(uint32_t t[VK_SBLEN_WORDS]) {
    memset(t, 0, DMSH_SBLEN_BYTES);
}

static inline void vk_sblen_put(uint32_t t[VK_SBLEN_WORDS], int slot, uint64_t bound_bytes) {
    if (slot < 0 || slot >= DMSH_SBLEN_SLOTS) return;
    uint64_t words = bound_bytes >> 2;
    if (words > UINT32_MAX) words = UINT32_MAX;
    t[2 * slot] = 0u;
    t[2 * slot + 1] = (uint32_t)words;
}
