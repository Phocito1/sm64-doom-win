"""Builds the player twice from play.cpp: build/play.exe (with a console, for the command line) and build/Coin Operated.exe (without one). Needs clang of MSYS2 UCRT64 (config.json).

    python play/build.py
"""
import os
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "play")]
import coin
import config
import licenses

BIN, OUT = config.get("ucrt64"), ROOT / "build"
FLAGS = "-std=c++20 -O2 -static -municode -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 -Wall -Wextra -Wno-missing-field-initializers -Wno-cast-function-type -Wno-unused-command-line-argument -s".split()
LIBS = "-ld3d11 -ldxgi -ld3dcompiler_47 -lole32 -luuid -lavrt -lbcrypt -lwinmm -lxinput1_4 -lgdi32 -luser32 -lcomdlg32 -lshell32".split()


def run(*command):
    subprocess.run([str(c) for c in command], check=True, cwd=ROOT / "play", env={**os.environ, "PATH": f"{BIN};{os.environ['PATH']}"})


if not coin.OUT.exists():
    subprocess.run([sys.executable, str(ROOT / "play/coin.py")], check=True)
run(BIN / "windres.exe", "play.rc", "-O", "coff", "-o", OUT / "play_rc.o")
for name, more in (("play.exe", ["-mconsole"]), ("Coin Operated.exe", ["-mwindows"])):
    run(BIN / "clang++.exe", *FLAGS, *more, "-o", OUT / name, "play.cpp", OUT / "play_rc.o", *LIBS)
    print(OUT / name, (OUT / name).stat().st_size, "bytes")
licenses.main()
