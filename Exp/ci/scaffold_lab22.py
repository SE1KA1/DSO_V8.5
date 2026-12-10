#!/usr/bin/env python3
"""Generate the Keil + CubeIDE projects for Lab22_FMC16_XO2.

Lab21 is the template; the SRAM/FMC driver is added to the Keil generator
(the GCC Makefile already lists hal_sram.c / ll_fmc.c).

Run from anywhere:

    python D:\\DSO_V8.5\\Exp\\ci\\scaffold_lab22.py
"""
from __future__ import annotations

import shutil
import subprocess
import sys
from pathlib import Path

EXP = Path(__file__).resolve().parents[1]
SRC = EXP / "Lab21_SPI_XO2"
DST = EXP / "Lab22_FMC16_XO2"
OLD = "Lab21_SPI_XO2"
NEW = "Lab22_FMC16_XO2"

TEXT_SUFFIXES = {".launch", ".project", ".cproject", ".mxproject",
                 ".bat", ".prefs", ".xml", ".py"}

EXTRA_HAL = ["stm32h7xx_hal_sram.c"]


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
    if not (SRC / "MDK-ARM").is_dir():
        print(f"ERROR: {SRC}/MDK-ARM missing; run scaffold_lab21.py first",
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
    if "xo2_modea.c" not in text:
        anchor = ("    ('exp_board.c', "
                  "r'..\\..\\Common\\Src\\exp_board.c'),\n")
        if anchor in text:
            text = text.replace(
                anchor,
                anchor + "    ('xo2_modea.c', "
                         "r'..\\..\\Common\\Src\\xo2_modea.c'),\n")
            gen.write_text(text, encoding="utf-8")
    missing = [f for f in EXTRA_HAL if f"'{f}'" not in text]
    if missing:
        anchor = "    'stm32h7xx_hal_sdram.c',\n"
        if anchor not in text:
            anchor = "    'stm32h7xx_ll_fmc.c',\n"
        text = text.replace(
            anchor,
            "".join(f"    '{f}',\n" for f in missing) + anchor)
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
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
