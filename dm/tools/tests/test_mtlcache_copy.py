"""Smoke-test the copy fallback without the Metal compiler."""
import importlib
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch


class CacheFileCopy(unittest.TestCase):
    def test_copy_replaces_destination_and_preserves_source(self):
        dm = Path(__file__).resolve().parents[2]
        with patch.object(sys, "path", [str(dm / "gfx/tools"), *sys.path, str(dm / "android/tools/compat")]):
            cache = importlib.import_module("dmsh_mtlcache")
        with tempfile.TemporaryDirectory() as tmp:
            src, dst = Path(tmp) / "source", Path(tmp) / "dest"
            src.write_bytes(b"fixture")
            dst.write_bytes(b"old")
            with patch.object(cache, "_clonefile", None):
                cache.clone(str(src), str(dst))
            self.assertEqual(dst.read_bytes(), b"fixture")
            self.assertEqual(src.read_bytes(), b"fixture")


if __name__ == "__main__":
    unittest.main()
