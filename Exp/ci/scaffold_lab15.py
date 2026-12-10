#!/usr/bin/env python3
"""Generate the Keil + CubeIDE projects for Lab15_LCD_Font.

Lab14 already carries LTDC in the Keil generator and has both IDE
projects, so Lab15 is produced by copying Lab14 and retargeting the names.
The lab has an extra source file (App/font_data.c); it is picked up from
the App group automatically because the generator lists App/*.c.

Run from anywhere:

    python D:\\DSO_V8.5\\Exp\\ci\\scaffold_lab15.py
"""
from __future__ import annotations

import shutil
import subprocess
import sys
from pathlib import Path

EXP = Path(__file__).resolve().parents[1]
SRC = EXP / "Lab14_LTDC_RGB"
DST = EXP / "Lab15_LCD_Font"
OLD = "Lab14_LTDC_RGB"
NEW = "Lab15_LCD_Font"

TEXT_SUFFIXES = {".launch", ".project", ".cproject", ".mxproject",
                 ".bat", ".prefs", ".xml", ".py"}


def rewrite(path: Path) -> None:
    text = path.read_text(encoding="utf-8", errors="replace")
    if OLD in text:
        path.write_text(text.replace(OLD, NEW), encoding="utf-8")


def copy_tree(name: str) -> Path:
    src = SRC / name
    dst = DST / name
    if dst.exists():
        shutil.rmtree(dst)
    shutil.copytree(src, dst)
    return dst


def main() -> int:
    if not (DST / "App" / "main.c").is_file():
        print(f"ERROR: {DST}/App/main.c missing", file=sys.stderr)
        return 1
    if not (DST / "App" / "font_data.c").is_file():
        print("ERROR: App/font_data.c missing; run gen_font.py first",
              file=sys.stderr)
        return 1
    if not (SRC / "MDK-ARM").is_dir():
        print(f"ERROR: {SRC}/MDK-ARM missing; run scaffold_lab14.py first",
              file=sys.stderr)
        return 1

    # ---- Keil ------------------------------------------------------
    mdk = copy_tree("MDK-ARM")
    for f in list(mdk.iterdir()):
        if f.is_file() and OLD in f.name:
            f.rename(mdk / f.name.replace(OLD, NEW))

    gen = mdk / "gen_uvprojx.py"
    rewrite(gen)
    text = gen.read_text(encoding="utf-8")
    if "'font_data.c'" not in text:
        text = text.replace(
            "APP_SRC = [\n    ('main.c', r'..\\App\\main.c'),\n]",
            "APP_SRC = [\n    ('main.c', r'..\\App\\main.c'),\n"
            "    ('font_data.c', r'..\\App\\font_data.c'),\n]")
        gen.write_text(text, encoding="utf-8")
    subprocess.run([sys.executable, str(gen)], cwd=mdk, check=True)
    for f in mdk.glob("*.uvprojx"):
        rewrite(f)

    # ---- CubeIDE ---------------------------------------------------
    ide = copy_tree("STM32CubeIDE")
    for f in list(ide.glob(f"{OLD}*.launch")):
        f.rename(ide / f.name.replace(OLD, NEW))
    for f in ide.rglob("*"):
        if f.is_file() and f.suffix in TEXT_SUFFIXES:
            rewrite(f)

    print(f"done: {DST}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
