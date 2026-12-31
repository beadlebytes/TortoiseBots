"""Where the core's source is, for the tests that read it. None when it is not found: those tests then skip with
"core not found", they never pass unchecked.

TB_CORE_SRC, when set, is the only place looked at, and a wrong path in it is an error, not a skip. Else the core around this checkout (the module sits in
<core>/modules/TortoiseBots), else the core around the main checkout this git worktree belongs to.
"""
import os
import pathlib
import re

ROOT = pathlib.Path(__file__).resolve().parents[1]
NOT_FOUND = "core not found"


def core_dir(root=ROOT, env=os.environ):
    if env.get("TB_CORE_SRC"):
        core = pathlib.Path(env["TB_CORE_SRC"])
        if not (core / "src" / "game").is_dir():
            raise FileNotFoundError("TB_CORE_SRC holds no core source (src/game): %s" % core)
        return core
    places = list(root.parents[1:2])
    link = root / ".git"  # a file in a worktree: "gitdir: <main checkout>/.git/worktrees/<name>"
    if link.is_file():
        main = re.match(r"gitdir: (.+)[/\\]\.git[/\\]worktrees[/\\]", link.read_text(encoding="utf-8"))
        if main:
            places += (root / main.group(1)).resolve().parents[1:2]
    return next((p for p in places if (p / "src" / "game").is_dir()), None)
