#!/usr/bin/env python3
"""test_me_alpha_noop.py -- me_alpha_proven_noop()'s truth table.

Extracts video.cc's me:alpha_noop region (the active_layers table and the
helper) into a temp dir and compiles tools/test_me_alpha_noop.cc against it,
under ASan/UBSan.  The test checks the coefficient matrix, the tile-mode
limit, Mario Kart's 0x2C42, first/second target availability, the window
mask, the backdrop and ST OBJ.
"""
import os
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]        # gpsp/
sys.path.insert(0, str(ROOT / "tools" / "tests"))
import extract                                   # noqa: E402


def main():
    src = (ROOT / "video.cc").read_text(encoding="utf-8")
    with tempfile.TemporaryDirectory() as t:
        tmp = Path(t)
        (tmp / "alpha_noop.inc").write_text(
            extract.extract(src, "me:alpha_noop"), encoding="utf-8")
        exe = tmp / "t_me_alpha_noop"
        cc = subprocess.run(
            ["g++", "-std=c++11", "-O1", "-g", "-Wall", "-Wextra",
             "-Werror", "-fsanitize=address,undefined",
             "-fno-sanitize-recover=all", "-I" + str(tmp),
             str(ROOT / "tools" / "test_me_alpha_noop.cc"), "-o", str(exe)],
            capture_output=True, text=True)
        if cc.returncode:
            print(cc.stdout + cc.stderr)
            return 1
        env = dict(os.environ, ASAN_OPTIONS="detect_leaks=0")
        r = subprocess.run([str(exe)], capture_output=True, text=True, env=env)
        print(r.stdout, end="")
        print(r.stderr, end="")
        return r.returncode


if __name__ == "__main__":
    sys.exit(main())
