"""Exercise the actual Windows rewrite subprocess contract with synthetic inputs."""
import importlib
import sys
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

with patch.object(sys, "path", [str(Path(__file__).resolve().parents[3] / "scripts"), *sys.path]):
    pack = importlib.import_module("build_windows_x64_from_nsp")


class WindowsRewrite(unittest.TestCase):
    def test_flat_module_names_and_cache(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            tools = root / "dm/tools"
            tools.mkdir(parents=True)
            (tools / "nso_asm.py").touch()
            (tools / "patch_nso.py").write_text("""
import os, sys
from pathlib import Path
src, out, name = sys.argv[1:]
assert Path(src).name == name and os.environ['DM_TARGET'] == 'x64'
assert os.environ['DM_GAME'] == '0100000000000000'
for ext in ('.patched.bin', '.fixups.tsv'):
    (Path(out) / (name + ext)).write_bytes(Path(src).read_bytes())
""")
            for name in ("main", "sdk"):
                (root / name).write_bytes(name.encode())
            with patch.object(pack, "REPO", root):
                out = pack.rewrite_x64_modules(root, root / "code", "0100000000000000", "text")
                for name in ("main", "sdk"):
                    self.assertEqual((out / (name + ".patched.bin")).read_bytes(), name.encode())
                    self.assertTrue((out / (name + ".fixups.tsv")).is_file())
                with patch.object(pack.subprocess, "run", side_effect=AssertionError):
                    pack.rewrite_x64_modules(root, out, "0100000000000000", "text")
                (out / "sdk.fixups.tsv").unlink()
                with patch.object(pack.subprocess, "run") as run:
                    run.return_value.returncode = 0
                    with self.assertRaisesRegex(RuntimeError, "sdk.fixups.tsv"):
                        pack.rewrite_x64_modules(root, out, "0100000000000000", "text")
                pack.rewrite_x64_modules(root, out, "0100000000000000", "text")
                self.assertTrue((out / "sdk.fixups.tsv").is_file())


if __name__ == "__main__":
    unittest.main()
