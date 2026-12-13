"""dm/android/sblen.h (Vulkan storage-buffer bounds table for DMSH_SBLEN_BANK / c27, gfx_vk_draw.inc stage_set),
built for the host with clang and driven through ctypes. Needs no NDK."""
import ctypes
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

REPO = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(REPO / 'dm/gfx/tools'))
import dmsh_abi  # noqa: E402

HARNESS = r'''
#include "sblen.h"
#define EXPORT __attribute__((visibility("default")))
static uint32_t g_tab[VK_SBLEN_WORDS];
EXPORT void init_tab(void) { vk_sblen_init(g_tab); }
EXPORT void put_slot(int slot, uint64_t bytes) { vk_sblen_put(g_tab, slot, bytes); }
EXPORT uint32_t word_at(int i) { return (i >= 0 && i < VK_SBLEN_WORDS) ? g_tab[i] : 0xdeadbeefu; }
EXPORT int words_len(void) { return VK_SBLEN_WORDS; }
/* Mirrors Ryujinx TranslationFlags.MetalStorageBounds inBounds check: (uint(idx) + before) < total */
EXPORT int in_bounds(int slot, int32_t idx) {
    if (slot < 0 || slot >= DMSH_SBLEN_SLOTS) return 0;
    uint32_t before = g_tab[2 * slot];
    uint32_t total = g_tab[2 * slot + 1];
    return ((uint32_t)idx + before) < total;
}
'''


def compiler():
    if os.name == 'nt':
        return None
    if sys.platform == 'darwin':
        return ['xcrun', 'clang']
    cc = shutil.which('clang') or shutil.which('cc')
    return [cc] if cc else None


@unittest.skipUnless(compiler(), 'no C compiler')
class VkSblen(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = Path(tempfile.mkdtemp())
        src = cls.tmp / 'h.c'
        src.write_text(HARNESS)
        subprocess.run(
            [*compiler(), '-shared', '-fPIC', '-O1', '-Wall', '-Wextra', '-Werror',
             '-I', str(REPO / 'dm/android'), str(src), '-o', str(cls.tmp / 'h.so')],
            check=True,
        )
        cls.lib = ctypes.CDLL(str(cls.tmp / 'h.so'))
        cls.lib.put_slot.argtypes = [ctypes.c_int, ctypes.c_uint64]
        cls.lib.word_at.argtypes = [ctypes.c_int]
        cls.lib.word_at.restype = ctypes.c_uint32
        cls.lib.in_bounds.argtypes = [ctypes.c_int, ctypes.c_int32]
        cls.lib.in_bounds.restype = ctypes.c_int

    @classmethod
    def tearDownClass(cls):
        shutil.rmtree(cls.tmp, ignore_errors=True)

    def setUp(self):
        self.lib.init_tab()

    def test_layout_matches_dmsh_abi(self):
        self.assertEqual(self.lib.words_len(), dmsh_abi.SBLEN_BYTES // 4)
        self.assertEqual(self.lib.words_len(), 192)
        for i in range(self.lib.words_len()):
            self.assertEqual(self.lib.word_at(i), 0)

    def test_bound_slot_allows_exact_word_range_and_rejects_oob(self):
        # 8 glyph records * 64 bytes = 512 bytes = 128 u32 words (c7ee515f1d3883a0 font SSBO layout)
        self.lib.put_slot(0, 512)
        self.assertEqual(self.lib.word_at(0), 0)
        self.assertEqual(self.lib.word_at(1), 128)
        self.assertEqual(self.lib.in_bounds(0, 0), 1)
        self.assertEqual(self.lib.in_bounds(0, 127), 1)
        self.assertEqual(self.lib.in_bounds(0, 128), 0)
        self.assertEqual(self.lib.in_bounds(0, -1), 0)
        self.assertEqual(self.lib.in_bounds(0, -100000), 0)
        # Unbound slot 1 rejects every index
        self.assertEqual(self.lib.in_bounds(1, 0), 0)

    def test_sparse_metadata_tail_stays_zero(self):
        for s in range(dmsh_abi.SBLEN_SLOTS):
            self.lib.put_slot(s, (s + 1) * 64)
        for s in range(dmsh_abi.SBLEN_SLOTS):
            self.assertEqual(self.lib.word_at(2 * s), 0)
            self.assertEqual(self.lib.word_at(2 * s + 1), (s + 1) * 16)
        # Sparse metadata words [64..191] (vec4[16..47]) must stay zero on Vulkan
        for i in range(2 * dmsh_abi.SBLEN_SLOTS, dmsh_abi.SBLEN_BYTES // 4):
            self.assertEqual(self.lib.word_at(i), 0)

    def test_unbound_and_non_word_sizes_and_clamp(self):
        self.lib.put_slot(2, 3)   # sub-word binding -> 0 complete words
        self.assertEqual(self.lib.word_at(5), 0)
        self.lib.put_slot(3, 19)  # 4 complete words
        self.assertEqual(self.lib.word_at(7), 4)
        self.lib.put_slot(4, (1 << 34) + 1024)  # > 16 GiB clamps to UINT32_MAX
        self.assertEqual(self.lib.word_at(9), 0xFFFFFFFF)
        # Out-of-range slot indices are ignored safely
        self.lib.put_slot(-1, 4096)
        self.lib.put_slot(dmsh_abi.SBLEN_SLOTS, 4096)
        self.assertEqual(self.lib.word_at(64), 0)


if __name__ == '__main__':
    unittest.main()
