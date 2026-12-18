#!/usr/bin/env python3
"""test_me_video_fast.py -- A/B of video.cc's ME_PRX_BUILD fast arms.

Extracts the production regions (me:vdtypes, me:bitmap, me:merge) into a temp
dir and compiles tools/test_me_video_fast.cc, which includes each function
twice -- once with the engine's arm (ME_PRX_BUILD) and once with the general
one -- and compares their output bit for bit over every render/blend type,
blend arm and start/end alignment.  ASan/UBSan catch a bad cast or overflow
in the fast loops as well.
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
        for name in ("me:vdtypes", "me:bitmap", "me:merge"):
            (tmp / (name.split(":")[1] + ".inc")).write_text(
                extract.extract(src, name), encoding="utf-8")
        exe = tmp / "t_me_video_fast"
        cc = subprocess.run(
            ["g++", "-std=c++11", "-O1", "-g", "-Wall", "-Wextra",
             "-Wno-unused-variable", "-Wno-unused-function",
             "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
             "-I" + str(tmp),
             str(ROOT / "tools" / "test_me_video_fast.cc"), "-o", str(exe)],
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
