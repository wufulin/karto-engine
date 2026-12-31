"""Exercise the Vulkan replay queue hooks without a device or game data."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ANDROID = Path(__file__).resolve().parents[2] / 'android'


class VulkanQueueTests(unittest.TestCase):
    def test_state_switches_and_snapshot_lifetimes(self):
        compiler = shutil.which('clang') or shutil.which('cc') or shutil.which('gcc')
        if not compiler:
            self.skipTest('no C compiler')
        with tempfile.TemporaryDirectory() as tmp:
            exe = Path(tmp) / ('queue.exe' if os.name == 'nt' else 'queue')
            subprocess.run([compiler, '-std=c11', '-Wall', '-Werror', '-I', ANDROID,
                            ANDROID / 'tests/t_vk_queue.c', '-o', exe], check=True)
            subprocess.run([exe], check=True, timeout=30)


if __name__ == '__main__':
    unittest.main()
