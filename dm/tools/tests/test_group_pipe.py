"""Check the same pipe and cleanup contract on Windows and POSIX."""
import subprocess
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from proc_group import Group


class ChildIO(unittest.TestCase):
    def test_exit(self):
        with Group([sys.executable, "-c", "print(123)"], stdout=subprocess.PIPE) as group:
            self.assertEqual(list(group.lines()), ["123\n"])
            self.assertEqual(group.finish(), 0)

    def test_inherited_pipe(self):
        child = "import time; time.sleep(10)"
        program = f"import subprocess, sys, time; time.sleep(0.2); subprocess.Popen([sys.executable, '-c', {child!r}])"
        with Group([sys.executable, "-c", program], drain=0.3, stdout=subprocess.PIPE) as group:
            list(group.lines())
            group.finish()
        self.assertTrue(group.stragglers)

    def test_cancel(self):
        with self.assertRaisesRegex(RuntimeError, "cancel"):
            with Group([sys.executable, "-c", "import time; time.sleep(20)"], stdout=subprocess.PIPE) as group:
                raise RuntimeError("cancel")
        self.assertIsNotNone(group.p.poll())


if __name__ == "__main__":
    unittest.main()
