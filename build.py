#!/usr/bin/env python3
"""Build and optionally package FaberODST (Windows x64 launcher + release zip)."""

from __future__ import annotations

import argparse
import hashlib
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent
OUT = ROOT / "build" / "windows"
DIST = ROOT / "dist"
SRC = ROOT / "src" / "launcher_main.c"

REQUIRED_FILES = [
    "FaberODST.exe",
    "FaberOnlineLite64.dll",
    "banner.jpg",
    "menu_pipeline_keys.v2.94c7eea3.bin",
    "odst_probe.exe",
    "pipeline_keys.bin",
    "pipeline_keys.v2.94c7eea3.bin",
    "shaderpack.exe",
    "version.txt",
    "xex2pe.exe",
    "xiso.exe",
]
REQUIRED_DIRS = ["fonts"]
ROOT_DOCS = ["README.md", "LICENSE"]
FORBIDDEN_TOKENS = ("saves", "logs", "cache", "shaders_performance", ".map", ".iso", ".xex")


def read_app_version() -> str:
    txt = SRC.read_text(encoding="utf-8")
    m = re.search(r'#define\s+APP_VERSION\s+"([^"]+)"', txt)
    if not m:
        raise RuntimeError(f"Could not find APP_VERSION in {SRC}")
    return m.group(1)


def build_launcher(ver: str) -> None:
    OUT.mkdir(parents=True, exist_ok=True)
    exe = OUT / "FaberODST.exe"
    cmd = [
        "clang",
        "-target", "x86_64-pc-windows-msvc",
        "-O2",
        "-Wall", "-Wextra",
        "-Wno-unused-parameter",
        "-D_CRT_SECURE_NO_WARNINGS",
        "-fuse-ld=lld",
        str(SRC),
        "-o", str(exe),
        "-Wl,/SUBSYSTEM:WINDOWS",
        "-Wl,/ENTRY:mainCRTStartup",
        "-luser32", "-lgdi32", "-lshell32", "-lole32", "-lwindowscodecs", "-luuid", "-lws2_32", "-lwinhttp",
    ]
    print("Building:", " ".join(cmd))
    res = subprocess.run(cmd)
    if res.returncode != 0:
        sys.exit(res.returncode)
    banner_src = ROOT / "assets" / "banner.jpg"
    if banner_src.is_file():
        shutil.copy2(banner_src, OUT / "banner.jpg")
    (OUT / "version.txt").write_text(f"{ver}\n", encoding="utf-8")
    print("OK:", exe)


def package_zip(ver: str) -> Path:
    DIST.mkdir(parents=True, exist_ok=True)
    zip_name = f"FaberODST-v{ver}-windows-x64.zip"
    zip_path = DIST / zip_name
    if zip_path.exists():
        zip_path.unlink()
    added: list[str] = []
    with zipfile.ZipFile(zip_path, "w", compression=zipfile.ZIP_DEFLATED, compresslevel=6) as zf:
        for fn in REQUIRED_FILES:
            src = OUT / fn
            if not src.is_file():
                raise FileNotFoundError(f"Missing required runtime file: {src}")
            zf.write(src, fn)
            added.append(fn)
        for dname in REQUIRED_DIRS:
            dpath = OUT / dname
            if not dpath.is_dir():
                raise FileNotFoundError(f"Missing required directory: {dpath}")
            for p in sorted(dpath.rglob("*")):
                if p.is_file():
                    arc = p.relative_to(OUT).as_posix()
                    zf.write(p, arc)
                    added.append(arc)
        for fn in ROOT_DOCS:
            src = ROOT / fn
            if not src.is_file():
                raise FileNotFoundError(f"Missing required document: {src}")
            zf.write(src, fn)
            added.append(fn)

    for entry in added:
        low = entry.lower()
        for tok in FORBIDDEN_TOKENS:
            if tok in low:
                zip_path.unlink(missing_ok=True)
                raise RuntimeError(f"Forbidden entry in release zip: {entry}")

    digest = hashlib.sha256(zip_path.read_bytes()).hexdigest().lower()
    sums_path = DIST / "SHA256SUMS.txt"
    sums_path.write_text(f"{digest}  {zip_name}\n", encoding="ascii")
    print(f"PACKED {zip_path} ({len(added)} entries, {zip_path.stat().st_size} bytes)")
    print(f"SHA256 {digest}  {zip_name}")
    return zip_path


def main() -> int:
    ap = argparse.ArgumentParser(description="Build/package FaberODST Windows x64 launcher.")
    ap.add_argument("--zip", action="store_true", help="Package dist/FaberODST-v<ver>-windows-x64.zip + SHA256SUMS.txt")
    ap.add_argument("--no-build", action="store_true", help="Skip compiling launcher (useful with --zip)")
    args = ap.parse_args()
    ver = read_app_version()
    if not args.no_build:
        build_launcher(ver)
    if args.zip:
        package_zip(ver)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
