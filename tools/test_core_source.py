"""The core's source is found from a worktree too, and a place without it gives None (the tests then skip)."""
import pathlib
import sys
import tempfile
import unittest

sys.path.insert(0, str(pathlib.Path(__file__).resolve().parent))
from core_source import core_dir


class CoreSourceTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.base = pathlib.Path(temp.name).resolve()
        self.core = self.base / "core"
        self.module = self.core / "modules" / "TortoiseBots"
        self.module.mkdir(parents=True)
        (self.core / "src" / "game").mkdir(parents=True)
        self.worktree = self.base / "work" / "a" / "tree"
        self.worktree.mkdir(parents=True)

    def test_module_inside_the_core(self):
        self.assertEqual(self.core, core_dir(self.module, {}))

    def test_worktree_finds_the_core_of_its_main_checkout(self):
        (self.worktree / ".git").write_text("gitdir: %s/.git/worktrees/tree\n" % self.module.as_posix(), encoding="utf-8")
        self.assertEqual(self.core, core_dir(self.worktree, {}))

    def test_no_core_is_none(self):
        self.assertIsNone(core_dir(self.worktree, {}))

    def test_a_wrong_variable_is_an_error_and_not_another_core(self):
        with self.assertRaises(FileNotFoundError):
            core_dir(self.module, {"TB_CORE_SRC": str(self.worktree)})
        self.assertEqual(self.core, core_dir(self.worktree, {"TB_CORE_SRC": str(self.core)}))


if __name__ == "__main__":
    unittest.main()
