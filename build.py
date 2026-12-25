#!/usr/bin/env python3
import shutil, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent
OUT = ROOT / "build" / "windows"
OUT.mkdir(parents=True, exist_ok=True)
exe = OUT / "FaberODST.exe"
src = ROOT / "src" / "launcher_main.c"

cmd = [
    "clang",
    "-target", "x86_64-pc-windows-msvc",
    "-O2",
    "-Wall", "-Wextra",
    "-Wno-unused-parameter",
    "-D_CRT_SECURE_NO_WARNINGS",
    "-fuse-ld=lld",
    str(src),
    "-o", str(exe),
    "-Wl,/SUBSYSTEM:WINDOWS",
    "-Wl,/ENTRY:mainCRTStartup",
    "-luser32", "-lgdi32", "-lshell32", "-lole32", "-lwindowscodecs", "-luuid", "-lws2_32",
]
print("Building:", " ".join(cmd))
res = subprocess.run(cmd)
if res.returncode != 0:
    sys.exit(res.returncode)
banner_src = ROOT / "assets" / "banner.jpg"
if banner_src.is_file():
    shutil.copy2(banner_src, OUT / "banner.jpg")
(OUT / "version.txt").write_text("0.4.1\n", encoding="utf-8")
print("OK:", exe)
